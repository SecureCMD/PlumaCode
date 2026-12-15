// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "Operations.h"

#include <dirent.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstring>
#include <limits>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "shared/ListFiles.h"
#include "shared/PathFilter.h"
#include "shared/Search.h"

namespace agent {

using protocol::ErrorCode;
using protocol::Writer;

namespace {

constexpr size_t kChunk = 256 * 1024;   // Data frames
constexpr size_t kBatch = 64 * 1024;    // Entries and Paths frames

int64_t modifiedNs(const struct stat& st) {
#ifdef __APPLE__
    return int64_t(st.st_mtimespec.tv_sec) * 1000000000 + st.st_mtimespec.tv_nsec;
#else
    return int64_t(st.st_mtim.tv_sec) * 1000000000 + st.st_mtim.tv_nsec;
#endif
}

bool readFd(int fd, std::string& out, size_t limit) {
    char buf[64 * 1024];
    while (out.size() < limit) {
        const ssize_t n = ::read(fd, buf, std::min(sizeof buf, limit - out.size()));
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) return false;
        if (n == 0) break;
        out.append(buf, size_t(n));
    }
    return true;
}

bool writeFd(int fd, std::string_view data) {
    while (!data.empty()) {
        const ssize_t n = ::write(fd, data.data(), data.size());
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        data.remove_prefix(size_t(n));
    }
    return true;
}

mode_t defaultMode() {
    static const mode_t mode = [] {
        const mode_t mask = ::umask(0);
        ::umask(mask);
        return mode_t(0666 & ~mask);
    }();
    return mode;
}

}  // namespace

protocol::FileStat statOf(const struct stat& st) {
    protocol::FileStat s;
    s.kind = S_ISREG(st.st_mode) ? protocol::Kind::File : S_ISDIR(st.st_mode) ? protocol::Kind::Folder : protocol::Kind::Other;
    s.size = uint64_t(st.st_size);
    s.modified = modifiedNs(st);
    return s;
}

void stat(Output& out, uint32_t id, Reader& in) {
    const std::string path(in.str());
    if (!in.ok()) return out.error(id, ErrorCode::Invalid, "malformed request");
    struct stat st {};
    if (::stat(path.c_str(), &st) != 0) return out.systemError(id, errno, path);
    Writer w;
    w.stat(statOf(st));
    out.send(id, protocol::StatReply, w.payload());
}

void listDirectory(Output& out, uint32_t id, Reader& in) {
    const std::string path(in.str());
    if (!in.ok()) return out.error(id, ErrorCode::Invalid, "malformed request");
    const int fd = ::open(path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) return out.systemError(id, errno, path);
    DIR* dir = ::fdopendir(fd);
    if (!dir) {
        const int e = errno;
        ::close(fd);
        return out.systemError(id, e, path);
    }
    Writer batch;
    uint32_t count = 0;
    auto flush = [&] {
        if (count == 0) return;
        Writer w;
        w.u32(count).raw(batch.payload());
        out.send(id, protocol::Entries, w.payload());
        batch.clear();
        count = 0;
    };
    while (const dirent* e = ::readdir(dir)) {
        const std::string_view name = e->d_name;
        if (name == "." || name == "..") continue;
        bool isDir = false;
#ifdef DT_DIR
        if (e->d_type == DT_DIR) isDir = true;
        else if (e->d_type == DT_LNK || e->d_type == DT_UNKNOWN)
#endif
        {
            struct stat st {};
            isDir = ::fstatat(fd, e->d_name, &st, 0) == 0 && S_ISDIR(st.st_mode);  // a link counts as its target
        }
        batch.str(name).u8(isDir);
        ++count;
        if (batch.size() >= kBatch) flush();
    }
    ::closedir(dir);
    flush();
    out.send(id, protocol::Done);
}

void listFiles(Output& out, uint32_t id, Reader& in, const std::atomic<bool>& cancel) {
    const std::string root(in.str());
    const auto filter = in.filter();
    if (!in.ok()) return out.error(id, ErrorCode::Invalid, "malformed request");
    struct stat st {};
    if (::stat(root.c_str(), &st) != 0) return out.systemError(id, errno, root);
    if (!S_ISDIR(st.st_mode)) return out.systemError(id, ENOTDIR, root);
    const std::vector<std::string> files = plumacode::shared::listFiles(root, filter, &cancel);
    Writer batch;
    uint32_t count = 0;
    for (const std::string& file : files) {
        batch.str(file);
        if (++count, batch.size() >= kBatch) {
            Writer w;
            w.u32(count).raw(batch.payload());
            out.send(id, protocol::Paths, w.payload());
            batch.clear();
            count = 0;
        }
    }
    if (count > 0) {
        Writer w;
        w.u32(count).raw(batch.payload());
        out.send(id, protocol::Paths, w.payload());
    }
    out.send(id, protocol::Done);
}

// A file to read, open, or -errno. Only a regular file: a FIFO would block the thread (and
// with it a quarter of the agent) until something writes to it, and a device such as /dev/zero
// never ends. Opened without blocking, so a FIFO is seen for what it is first.
constexpr int kNotRegular = std::numeric_limits<int>::min();

static int openRegular(const std::string& path, struct stat& st) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) return -errno;
    if (::fstat(fd, &st) != 0) {
        const int e = errno;
        ::close(fd);
        return -e;
    }
    if (!S_ISREG(st.st_mode)) {
        ::close(fd);
        return S_ISDIR(st.st_mode) ? -EISDIR : kNotRegular;
    }
    const int flags = ::fcntl(fd, F_GETFL);
    if (flags >= 0) ::fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);
    return fd;
}

void readFile(Output& out, uint32_t id, Reader& in, const std::atomic<bool>& cancel) {
    const std::string path(in.str());
    if (!in.ok()) return out.error(id, ErrorCode::Invalid, "malformed request");
    struct stat st {};
    const int fd = openRegular(path, st);
    if (fd == kNotRegular) return out.error(id, ErrorCode::Other, "not a regular file: " + path);
    if (fd < 0) return out.systemError(id, -fd, path);
    Writer w;
    w.stat(statOf(st));  // before reading: a later change is noticed
    out.send(id, protocol::StatReply, w.payload());
    std::string buf(kChunk, '\0');
    for (;;) {
        if (cancel) {
            ::close(fd);
            return out.error(id, ErrorCode::Other, "cancelled");
        }
        const ssize_t n = ::read(fd, buf.data(), buf.size());
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) {
            const int e = errno;
            ::close(fd);
            return out.systemError(id, e, path);
        }
        if (n == 0) break;
        out.send(id, protocol::Data, std::string_view(buf.data(), size_t(n)));
    }
    ::close(fd);
    out.send(id, protocol::Done);
}

// HX-21: part of a file, for the hex editor to show a large one without reading it all.
void readRange(Output& out, uint32_t id, Reader& in) {
    const std::string path(in.str());
    const uint64_t offset = in.u64();
    const uint64_t length = in.u64();
    if (!in.ok() || length > protocol::kMaxRange || offset > uint64_t(std::numeric_limits<off_t>::max()))
        return out.error(id, ErrorCode::Invalid, "malformed request");
    struct stat st {};
    const int fd = openRegular(path, st);
    if (fd == kNotRegular) return out.error(id, ErrorCode::Other, "not a regular file: " + path);
    if (fd < 0) return out.systemError(id, -fd, path);
    Writer w;
    w.stat(statOf(st));
    out.send(id, protocol::StatReply, w.payload());
    std::string buf(size_t(std::min<uint64_t>(length, kChunk)), '\0');
    uint64_t done = 0;
    while (done < length) {
        const size_t want = size_t(std::min<uint64_t>(length - done, buf.size()));
        const ssize_t n = ::pread(fd, buf.data(), want, off_t(offset + done));
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) {
            const int e = errno;
            ::close(fd);
            return out.systemError(id, e, path);
        }
        if (n == 0) break;  // the end of the file
        out.send(id, protocol::Data, std::string_view(buf.data(), size_t(n)));
        done += uint64_t(n);
    }
    ::close(fd);
    out.send(id, protocol::Done);
}

// NF-05 on the server: a temporary file next to the target, the target's permissions, fsync,
// rename over it. A symbolic link is kept: its target is what gets written.
void writeFile(Output& out, uint32_t id, Reader& in) {
    std::string path(in.str());
    const bool check = in.u8() != 0;
    const protocol::FileStat expected = in.stat();
    const std::string_view content = in.rest();
    if (!in.ok()) return out.error(id, ErrorCode::Invalid, "malformed request");

    struct stat st {};
    bool exists = ::lstat(path.c_str(), &st) == 0;
    if (exists && S_ISLNK(st.st_mode)) {
        char real[PATH_MAX];
        if (::realpath(path.c_str(), real)) path = real;
        exists = ::stat(path.c_str(), &st) == 0;
    }
    if (exists && S_ISDIR(st.st_mode)) return out.systemError(id, EISDIR, path);
    if (check) {
        const protocol::FileStat now = exists ? statOf(st) : protocol::FileStat{protocol::Kind::Other, 0, 0};
        if (now.size != expected.size || now.modified != expected.modified)
            return out.error(id, ErrorCode::Conflict, path + ": changed on the server since it was read");
    }
    const size_t slash = path.rfind('/');
    const std::string dir = slash == std::string::npos ? std::string(".") : path.substr(0, slash + 1);
    const std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
    std::string tmp = dir + "." + name + ".plumacode-XXXXXX";
    const int fd = ::mkstemp(tmp.data());
    if (fd < 0) return out.systemError(id, errno, path);
    int error = 0;
    if (::fchmod(fd, exists ? (st.st_mode & 07777) : defaultMode()) != 0 || !writeFd(fd, content) || ::fsync(fd) != 0)
        error = errno;
    if (::close(fd) != 0 && !error) error = errno;
    if (!error && ::rename(tmp.c_str(), path.c_str()) != 0) error = errno;
    if (error) {
        ::unlink(tmp.c_str());
        return out.systemError(id, error, path);
    }
    struct stat after {};
    ::stat(path.c_str(), &after);
    Writer w;
    w.stat(statOf(after));
    out.send(id, protocol::StatReply, w.payload());
    out.send(id, protocol::Done);
}

void createFile(Output& out, uint32_t id, Reader& in) {
    const std::string path(in.str());
    if (!in.ok()) return out.error(id, ErrorCode::Invalid, "malformed request");
    const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
    if (fd < 0) return out.systemError(id, errno, path);
    ::close(fd);
    out.send(id, protocol::Done);
}

// GT-44: a file, never a folder (unlink refuses those).
void removeFile(Output& out, uint32_t id, Reader& in) {
    const std::string path(in.str());
    if (!in.ok()) return out.error(id, ErrorCode::Invalid, "malformed request");
    if (::unlink(path.c_str()) != 0) return out.systemError(id, errno, path);
    out.send(id, protocol::Done);
}

void makeFolder(Output& out, uint32_t id, Reader& in) {
    const std::string path(in.str());
    if (!in.ok()) return out.error(id, ErrorCode::Invalid, "malformed request");
    if (::mkdir(path.c_str(), 0777) != 0) return out.systemError(id, errno, path);
    out.send(id, protocol::Done);
}

namespace {

// rename() without replacing what is at `to`: atomically where the system and the file system
// can, else after looking (another program could put something there in between).
int renameNoReplace(const char* from, const char* to) {
#if defined(__APPLE__)
    if (::renamex_np(from, to, RENAME_EXCL) == 0) return 0;
    if (errno != ENOTSUP && errno != EINVAL) return -1;
#elif defined(__linux__) && defined(RENAME_NOREPLACE)
    if (::renameat2(AT_FDCWD, from, AT_FDCWD, to, RENAME_NOREPLACE) == 0) return 0;
    if (errno != EINVAL && errno != ENOSYS) return -1;
#endif
    struct stat st {};
    if (::lstat(to, &st) == 0) {
        errno = EEXIST;
        return -1;
    }
    return ::rename(from, to);
}

// `path` and, for a folder, all it has; links removed, never followed. The first failure ends it.
int removeAll(const std::string& path) {
    struct stat st {};
    if (::lstat(path.c_str(), &st) != 0) return -1;
    if (!S_ISDIR(st.st_mode)) return ::unlink(path.c_str());
    DIR* dir = ::opendir(path.c_str());
    if (!dir) return -1;
    std::vector<std::string> names;
    while (const dirent* entry = ::readdir(dir)) {
        const std::string name(entry->d_name);
        if (name != "." && name != "..") names.push_back(name);
    }
    ::closedir(dir);
    for (const std::string& name : names)
        if (removeAll(path + '/' + name) != 0) return -1;
    return ::rmdir(path.c_str());
}

// `from` to `to`, which must not be there: a file with its bytes and permissions, a link as a
// link, a folder with all it has. The first failure ends it (errno tells why); `made` tells
// whether `to` was made (and so is ours to remove).
int copyAll(const std::string& from, const std::string& to, bool& made) {
    struct stat st {};
    if (::lstat(from.c_str(), &st) != 0) return -1;
    if (S_ISLNK(st.st_mode)) {
        std::vector<char> target(size_t(st.st_size > 0 ? st.st_size : PATH_MAX) + 1);
        const ssize_t n = ::readlink(from.c_str(), target.data(), target.size() - 1);
        if (n < 0) return -1;
        target[size_t(n)] = 0;
        if (::symlink(target.data(), to.c_str()) != 0) return -1;
        made = true;
        return 0;
    }
    if (S_ISDIR(st.st_mode)) {
        if (::mkdir(to.c_str(), (st.st_mode & 07777) | S_IRWXU) != 0) return -1;
        made = true;
        DIR* dir = ::opendir(from.c_str());
        if (!dir) return -1;
        std::vector<std::string> names;
        while (const dirent* entry = ::readdir(dir)) {
            const std::string name(entry->d_name);
            if (name != "." && name != "..") names.push_back(name);
        }
        ::closedir(dir);
        for (const std::string& name : names) {
            bool inner = false;
            if (copyAll(from + '/' + name, to + '/' + name, inner) != 0) return -1;
        }
        return ::chmod(to.c_str(), st.st_mode & 07777);
    }
    if (!S_ISREG(st.st_mode)) {
        errno = EINVAL;  // a device, a pipe, a socket: not copied
        return -1;
    }
    const int in = ::open(from.c_str(), O_RDONLY | O_CLOEXEC);
    if (in < 0) return -1;
    const int out = ::open(to.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, st.st_mode & 07777);
    if (out < 0) {
        const int saved = errno;
        ::close(in);
        errno = saved;
        return -1;
    }
    made = true;
    std::vector<char> buffer(1 << 16);
    int result = 0;
    for (;;) {
        const ssize_t n = ::read(in, buffer.data(), buffer.size());
        if (n == 0) break;
        if (n < 0) {
            if (errno == EINTR) continue;
            result = -1;
            break;
        }
        for (ssize_t done = 0; done < n;) {
            const ssize_t w = ::write(out, buffer.data() + done, size_t(n - done));
            if (w < 0) {
                if (errno == EINTR) continue;
                result = -1;
                break;
            }
            done += w;
        }
        if (result != 0) break;
    }
    const int saved = errno;
    ::close(in);
    if (::close(out) != 0 && result == 0) return -1;
    errno = saved;
    return result;
}

}  // namespace

void rename(Output& out, uint32_t id, Reader& in) {
    const std::string from(in.str());
    const std::string to(in.str());
    if (!in.ok()) return out.error(id, ErrorCode::Invalid, "malformed request");
    if (renameNoReplace(from.c_str(), to.c_str()) != 0) return out.systemError(id, errno, errno == EEXIST ? to : from);
    out.send(id, protocol::Done);
}

void removeTree(Output& out, uint32_t id, Reader& in) {
    const std::string path(in.str());
    if (!in.ok()) return out.error(id, ErrorCode::Invalid, "malformed request");
    if (path.empty() || path == "/") return out.error(id, ErrorCode::Invalid, "not removing " + path);
    if (removeAll(path) != 0) return out.systemError(id, errno, path);
    out.send(id, protocol::Done);
}

void copyTree(Output& out, uint32_t id, Reader& in) {
    const std::string from(in.str());
    const std::string to(in.str());
    if (!in.ok()) return out.error(id, ErrorCode::Invalid, "malformed request");
    if (from.empty() || to.empty() || to == from || to.rfind(from + '/', 0) == 0)
        return out.error(id, ErrorCode::Invalid, "cannot copy " + from + " into itself");
    struct stat st {};
    if (::lstat(to.c_str(), &st) == 0) return out.systemError(id, EEXIST, to);
    bool made = false;
    if (copyAll(from, to, made) != 0) {
        const int saved = errno;
        if (made) removeAll(to);  // what was copied, gone
        return out.systemError(id, saved, from);
    }
    out.send(id, protocol::Done);
}

// Find in Files (B-05) as the application does it locally: the folder's files as ListFiles
// lists them, filtered by `where`; larger and binary files skipped; at most `maxMatches`.
void findInFiles(Output& out, uint32_t id, Reader& in, const std::atomic<bool>& cancel) {
    const std::string root(in.str());
    const auto filter = in.filter();
    const std::string pattern(in.str());
    plumacode::shared::SearchOptions options;
    options.regex = in.u8() != 0;
    options.matchCase = in.u8() != 0;
    options.wholeWord = in.u8() != 0;
    const plumacode::shared::PathFilter where(in.str());
    const uint64_t maxFileSize = in.u64();
    const uint32_t maxMatches = in.u32();
    if (!in.ok()) return out.error(id, ErrorCode::Invalid, "malformed request");
    plumacode::shared::Matcher matcher;
    std::string message;
    if (!matcher.setPattern(pattern, options, &message)) return out.error(id, ErrorCode::Invalid, message);

    std::vector<std::pair<uint32_t, std::string>> files;  // order in the listing, path
    {
        const std::vector<std::string> all = plumacode::shared::listFiles(root, filter, &cancel);
        for (size_t i = 0; i < all.size(); ++i)
            if (where.accepts(all[i])) files.emplace_back(uint32_t(i), all[i]);
    }
    std::atomic<size_t> next{0};
    std::atomic<uint32_t> searched{0};
    std::atomic<uint32_t> matches{0};
    std::atomic<bool> limited{false};
    auto work = [&] {
        const plumacode::shared::Matcher local = matcher;
        std::string bytes;
        for (size_t i; (i = next++) < files.size();) {
            if (cancel.load(std::memory_order_relaxed) || limited.load(std::memory_order_relaxed)) return;
            const std::string path = root + '/' + files[i].second;
            const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
            if (fd < 0) continue;
            struct stat st {};
            bytes.clear();
            const bool ok = ::fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && uint64_t(st.st_size) <= maxFileSize &&
                            readFd(fd, bytes, size_t(maxFileSize) + 1);
            ::close(fd);
            if (!ok || bytes.size() > maxFileSize || plumacode::shared::looksBinary(bytes)) continue;
            ++searched;
            const uint32_t used = matches.load();
            if (used >= maxMatches) {
                limited = true;
                return;
            }
            auto hits = plumacode::shared::findInText(local, bytes, maxMatches - used, &cancel);
            if (cancel.load(std::memory_order_relaxed)) return;
            if (hits.empty()) continue;
            // Other threads may have taken some of the room meanwhile: keep only what is left.
            uint32_t before = matches.load();
            uint32_t take;
            do {
                take = std::min(uint32_t(hits.size()), maxMatches - std::min(before, maxMatches));
            } while (!matches.compare_exchange_weak(before, before + take));
            if (before + take >= maxMatches) limited = true;
            if (take == 0) return;
            hits.resize(take);
            Writer w;
            w.u32(files[i].first).str(files[i].second).u32(uint32_t(hits.size()));
            for (const auto& hit : hits) {
                const std::string_view line = std::string_view(bytes).substr(hit.lineStart, hit.lineEnd - hit.lineStart);
                const size_t column = hit.start - hit.lineStart;
                const protocol::Cut cut = protocol::cutLine(line, column, hit.end - hit.start);
                w.u32(uint32_t(hit.line)).u32(uint32_t(column)).u32(uint32_t(hit.end - hit.start)).u32(uint32_t(cut.from));
                w.str(line.substr(cut.from, cut.to - cut.from)).u8(cut.to < line.size());
            }
            out.send(id, protocol::Hits, w.payload());
        }
    };
    const unsigned threads = std::clamp(std::thread::hardware_concurrency(), 1u, 8u);
    std::vector<std::thread> pool;
    for (unsigned t = 1; t < threads; ++t) pool.emplace_back(work);
    work();
    for (std::thread& t : pool) t.join();
    Writer w;
    w.u32(searched).u32(matches).u8(!limited && !cancel);
    out.send(id, protocol::SearchDone, w.payload());
}

}  // namespace agent

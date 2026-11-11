// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD
//
// plumacode-agent (phase 7, block 0 spike): runs on the remote machine, started by PlumaCode
// over ssh, and talks to it through stdin/stdout. Plain C++20 and POSIX, no Qt, so it builds
// as a static binary for any Linux, macOS or FreeBSD server.
//
// Frames, both ways:  u32 size (of what follows) | u32 request id | u8 type | payload
// Integers are little endian; a string is u32 size + bytes (UTF-8 paths as the system has them).
//
//   client → agent                       agent → client
//   Hello                                HelloReply  str version, str os, str arch
//   ListTree   str root                  TreeChunk   { u8 kind, u64 size, i64 mtime ns, str path }…
//                                        Done
//   Read       str path                  Data        bytes…  (chunks of up to 256 KiB), then Done
//   Write      str path, bytes           Done        (atomic: temp file in the same folder, rename)
//   Stat       str path                  StatReply   u8 kind, u64 size, i64 mtime ns
//   Quit                                 (exits)
//   any failure                          Error       i32 errno, str message
//
// The protocol has file operations only: it cannot run commands.

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <unistd.h>

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#ifndef PLUMACODE_AGENT_VERSION
#define PLUMACODE_AGENT_VERSION "0.0.0-spike"
#endif

namespace {

enum Type : uint8_t {
    Hello = 1, ListTree = 2, Read = 3, Write = 4, Stat = 5, Quit = 6,
    HelloReply = 0x81, TreeChunk = 0x82, Done = 0x83, Data = 0x84, Error = 0x85, StatReply = 0x86,
};
enum Kind : uint8_t { File = 0, Dir = 1, Link = 2, Other = 3 };

constexpr size_t kChunk = 256 * 1024;

// --- I/O ------------------------------------------------------------------------------------

bool readAll(int fd, void* data, size_t size)
{
    auto* p = static_cast<char*>(data);
    while (size > 0) {
        const ssize_t n = ::read(fd, p, size);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        p += n;
        size -= size_t(n);
    }
    return true;
}

bool writeAll(int fd, const void* data, size_t size)
{
    auto* p = static_cast<const char*>(data);
    while (size > 0) {
        const ssize_t n = ::write(fd, p, size);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        p += n;
        size -= size_t(n);
    }
    return true;
}

struct Out {
    std::string buf;
    void u8(uint8_t v) { buf.push_back(char(v)); }
    void u32(uint32_t v) { for (int i = 0; i < 4; ++i) buf.push_back(char(v >> (8 * i))); }
    void u64(uint64_t v) { for (int i = 0; i < 8; ++i) buf.push_back(char(v >> (8 * i))); }
    void str(std::string_view s) { u32(uint32_t(s.size())); buf.append(s); }
};

void send(uint32_t id, Type type, std::string_view payload = {})
{
    Out h;
    h.u32(uint32_t(4 + 1 + payload.size()));
    h.u32(id);
    h.u8(type);
    if (!writeAll(1, h.buf.data(), h.buf.size()) || !writeAll(1, payload.data(), payload.size()))
        _exit(0);  // the connection is gone
}

void sendError(uint32_t id, int error, std::string_view what)
{
    Out o;
    o.u32(uint32_t(error));
    o.str(std::string(what) + ": " + std::strerror(error));
    send(id, Error, o.buf);
}

struct In {
    std::string_view data;
    bool ok = true;
    uint32_t u32()
    {
        if (data.size() < 4) { ok = false; return 0; }
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) v |= uint32_t(uint8_t(data[size_t(i)])) << (8 * i);
        data.remove_prefix(4);
        return v;
    }
    std::string str()
    {
        const uint32_t n = u32();
        if (!ok || data.size() < n) { ok = false; return {}; }
        std::string s(data.substr(0, n));
        data.remove_prefix(n);
        return s;
    }
};

// --- File system ----------------------------------------------------------------------------

int64_t mtimeNs(const struct stat& st)
{
#ifdef __APPLE__
    return int64_t(st.st_mtimespec.tv_sec) * 1000000000 + st.st_mtimespec.tv_nsec;
#else
    return int64_t(st.st_mtim.tv_sec) * 1000000000 + st.st_mtim.tv_nsec;
#endif
}

Kind kindOf(mode_t mode)
{
    if (S_ISREG(mode)) return File;
    if (S_ISDIR(mode)) return Dir;
    if (S_ISLNK(mode)) return Link;
    return Other;
}

// Walks the tree without following links and streams it in chunks of about 64 KiB, so the
// client can show the first entries while the rest is still being listed.
void listTree(uint32_t id, const std::string& root)
{
    Out chunk;
    auto flush = [&] {
        if (!chunk.buf.empty()) send(id, TreeChunk, chunk.buf);
        chunk.buf.clear();
    };
    std::vector<std::string> pending{""};  // relative to root
    bool first = true;
    while (!pending.empty()) {
        const std::string rel = std::move(pending.back());
        pending.pop_back();
        const std::string path = rel.empty() ? root : root + '/' + rel;
        const int dfd = ::open(path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (dfd < 0) {
            if (first) { sendError(id, errno, path); return; }
            continue;  // unreadable subfolder: skip it
        }
        first = false;
        DIR* dir = ::fdopendir(dfd);
        if (!dir) { ::close(dfd); continue; }
        while (const dirent* e = ::readdir(dir)) {
            const std::string_view name = e->d_name;
            if (name == "." || name == "..") continue;
            struct stat st {};
            if (::fstatat(dfd, e->d_name, &st, AT_SYMLINK_NOFOLLOW) != 0) continue;
            const std::string child = rel.empty() ? std::string(name) : rel + '/' + std::string(name);
            const Kind kind = kindOf(st.st_mode);
            chunk.u8(kind);
            chunk.u64(uint64_t(st.st_size));
            chunk.u64(uint64_t(mtimeNs(st)));
            chunk.str(child);
            if (kind == Dir) pending.push_back(child);
            if (chunk.buf.size() >= 64 * 1024) flush();
        }
        ::closedir(dir);
    }
    flush();
    send(id, Done);
}

void readFile(uint32_t id, const std::string& path)
{
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) { sendError(id, errno, path); return; }
    std::string buf(kChunk, '\0');
    for (;;) {
        const ssize_t n = ::read(fd, buf.data(), buf.size());
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) { const int e = errno; ::close(fd); sendError(id, e, path); return; }
        if (n == 0) break;
        send(id, Data, std::string_view(buf.data(), size_t(n)));
    }
    ::close(fd);
    send(id, Done);
}

// Atomic save: write a temporary file next to the target, keep the target's permissions,
// fsync, rename over it.
void writeFile(uint32_t id, const std::string& path, std::string_view bytes)
{
    const size_t slash = path.rfind('/');
    const std::string dir = slash == std::string::npos ? "." : path.substr(0, slash + 1);
    const std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
    std::string tmp = dir + "." + name + ".plumacode-XXXXXX";
    const int fd = ::mkstemp(tmp.data());
    if (fd < 0) { sendError(id, errno, tmp); return; }
    struct stat st {};
    const mode_t mode = ::stat(path.c_str(), &st) == 0 ? (st.st_mode & 07777) : mode_t(0644);
    int error = 0;
    if (::fchmod(fd, mode) != 0 || !writeAll(fd, bytes.data(), bytes.size()) || ::fsync(fd) != 0)
        error = errno;
    if (::close(fd) != 0 && !error) error = errno;
    if (!error && ::rename(tmp.c_str(), path.c_str()) != 0) error = errno;
    if (error) {
        ::unlink(tmp.c_str());
        sendError(id, error, path);
        return;
    }
    send(id, Done);
}

void statPath(uint32_t id, const std::string& path)
{
    struct stat st {};
    if (::lstat(path.c_str(), &st) != 0) { sendError(id, errno, path); return; }
    Out o;
    o.u8(kindOf(st.st_mode));
    o.u64(uint64_t(st.st_size));
    o.u64(uint64_t(mtimeNs(st)));
    send(id, StatReply, o.buf);
}

} // namespace

int main(int argc, char** argv)
{
    if (argc > 1 && std::string_view(argv[1]) == "--version") {
        std::puts(PLUMACODE_AGENT_VERSION);
        return 0;
    }
    std::string frame;
    for (;;) {
        unsigned char header[4];
        if (!readAll(0, header, 4)) return 0;
        const uint32_t size = uint32_t(header[0]) | uint32_t(header[1]) << 8 | uint32_t(header[2]) << 16
                            | uint32_t(header[3]) << 24;
        if (size < 5 || size > (1u << 30)) return 1;
        frame.resize(size);
        if (!readAll(0, frame.data(), size)) return 0;
        In in{std::string_view(frame)};
        const uint32_t id = in.u32();
        const auto type = Type(uint8_t(in.data[0]));
        in.data.remove_prefix(1);
        switch (type) {
        case Hello: {
            utsname u {};
            ::uname(&u);
            Out o;
            o.str(PLUMACODE_AGENT_VERSION);
            o.str(u.sysname);
            o.str(u.machine);
            send(id, HelloReply, o.buf);
            break;
        }
        case ListTree: { const std::string p = in.str(); if (in.ok) listTree(id, p); break; }
        case Read: { const std::string p = in.str(); if (in.ok) readFile(id, p); break; }
        case Write: { const std::string p = in.str(); if (in.ok) writeFile(id, p, in.data); break; }
        case Stat: { const std::string p = in.str(); if (in.ok) statPath(id, p); break; }
        case Quit: return 0;
        default: sendError(id, EINVAL, "unknown request"); break;
        }
        if (!in.ok) sendError(id, EINVAL, "malformed request");
    }
}

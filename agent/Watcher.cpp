// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "Watcher.h"

#include <fcntl.h>
#include <poll.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

#ifdef __linux__
#include <sys/inotify.h>
#else
#include <sys/event.h>
#include <sys/time.h>
#endif

namespace agent {

using protocol::EventKind;
using Clock = std::chrono::steady_clock;

namespace {

constexpr auto kSettle = std::chrono::milliseconds(50);
constexpr auto kPollEvery = std::chrono::seconds(1);

[[maybe_unused]] std::string parentOf(const std::string& path) {
    const size_t slash = path.rfind('/');
    return slash == 0 ? std::string("/") : slash == std::string::npos ? std::string(".") : path.substr(0, slash);
}

// What a polled path looked like last time.
struct Signature {
    bool exists = false;
    ino_t inode = 0;
    off_t size = 0;
    int64_t modified = 0;
    bool operator==(const Signature&) const = default;

    static Signature of(const std::string& path) {
        Signature s;
        struct stat st {};
        if (::stat(path.c_str(), &st) != 0) return s;
        s.exists = true;
        s.inode = st.st_ino;
        s.size = st.st_size;
#ifdef __APPLE__
        s.modified = int64_t(st.st_mtimespec.tv_sec) * 1000000000 + st.st_mtimespec.tv_nsec;
#else
        s.modified = int64_t(st.st_mtim.tv_sec) * 1000000000 + st.st_mtim.tv_nsec;
#endif
        return s;
    }
};

using Key = std::pair<EventKind, std::string>;

}  // namespace

struct Watcher::Impl {
    Output& out;
    std::mutex mutex;
    std::map<Key, int> counts;              // what the client watches, and how many times
    std::map<Key, Signature> polled;        // watched by polling
    std::set<Key> pending;                  // changes to tell once they settle
    Clock::time_point firstPending;
    Clock::time_point lastPoll = Clock::now();
    std::atomic<bool> stop{false};
    std::thread thread;
    int wakeRead = -1, wakeWrite = -1;      // wakes the thread for new watches

    explicit Impl(Output& o) : out(o) {
        int fds[2];
        if (::pipe(fds) == 0) {
            wakeRead = fds[0];
            wakeWrite = fds[1];
            ::fcntl(wakeRead, F_SETFL, O_NONBLOCK);
        }
        init();
        thread = std::thread([this] { run(); });
    }
    ~Impl() {
        stop = true;
        wake();
        thread.join();
        shutdown();
        ::close(wakeRead);
        ::close(wakeWrite);
    }

    void wake() {
        const char c = 0;
        [[maybe_unused]] const ssize_t n = ::write(wakeWrite, &c, 1);
    }

    void changed(EventKind kind, const std::string& path) {  // with the mutex held
        if (!counts.count({kind, path})) return;
        if (pending.empty()) firstPending = Clock::now();
        pending.insert({kind, path});
    }

    void flush() {  // with the mutex held
        if (pending.empty() || Clock::now() - firstPending < kSettle) return;
        for (const auto& [kind, path] : pending) {
            protocol::Writer w;
            w.u8(uint8_t(kind)).str(path);
            out.send(0, protocol::Event, w.payload());
        }
        pending.clear();
    }

    void poll() {  // with the mutex held
        if (Clock::now() - lastPoll < kPollEvery) return;
        lastPoll = Clock::now();
        std::vector<Key> moved;
        for (auto& [key, signature] : polled) {
            const Signature now = Signature::of(key.second);
            if (now == signature) continue;
            signature = now;
            changed(key.first, key.second);
            moved.push_back(key);
        }
        for (const Key& key : moved) retry(key);  // back to the system's notifications if it can
    }

    // The thread: waits for system events, the wake pipe or the next deadline.
    void run() {
        while (!stop) {
            int timeout;
            {
                const std::lock_guard lock(mutex);
                timeout = pending.empty() ? int(std::chrono::milliseconds(kPollEvery).count()) : int(kSettle.count());
            }
            waitAndRead(timeout);
            char drain[64];
            while (::read(wakeRead, drain, sizeof drain) > 0) {}
            const std::lock_guard lock(mutex);
            poll();
            flush();
        }
    }

    void watch(EventKind kind, const std::string& path) {
        const std::lock_guard lock(mutex);
        if (counts[{kind, path}]++ > 0) return;
        if (!add({kind, path})) polled[{kind, path}] = Signature::of(path);
        wake();
    }

    void unwatch(EventKind kind, const std::string& path) {
        const std::lock_guard lock(mutex);
        const auto it = counts.find({kind, path});
        if (it == counts.end() || --it->second > 0) return;
        counts.erase(it);
        polled.erase({kind, path});
        pending.erase({kind, path});
        remove({kind, path});
    }

    // --- The system's notifications ------------------------------------------------------
#ifdef __linux__
    // Folders are watched for their entries; a file is watched through its folder, which
    // also sees it replaced (atomic saves rename a new file over it) or created.
    int fd = -1;
    std::map<std::string, int> wds;   // folder → watch descriptor
    std::map<int, std::string> dirs;  // watch descriptor → folder

    void init() { fd = ::inotify_init1(IN_NONBLOCK | IN_CLOEXEC); }
    void shutdown() { ::close(fd); }

    bool needDir(const std::string& dir) {
        if (wds.count(dir)) return true;
        if (fd < 0) return false;
        const int wd = ::inotify_add_watch(fd, dir.c_str(),
                                           IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO | IN_MODIFY |
                                               IN_CLOSE_WRITE | IN_ATTRIB | IN_DELETE_SELF | IN_MOVE_SELF | IN_ONLYDIR);
        if (wd < 0) return false;  // no such folder, or no watches left: polled
        wds[dir] = wd;
        dirs[wd] = dir;
        return true;
    }
    bool add(const Key& key) {
        return needDir(key.first == EventKind::FolderChanged ? key.second : parentOf(key.second));
    }
    bool usedBy(const std::string& dir) const {
        for (const auto& [key, count] : counts)
            if ((key.first == EventKind::FolderChanged ? key.second : parentOf(key.second)) == dir) return true;
        return false;
    }
    void remove(const Key& key) {
        const std::string dir = key.first == EventKind::FolderChanged ? key.second : parentOf(key.second);
        const auto it = wds.find(dir);
        if (it == wds.end() || usedBy(dir)) return;
        ::inotify_rm_watch(fd, it->second);
        dirs.erase(it->second);
        wds.erase(it);
    }
    void retry(const Key& key) {  // a polled path may be watchable again
        if (Signature::of(key.first == EventKind::FolderChanged ? key.second : parentOf(key.second)).exists && add(key))
            polled.erase(key);
    }
    void waitAndRead(int timeout) {
        pollfd fds[2] = {{fd, POLLIN, 0}, {wakeRead, POLLIN, 0}};
        if (::poll(fds, 2, timeout) <= 0 || !(fds[0].revents & POLLIN)) return;
        alignas(inotify_event) char buf[64 * 1024];
        const std::lock_guard lock(mutex);
        for (ssize_t n; (n = ::read(fd, buf, sizeof buf)) > 0;) {
            for (char* p = buf; p < buf + n;) {
                const auto* e = reinterpret_cast<const inotify_event*>(p);
                p += sizeof(inotify_event) + e->len;
                const auto it = dirs.find(e->wd);
                if (it == dirs.end()) continue;
                const std::string dir = it->second;
                if (e->mask & (IN_DELETE_SELF | IN_MOVE_SELF | IN_IGNORED)) {
                    // The folder is gone: what was watched in it is polled until it is back.
                    changed(EventKind::FolderChanged, dir);
                    wds.erase(dir);
                    dirs.erase(e->wd);
                    for (const auto& [key, count] : counts)
                        if ((key.first == EventKind::FolderChanged ? key.second : parentOf(key.second)) == dir) {
                            polled[key] = Signature::of(key.second);
                            if (key.first == EventKind::FileChanged) changed(key.first, key.second);
                        }
                    continue;
                }
                if (e->len == 0) continue;
                const std::string child = dir == "/" ? "/" + std::string(e->name) : dir + '/' + e->name;
                if (e->mask & (IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO)) changed(EventKind::FolderChanged, dir);
                changed(EventKind::FileChanged, child);
            }
        }
    }
#else
    // kqueue watches open files: each watched file or folder has its own descriptor. A file
    // replaced by an atomic save keeps the old one, so a deleted or renamed path is opened
    // again (polled until it exists).
    int kq = -1;
    std::map<Key, int> fds;  // watched path → its descriptor

    void init() {
        kq = ::kqueue();
        struct kevent change;  // the wake pipe wakes kevent() too
        EV_SET(&change, uintptr_t(wakeRead), EVFILT_READ, EV_ADD, 0, 0, nullptr);
        if (kq >= 0) ::kevent(kq, &change, 1, nullptr, 0, nullptr);
    }
    void shutdown() {
        for (const auto& [key, fd] : fds) ::close(fd);
        ::close(kq);
    }
    bool add(const Key& key) {
        if (kq < 0) return false;
#ifdef O_EVTONLY
        const int fd = ::open(key.second.c_str(), O_EVTONLY | O_CLOEXEC);
#else
        const int fd = ::open(key.second.c_str(), O_RDONLY | O_CLOEXEC);
#endif
        if (fd < 0) return false;
        struct kevent change;
        EV_SET(&change, uintptr_t(fd), EVFILT_VNODE, EV_ADD | EV_CLEAR,
               NOTE_WRITE | NOTE_EXTEND | NOTE_DELETE | NOTE_RENAME | NOTE_ATTRIB | NOTE_LINK | NOTE_REVOKE, 0, nullptr);
        if (::kevent(kq, &change, 1, nullptr, 0, nullptr) != 0) {
            ::close(fd);
            return false;
        }
        fds[key] = fd;
        return true;
    }
    void remove(const Key& key) {
        const auto it = fds.find(key);
        if (it == fds.end()) return;
        ::close(it->second);  // closing removes it from the kqueue
        fds.erase(it);
    }
    void retry(const Key& key) {
        if (add(key)) polled.erase(key);
    }
    void waitAndRead(int timeout) {
        if (kq < 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(timeout));
            return;
        }
        struct kevent events[64];
        const timespec wait{timeout / 1000, long(timeout % 1000) * 1000000};
        const int n = ::kevent(kq, nullptr, 0, events, 64, &wait);
        const std::lock_guard lock(mutex);
        for (int i = 0; i < n; ++i) {
            if (events[i].filter != EVFILT_VNODE) continue;  // the wake pipe
            const int fd = int(events[i].ident);
            const auto it = std::find_if(fds.begin(), fds.end(), [fd](const auto& entry) { return entry.second == fd; });
            if (it == fds.end()) continue;
            const Key key = it->first;
            changed(key.first, key.second);
            if (events[i].fflags & (NOTE_DELETE | NOTE_RENAME | NOTE_REVOKE)) {
                remove(key);
                if (!add(key)) polled[key] = Signature::of(key.second);  // gone: back when it exists
            }
        }
    }
#endif
};

Watcher::Watcher(Output& out) : impl_(std::make_unique<Impl>(out)) {}
Watcher::~Watcher() = default;

void Watcher::watch(EventKind kind, const std::string& path) {
    impl_->watch(kind, path);
}

void Watcher::unwatch(EventKind kind, const std::string& path) {
    impl_->unwatch(kind, path);
}

}  // namespace agent

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// plumacode-agent: the remote side of "open a folder over SSH" (phase 7). PlumaCode starts it
// on the server through ssh (shared/Bootstrap.h) and talks to it on stdin and stdout with the
// protocol of shared/Protocol.h: file and search operations, and git (GT-44): no other
// program (R-10). It runs as the ssh user, opens no port, and exits when the connection closes.
//
//   plumacode-agent [AGENTS-FOLDER]    serve on stdin/stdout (the folder: for R-06's clean-up)
//   plumacode-agent --version

#include <pwd.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/utsname.h>
#include <unistd.h>

#include <climits>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "Install.h"
#include "Operations.h"
#include "Output.h"
#include "Watcher.h"

#ifndef PLUMACODE_AGENT_VERSION
#define PLUMACODE_AGENT_VERSION "0.0.0"
#endif

namespace agent {

namespace {

// Quick requests share a few threads; ListFiles, FindInFiles and RunGit get one each, so a long
// search never holds up opening a file.
class Pool {
public:
    explicit Pool(int threads) {
        for (int i = 0; i < threads; ++i)
            threads_.emplace_back([this] {
                for (;;) {
                    std::function<void()> task;
                    {
                        std::unique_lock lock(mutex_);
                        ready_.wait(lock, [this] { return !tasks_.empty(); });
                        task = std::move(tasks_.front());
                        tasks_.pop_front();
                    }
                    task();
                }
            });
        for (std::thread& t : threads_) t.detach();  // the process ends with _exit()
    }
    void run(std::function<void()> task) {
        {
            const std::lock_guard lock(mutex_);
            tasks_.push_back(std::move(task));
        }
        ready_.notify_one();
    }

private:
    std::mutex mutex_;
    std::condition_variable ready_;
    std::deque<std::function<void()>> tasks_;
    std::vector<std::thread> threads_;
};

std::string home() {
    if (const char* h = ::getenv("HOME"); h && *h) return h;
    if (const passwd* pw = ::getpwuid(::getuid())) return pw->pw_dir;
    return "/";
}

class Server {
public:
    Server() : watcher_(out_), pool_(4) {}

    void hello(uint32_t id) {
        utsname u {};
        ::uname(&u);
        protocol::Writer w;
        w.u32(protocol::kVersion).str(PLUMACODE_AGENT_VERSION).str(u.sysname).str(u.machine).str(home());
        out_.send(id, protocol::HelloReply, w.payload());
    }

    // Reads frames until the connection closes.
    void serve() {
        std::string buf;
        char chunk[64 * 1024];
        for (;;) {
            const ssize_t n = ::read(0, chunk, sizeof chunk);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) return;
            buf.append(chunk, size_t(n));
            size_t at = 0;
            while (buf.size() - at >= 4) {
                protocol::Reader header(std::string_view(buf).substr(at, 4));
                const uint32_t size = header.u32();
                if (size < 5 || size > protocol::kMaxFrame) return;  // not our protocol
                if (buf.size() - at - 4 < size) break;
                std::string frame = buf.substr(at + 4, size);
                at += 4 + size;
                handle(std::move(frame));
            }
            buf.erase(0, at);
        }
    }

private:
    void handle(std::string frame) {
        protocol::Reader head(std::string_view(frame).substr(0, 5));
        const uint32_t id = head.u32();
        const auto type = protocol::Type(head.u8());
        auto payload = std::make_shared<std::string>(frame.substr(5));
        auto quick = [this, id, payload](void (*op)(Output&, uint32_t, protocol::Reader&)) {
            pool_.run([this, id, payload, op] {
                protocol::Reader in(*payload);
                op(out_, id, in);
            });
        };
        // QA-02: a quick one that a Cancel can stop (in the pool, with its flag).
        auto cancellable = [this, id, payload](void (*op)(Output&, uint32_t, protocol::Reader&, const std::atomic<bool>&)) {
            auto cancel = std::make_shared<std::atomic<bool>>(false);
            {
                const std::lock_guard lock(cancelMutex_);
                cancels_[id] = cancel;
            }
            pool_.run([this, id, payload, op, cancel] {
                protocol::Reader in(*payload);
                op(out_, id, in, *cancel);
                const std::lock_guard lock(cancelMutex_);
                cancels_.erase(id);
            });
        };
        auto longRunning = [this, id, payload](void (*op)(Output&, uint32_t, protocol::Reader&, const std::atomic<bool>&)) {
            auto cancel = std::make_shared<std::atomic<bool>>(false);
            {
                const std::lock_guard lock(cancelMutex_);
                cancels_[id] = cancel;
            }
            std::thread([this, id, payload, op, cancel] {
                protocol::Reader in(*payload);
                op(out_, id, in, *cancel);
                const std::lock_guard lock(cancelMutex_);
                cancels_.erase(id);
            }).detach();
        };
        switch (type) {
        case protocol::Hello: hello(id); break;
        case protocol::Stat: quick(&agent::stat); break;
        case protocol::ListDirectory: quick(&listDirectory); break;
        case protocol::ReadFile: cancellable(&readFile); break;
        case protocol::ReadRange: quick(&readRange); break;
        case protocol::WriteFile: quick(&writeFile); break;
        case protocol::CreateFile: quick(&createFile); break;
        case protocol::RemoveFile: quick(&removeFile); break;
        case protocol::MakeFolder: quick(&makeFolder); break;
        case protocol::Rename: quick(&agent::rename); break;
        case protocol::RemoveTree: quick(&removeTree); break;
        case protocol::CopyTree: quick(&copyTree); break;
        case protocol::RunGit: longRunning(&runGit); break;
        case protocol::ListFiles: longRunning(&listFiles); break;
        case protocol::FindInFiles: longRunning(&findInFiles); break;
        case protocol::OpenTerminal:
            reserveTerminal(id);
            longRunning(&openTerminal);
            break;
        case protocol::TerminalState: quick(&terminalState); break;
        case protocol::TerminalInput: {
            protocol::Reader in(*payload);
            const uint32_t terminal = in.u32();
            const std::string_view bytes = in.str();
            if (in.ok()) terminalInput(terminal, bytes);
            break;
        }
        case protocol::TerminalResize: {
            protocol::Reader in(*payload);
            const uint32_t terminal = in.u32();
            const uint32_t rows = in.u32();
            const uint32_t columns = in.u32();
            if (in.ok()) terminalResize(terminal, std::min<uint32_t>(rows, 1000), std::min<uint32_t>(columns, 1000));
            break;
        }
        case protocol::Watch:
        case protocol::Unwatch: {
            protocol::Reader in(*payload);
            const auto kind = protocol::EventKind(in.u8());
            const std::string path(in.str());
            if (!in.ok() || uint8_t(kind) > 1) {
                out_.error(id, protocol::ErrorCode::Invalid, "malformed request");
                break;
            }
            if (type == protocol::Watch) watcher_.watch(kind, path);
            else watcher_.unwatch(kind, path);
            out_.send(id, protocol::Done);
            break;
        }
        case protocol::Cancel: {
            protocol::Reader in(*payload);
            const uint32_t which = in.u32();
            const std::lock_guard lock(cancelMutex_);
            if (const auto it = cancels_.find(which); it != cancels_.end()) *it->second = true;
            break;
        }
        case protocol::Quit: _exit(0);
        default: out_.error(id, protocol::ErrorCode::Invalid, "unknown request"); break;
        }
    }

    Output out_;
    Watcher watcher_;
    Pool pool_;
    std::mutex cancelMutex_;
    std::map<uint32_t, std::shared_ptr<std::atomic<bool>>> cancels_;
};

}  // namespace

}  // namespace agent

int main(int argc, char** argv) {
    if (argc > 1 && std::string_view(argv[1]) == "--version") {
        std::puts(PLUMACODE_AGENT_VERSION);
        return 0;
    }
    ::signal(SIGPIPE, SIG_IGN);  // a closed connection shows as a failed write
    if (argc > 1) {
        char self[PATH_MAX];
        if (::realpath(argv[0], self)) {
            const std::string path = self;
            agent::holdAndClean(argv[1], path.substr(0, path.rfind('/')));
        }
    }
    static agent::Server server;  // never destroyed: the process ends with _exit()
    server.hello(0);              // says hello at once: the client need not ask
    server.serve();
    _exit(0);
}

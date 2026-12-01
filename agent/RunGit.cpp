// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// GT-44: RunGit runs the server's git for the repository window, as the application runs the
// local one (git/GitRunner.cpp): in a folder, with arguments, a few variables and an input. The
// program is always "git" from the agent's PATH, never one the client names (R-10).

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "Operations.h"

extern char** environ;

namespace agent {

namespace {

// Pipes are made and the child forked under it, so a child forked by another thread at that
// moment does not keep this child's pipes open (no pipe2() on macOS).
std::mutex spawnMutex;

bool cloexecPipe(int fds[2]) {
    if (::pipe(fds) != 0) return false;
    ::fcntl(fds[0], F_SETFD, FD_CLOEXEC);
    ::fcntl(fds[1], F_SETFD, FD_CLOEXEC);
    return true;
}

// git as execvp would find it, looked up before forking (only exec happens in the child).
std::string findGit() {
    const char* path = ::getenv("PATH");
    std::string dirs = path && *path ? path : "/usr/local/bin:/usr/bin:/bin";
    size_t at = 0;
    while (at <= dirs.size()) {
        size_t end = dirs.find(':', at);
        if (end == std::string::npos) end = dirs.size();
        std::string dir = dirs.substr(at, end - at);
        if (dir.empty()) dir = ".";
        const std::string candidate = dir + "/git";
        struct stat st {};
        if (::stat(candidate.c_str(), &st) == 0 && S_ISREG(st.st_mode) && ::access(candidate.c_str(), X_OK) == 0) return candidate;
        at = end + 1;
    }
    return {};
}

void setNonBlocking(int fd) { ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK); }

void exited(Output& out, uint32_t id, bool started, int32_t code) {
    protocol::Writer w;
    w.u8(started ? 1 : 0).i32(code);
    out.send(id, protocol::Exited, w.payload());
}

}  // namespace

void runGit(Output& out, uint32_t id, Reader& in, const std::atomic<bool>& cancel) {
    const std::string folder(in.str());
    std::vector<std::string> args{"git"};
    for (uint32_t n = in.u32(); in.ok() && n > 0; --n) args.emplace_back(in.str());
    std::map<std::string, std::string> variables;
    for (uint32_t n = in.u32(); in.ok() && n > 0; --n) {
        std::string name(in.str());
        variables[name] = std::string(in.str());
    }
    std::string input(in.str());
    if (!in.ok()) return out.error(id, protocol::ErrorCode::Invalid, "malformed request");
    for (const auto& [name, value] : variables)
        if (name.empty() || name.find('=') != std::string::npos) return out.error(id, protocol::ErrorCode::Invalid, "malformed request");

    const std::string git = findGit();
    if (git.empty()) return exited(out, id, false, -1);

    // Everything the child needs, made before forking.
    std::vector<std::string> env;
    for (char** e = environ; *e; ++e) {
        const std::string entry = *e;
        const std::string name = entry.substr(0, entry.find('='));
        if (!variables.count(name)) env.push_back(entry);
    }
    for (const auto& [name, value] : variables) env.push_back(name + "=" + value);
    std::vector<char*> argv, envp;
    for (std::string& a : args) argv.push_back(a.data());
    argv.push_back(nullptr);
    for (std::string& e : env) envp.push_back(e.data());
    envp.push_back(nullptr);

    int inPipe[2], outPipe[2], errPipe[2], status[2];
    pid_t pid = -1;
    {
        const std::lock_guard lock(spawnMutex);
        if (!cloexecPipe(inPipe)) return out.systemError(id, errno, "pipe");
        if (!cloexecPipe(outPipe) || !cloexecPipe(errPipe) || !cloexecPipe(status)) {
            const int error = errno;
            for (int fd : {inPipe[0], inPipe[1]}) ::close(fd);
            return out.systemError(id, error, "pipe");
        }
        pid = ::fork();
        if (pid == 0) {
            // The child: only async-signal-safe calls until exec. A session of its own: an ssh
            // that git runs cannot ask on a terminal, and Cancel kills its whole group.
            ::setsid();
            ::dup2(inPipe[0], 0);
            ::dup2(outPipe[1], 1);
            ::dup2(errPipe[1], 2);
            if (::chdir(folder.c_str()) == 0) ::execve(git.c_str(), argv.data(), envp.data());
            const int error = errno;
            (void)!::write(status[1], &error, sizeof error);
            _exit(127);
        }
    }
    const int forkError = errno;
    for (int fd : {inPipe[0], outPipe[1], errPipe[1], status[1]}) ::close(fd);
    if (pid < 0) {
        for (int fd : {inPipe[1], outPipe[0], errPipe[0], status[0]}) ::close(fd);
        return out.systemError(id, forkError, "fork");
    }
    // exec closes the status pipe: nothing read means git started.
    int childError = 0;
    ssize_t got;
    do got = ::read(status[0], &childError, sizeof childError);
    while (got < 0 && errno == EINTR);
    ::close(status[0]);
    if (got == ssize_t(sizeof childError)) {
        for (int fd : {inPipe[1], outPipe[0], errPipe[0]}) ::close(fd);
        ::waitpid(pid, nullptr, 0);
        // The folder is not there: say so, as for any other request about a path.
        if (childError == ENOENT || childError == ENOTDIR || childError == EACCES) {
            struct stat st {};
            if (::stat(folder.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) return out.systemError(id, childError == EACCES ? EACCES : ENOENT, folder);
        }
        return exited(out, id, false, -1);
    }

    int stdinFd = inPipe[1];
    size_t written = 0;
    if (input.empty()) {
        ::close(stdinFd);
        stdinFd = -1;
    } else {
        setNonBlocking(stdinFd);
    }
    int fds[2] = {outPipe[0], errPipe[0]};
    bool killed = false;
    auto killedAt = std::chrono::steady_clock::time_point();
    char buf[64 * 1024];
    while (fds[0] >= 0 || fds[1] >= 0) {
        pollfd p[3];
        int n = 0;
        int stream[3];
        for (int i = 0; i < 2; ++i)
            if (fds[i] >= 0) {
                p[n] = {fds[i], POLLIN, 0};
                stream[n++] = i + 1;
            }
        if (stdinFd >= 0) {
            p[n] = {stdinFd, POLLOUT, 0};
            stream[n++] = 0;
        }
        const int ready = ::poll(p, nfds_t(n), 100);
        if (cancel && !killed) {
            ::kill(-pid, SIGTERM);
            killed = true;
            killedAt = std::chrono::steady_clock::now();
        } else if (killed && std::chrono::steady_clock::now() - killedAt > std::chrono::seconds(2)) {
            ::kill(-pid, SIGKILL);
        }
        if (ready < 0 && errno != EINTR) break;
        if (ready <= 0) continue;
        for (int i = 0; i < n; ++i) {
            if (!p[i].revents) continue;
            if (stream[i] == 0) {
                const ssize_t w = ::write(stdinFd, input.data() + written, input.size() - written);
                if (w > 0) written += size_t(w);
                if ((w < 0 && errno != EAGAIN && errno != EINTR) || written == input.size()) {
                    ::close(stdinFd);
                    stdinFd = -1;
                }
                continue;
            }
            int& fd = fds[stream[i] - 1];
            const ssize_t r = ::read(fd, buf, sizeof buf);
            if (r > 0) {
                protocol::Writer w;
                w.u8(uint8_t(stream[i])).str(std::string_view(buf, size_t(r)));
                out.send(id, protocol::Output, w.payload());
            } else if (r == 0 || (errno != EINTR && errno != EAGAIN)) {
                ::close(fd);
                fd = -1;
            }
        }
    }
    if (stdinFd >= 0) ::close(stdinFd);
    int wstatus = 0;
    while (::waitpid(pid, &wstatus, 0) < 0 && errno == EINTR) {
    }
    exited(out, id, true, WIFEXITED(wstatus) && !killed ? WEXITSTATUS(wstatus) : -1);
}

}  // namespace agent

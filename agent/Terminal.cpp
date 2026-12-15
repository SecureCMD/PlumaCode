// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// TM-05: the integrated terminal in a folder on a server. OpenTerminal runs the user's shell on a
// pseudo-terminal and sends what it writes as it comes; TerminalInput and TerminalResize, other
// requests naming it, type into it and change its size; TerminalState says what runs in it and
// where. Cancel hangs it up, as closing a terminal window does.

#include <fcntl.h>
#include <poll.h>
#include <pwd.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#if defined(__APPLE__) && __has_include(<libproc.h>)
#include <libproc.h>
#define PLUMACODE_AGENT_LIBPROC 1
#endif

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "Operations.h"

extern char** environ;

namespace agent {

namespace {

struct Terminal {
    int master = -1;
    std::atomic<pid_t> pid = -1;
    int wake[2] = {-1, -1};  // a byte here: input to write
    std::mutex mutex;
    std::string input;  // typed, not yet taken by the terminal
};

std::mutex terminalsMutex;
std::map<uint32_t, std::shared_ptr<Terminal>> terminals;
// Forked under it, as RunGit does: another thread's child must not keep this one's descriptors.
std::mutex forkMutex;

std::shared_ptr<Terminal> terminalOf(uint32_t id) {
    const std::lock_guard lock(terminalsMutex);
    const auto it = terminals.find(id);
    return it == terminals.end() ? nullptr : it->second;
}

std::string userShell() {
    if (const char* shell = ::getenv("SHELL"); shell && *shell && ::access(shell, X_OK) == 0) return shell;
    if (const passwd* pw = ::getpwuid(::getuid()); pw && pw->pw_shell && *pw->pw_shell && ::access(pw->pw_shell, X_OK) == 0)
        return pw->pw_shell;
    return "/bin/sh";
}

void setWindowSize(int fd, uint32_t rows, uint32_t columns) {
    winsize size {};
    size.ws_row = (unsigned short)(rows ? rows : 24);
    size.ws_col = (unsigned short)(columns ? columns : 80);
    ::ioctl(fd, TIOCSWINSZ, &size);
}

void exited(Output& out, uint32_t id, bool started, int32_t code) {
    protocol::Writer w;
    w.u8(started ? 1 : 0).i32(code);
    out.send(id, protocol::Exited, w.payload());
}

std::string programOf(pid_t pid) {
#if defined(PLUMACODE_AGENT_LIBPROC)
    char name[2 * MAXCOMLEN + 1] = {};
    if (::proc_name(pid, name, sizeof name) > 0) return name;
    return {};
#elif defined(__linux__)
    const std::string path = "/proc/" + std::to_string(pid) + "/comm";
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return {};
    char buf[256];
    const ssize_t n = ::read(fd, buf, sizeof buf);
    ::close(fd);
    if (n <= 0) return {};
    std::string name(buf, size_t(n));
    while (!name.empty() && (name.back() == '\n' || name.back() == '\r')) name.pop_back();
    return name;
#else
    (void)pid;
    return {};
#endif
}

std::string folderOf(pid_t pid) {
#if defined(PLUMACODE_AGENT_LIBPROC)
    proc_vnodepathinfo info {};
    if (::proc_pidinfo(pid, PROC_PIDVNODEPATHINFO, 0, &info, sizeof info) == int(sizeof info)) return info.pvi_cdir.vip_path;
    return {};
#elif defined(__linux__)
    const std::string link = "/proc/" + std::to_string(pid) + "/cwd";
    char buf[4096];
    const ssize_t n = ::readlink(link.c_str(), buf, sizeof buf);
    return n > 0 ? std::string(buf, size_t(n)) : std::string();
#else
    (void)pid;
    return {};
#endif
}

}  // namespace

void openTerminal(Output& out, uint32_t id, Reader& in, const std::atomic<bool>& cancel) {
    const std::string folder(in.str());
    const uint32_t rows = std::min<uint32_t>(in.u32(), 1000);
    const uint32_t columns = std::min<uint32_t>(in.u32(), 1000);
    std::vector<std::string> variables;
    for (uint32_t n = in.u32(); in.ok() && n > 0; --n) variables.emplace_back(in.str());
    // Whatever way this ends, the terminal is forgotten (reserveTerminal() made it known).
    struct Forget {
        uint32_t id;
        ~Forget() {
            const std::lock_guard lock(terminalsMutex);
            terminals.erase(id);
        }
    } forgetAtEnd{id};
    if (!in.ok()) return out.error(id, protocol::ErrorCode::Invalid, "malformed request");
    for (const std::string& v : variables)
        if (v.find('=') == std::string::npos || v.front() == '=') return out.error(id, protocol::ErrorCode::Invalid, "malformed request");

    // Everything the child needs, made before forking: the shell as a login shell ("-zsh"),
    // the environment with the variables given over the agent's own.
    const std::string shell = userShell();
    const std::string base = shell.substr(shell.rfind('/') + 1);
    std::string argv0 = "-" + base;
    std::vector<std::string> env;
    for (char** e = environ; *e; ++e) {
        const std::string entry = *e;
        const std::string name = entry.substr(0, entry.find('=') + 1);
        bool given = false;
        for (const std::string& v : variables) given = given || v.compare(0, name.size(), name) == 0;
        if (!given) env.push_back(entry);
    }
    for (const std::string& v : variables) env.push_back(v);
    std::vector<char*> argv{argv0.data(), nullptr};
    std::vector<char*> envp;
    for (std::string& e : env) envp.push_back(e.data());
    envp.push_back(nullptr);
    const char* home = ::getenv("HOME");
    const std::string fallback = home && *home ? home : "/";
    // "~" and "~/…": the home folder (a task's "cwd", TK-03).
    std::string where = folder;
    if (where == "~" || where.rfind("~/", 0) == 0) where = fallback + where.substr(1);

    std::shared_ptr<Terminal> term = terminalOf(id);  // reserveTerminal()'s
    if (!term) term = std::make_shared<Terminal>();
    const int master = ::posix_openpt(O_RDWR | O_NOCTTY);
    if (master < 0) return out.systemError(id, errno, "posix_openpt");
    ::fcntl(master, F_SETFD, FD_CLOEXEC);
    if (::grantpt(master) != 0 || ::unlockpt(master) != 0) {
        const int error = errno;
        ::close(master);
        return out.systemError(id, error, "grantpt");
    }
    setWindowSize(master, rows, columns);
    if (::pipe(term->wake) != 0) {
        const int error = errno;
        ::close(master);
        return out.systemError(id, error, "pipe");
    }
    for (int fd : term->wake) ::fcntl(fd, F_SETFD, FD_CLOEXEC);
    ::fcntl(term->wake[0], F_SETFL, ::fcntl(term->wake[0], F_GETFL) | O_NONBLOCK);
    ::fcntl(term->wake[1], F_SETFL, ::fcntl(term->wake[1], F_GETFL) | O_NONBLOCK);
    int status[2];
    if (::pipe(status) != 0) {
        const int error = errno;
        for (int fd : {master, term->wake[0], term->wake[1]}) ::close(fd);
        return out.systemError(id, error, "pipe");
    }
    for (int fd : status) ::fcntl(fd, F_SETFD, FD_CLOEXEC);
    term->master = master;
    {
        const std::lock_guard lock(terminalsMutex);
        terminals[id] = term;
    }
    auto forget = [id] {
        const std::lock_guard lock(terminalsMutex);
        terminals.erase(id);
    };

    winsize size {};
    size.ws_row = (unsigned short)(rows ? rows : 24);
    size.ws_col = (unsigned short)(columns ? columns : 80);
    pid_t pid = -1;
    {
        const std::lock_guard lock(forkMutex);
        const char* slaveName = ::ptsname(master);
        const std::string slave = slaveName ? slaveName : "";
        pid = ::fork();
        if (pid == 0) {
            // The child: a session of its own with the terminal as its controlling one.
            ::setsid();
            const int fd = ::open(slave.c_str(), O_RDWR);
            if (fd >= 0) {
#ifdef TIOCSCTTY
                ::ioctl(fd, TIOCSCTTY, 0);
#endif
                // Its size again on this side: macOS forgets one set before it was opened.
                ::ioctl(fd, TIOCSWINSZ, &size);
                ::dup2(fd, 0);
                ::dup2(fd, 1);
                ::dup2(fd, 2);
                if (fd > 2) ::close(fd);
                ::signal(SIGPIPE, SIG_DFL);
                if (::chdir(where.c_str()) != 0) (void)!::chdir(fallback.c_str());
                ::execve(shell.c_str(), argv.data(), envp.data());
            }
            const int error = errno;
            (void)!::write(status[1], &error, sizeof error);
            _exit(127);
        }
    }
    const int forkError = errno;
    ::close(status[1]);
    if (pid < 0) {
        forget();
        for (int fd : {master, term->wake[0], term->wake[1], status[0]}) ::close(fd);
        return out.systemError(id, forkError, "fork");
    }
    int childError = 0;
    ssize_t got;
    do got = ::read(status[0], &childError, sizeof childError);
    while (got < 0 && errno == EINTR);
    ::close(status[0]);
    if (got == ssize_t(sizeof childError)) {
        forget();
        for (int fd : {master, term->wake[0], term->wake[1]}) ::close(fd);
        ::waitpid(pid, nullptr, 0);
        return exited(out, id, false, -1);
    }

    term->pid = pid;
    ::fcntl(master, F_SETFL, ::fcntl(master, F_GETFL) | O_NONBLOCK);

    bool hungUp = false;
    // What is typed waits for the shell to show something (its prompt): written before, a shell
    // starting up may throw it away (macOS's does). At most two seconds.
    bool shown = false;
    const auto openedAt = std::chrono::steady_clock::now();
    char buf[64 * 1024];
    for (;;) {
        if (cancel && !hungUp) {
            ::kill(-pid, SIGHUP);
            ::kill(pid, SIGHUP);
            hungUp = true;
        }
        if (!shown && std::chrono::steady_clock::now() - openedAt > std::chrono::seconds(2)) shown = true;
        bool writing;
        {
            const std::lock_guard lock(term->mutex);
            writing = shown && !term->input.empty();
        }
        pollfd p[2] = {{master, short(POLLIN | (writing ? POLLOUT : 0)), 0}, {term->wake[0], POLLIN, 0}};
        const int ready = ::poll(p, 2, 100);
        if (ready < 0 && errno != EINTR) break;
        if (ready <= 0) {
            // The shell gone without the terminal saying so (macOS keeps it open while a
            // child it left behind does): it ended.
            int wstatus = 0;
            if (::waitpid(pid, &wstatus, WNOHANG) == pid) {
                // What it wrote last, then its end.
                for (ssize_t r; (r = ::read(master, buf, sizeof buf)) > 0;) {
                    protocol::Writer w;
                    w.u8(1).str(std::string_view(buf, size_t(r)));
                    out.send(id, protocol::Output, w.payload());
                }
                forget();
                for (int fd : {master, term->wake[0], term->wake[1]}) ::close(fd);
                return exited(out, id, true, WIFEXITED(wstatus) && !hungUp ? WEXITSTATUS(wstatus) : -1);
            }
            continue;
        }
        if (p[1].revents & POLLIN) {
            char drain[64];
            while (::read(term->wake[0], drain, sizeof drain) > 0) {
            }
        }
        if (p[0].revents & POLLOUT) {
            const std::lock_guard lock(term->mutex);
            const ssize_t w = ::write(master, term->input.data(), term->input.size());
            if (w > 0) term->input.erase(0, size_t(w));
        }
        if (p[0].revents & (POLLIN | POLLHUP | POLLERR)) {
            const ssize_t r = ::read(master, buf, sizeof buf);
            if (r > 0) {
                shown = true;
                protocol::Writer w;
                w.u8(1).str(std::string_view(buf, size_t(r)));
                out.send(id, protocol::Output, w.payload());
            } else if (r == 0 || (errno != EINTR && errno != EAGAIN)) {
                break;  // Linux: EIO once the last program on it has gone
            }
        }
    }
    forget();
    for (int fd : {master, term->wake[0], term->wake[1]}) ::close(fd);
    int wstatus = 0;
    while (::waitpid(pid, &wstatus, 0) < 0 && errno == EINTR) {
    }
    exited(out, id, true, WIFEXITED(wstatus) && !hungUp ? WEXITSTATUS(wstatus) : -1);
}

void reserveTerminal(uint32_t id) {
    const std::lock_guard lock(terminalsMutex);
    terminals[id] = std::make_shared<Terminal>();
}

void terminalInput(uint32_t terminal, std::string_view bytes) {
    const std::shared_ptr<Terminal> term = terminalOf(terminal);
    if (!term) return;
    {
        const std::lock_guard lock(term->mutex);
        term->input.append(bytes);
    }
    const char one = 1;
    if (term->wake[1] >= 0) (void)!::write(term->wake[1], &one, 1);
}

void terminalResize(uint32_t terminal, uint32_t rows, uint32_t columns) {
    if (const std::shared_ptr<Terminal> term = terminalOf(terminal); term && term->master >= 0) setWindowSize(term->master, rows, columns);
}

void terminalState(Output& out, uint32_t id, Reader& in) {
    const uint32_t terminal = in.u32();
    if (!in.ok()) return out.error(id, protocol::ErrorCode::Invalid, "malformed request");
    std::string program, folder;
    bool others = false;
    if (const std::shared_ptr<Terminal> term = terminalOf(terminal)) {
        const pid_t shell = term->pid.load();
        const pid_t group = ::tcgetpgrp(term->master);
        const pid_t front = group > 0 ? group : shell;
        if (front > 0) {
            program = programOf(front);
            folder = folderOf(front);
        }
        others = group > 0 && shell > 0 && group != shell && !program.empty();
        // A command that just ended (its group still named, itself gone): the shell.
        if (program.empty() && shell > 0) {
            program = programOf(shell);
            folder = folderOf(shell);
        }
        if (folder.empty() && shell > 0) folder = folderOf(shell);
    }
    protocol::Writer w;
    w.str(program).str(folder).u8(others ? 1 : 0);
    out.send(id, protocol::TerminalStateReply, w.payload());
}

}  // namespace agent

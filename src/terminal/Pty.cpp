// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "terminal/Pty.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSocketNotifier>
#include <QTimer>

#include <cerrno>
#include <csignal>
#include <algorithm>
#include <cstring>
#include <fcntl.h>
#include <pwd.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>
#include <vector>

#if defined(Q_OS_MACOS)
#include <libproc.h>
#include <util.h>
#else
#include <pty.h>
#endif

namespace plumacode {

namespace {

// A list of C strings that lives until it goes, ready before the fork (the child may only
// call what is safe after fork() in a program with threads).
struct CStrings {
    std::vector<QByteArray> owned;
    std::vector<char*> pointers;
    explicit CStrings(const QList<QByteArray>& strings) {
        owned.assign(strings.cbegin(), strings.cend());
        for (QByteArray& s : owned) pointers.push_back(s.data());
        pointers.push_back(nullptr);
    }
    char** data() { return pointers.data(); }
};

}  // namespace

Pty::Pty(QObject* parent) : PtyBase(parent) {}

Pty::~Pty() {
    if (pid_ > 0 && !finished_) {
        ::kill(-pid_t(pid_), SIGHUP);
        ::kill(pid_t(pid_), SIGHUP);
    }
    if (master_ >= 0) ::close(master_);
    if (pid_ > 0 && !finished_) {
        // A shell ends at once on a hang-up; one that does not is left to init (no zombie
        // as long as this program runs: it is reaped below if it ended).
        int status = 0;
        for (int i = 0; i < 20 && ::waitpid(pid_t(pid_), &status, WNOHANG) == 0; ++i) ::usleep(5000);
        if (::waitpid(pid_t(pid_), &status, WNOHANG) == 0) {
            ::kill(-pid_t(pid_), SIGKILL);
            ::kill(pid_t(pid_), SIGKILL);
            ::waitpid(pid_t(pid_), &status, 0);
        }
    }
}

QString Pty::userShell() {
    const QString shell = qEnvironmentVariable("SHELL");
    if (!shell.isEmpty() && QFileInfo(shell).isExecutable()) return shell;
    if (const passwd* pw = ::getpwuid(::getuid()); pw && pw->pw_shell && *pw->pw_shell) {
        const QString account = QString::fromLocal8Bit(pw->pw_shell);
        if (QFileInfo(account).isExecutable()) return account;
    }
    return QStringLiteral("/bin/sh");
}

QStringList Pty::shellArguments(const QString&) { return {QStringLiteral("-l")}; }

bool Pty::start(const QString& program, const QStringList& arguments, const QString& directory,
                const QStringList& environment, int rows, int columns, QString* error) {
    if (pid_ > 0) {
        if (error) *error = QStringLiteral("already started");
        return false;
    }
    const QFileInfo info(program);
    if (!info.isAbsolute() || !info.isExecutable()) {
        if (error) *error = QStringLiteral("%1: not a program").arg(program);
        return false;
    }
    QList<QByteArray> argv{QFile::encodeName(program)};
    for (const QString& a : arguments) argv << a.toLocal8Bit();
    QList<QByteArray> envp;
    for (const QString& e : environment) envp << e.toLocal8Bit();
    CStrings args(argv);
    CStrings env(envp);
    const QByteArray path = QFile::encodeName(program);
    const QByteArray dir = QFile::encodeName(directory.isEmpty() ? QDir::homePath() : directory);

    winsize size{};
    size.ws_row = (unsigned short)std::max(1, rows);
    size.ws_col = (unsigned short)std::max(1, columns);
    // Before the fork: sysconf may not be safe after it.
    const int maxDescriptor = int(std::min<long>(::sysconf(_SC_OPEN_MAX) > 0 ? ::sysconf(_SC_OPEN_MAX) : 1024, 65536));
    int master = -1;
    const pid_t pid = ::forkpty(&master, nullptr, nullptr, &size);
    if (pid < 0) {
        if (error) *error = QString::fromLocal8Bit(std::strerror(errno));
        return false;
    }
    if (pid == 0) {
        // The child: only what is safe after fork().
        for (int s = 1; s < NSIG; ++s) ::signal(s, SIG_DFL);
        sigset_t none;
        sigemptyset(&none);
        ::sigprocmask(SIG_SETMASK, &none, nullptr);
        // Nothing of this program's but the terminal (0, 1, 2).
        for (int fd = 3; fd < maxDescriptor; ++fd) ::close(fd);
        if (::chdir(dir.constData()) != 0) (void)::chdir("/");
        ::execve(path.constData(), args.data(), env.data());
        ::_exit(127);
    }
    master_ = master;
    pid_ = pid;
    ::fcntl(master_, F_SETFL, ::fcntl(master_, F_GETFL) | O_NONBLOCK);
    ::fcntl(master_, F_SETFD, FD_CLOEXEC);
    reader_ = new QSocketNotifier(master_, QSocketNotifier::Read, this);
    connect(reader_, &QSocketNotifier::activated, this, &Pty::readSome);
    writer_ = new QSocketNotifier(master_, QSocketNotifier::Write, this);
    writer_->setEnabled(false);
    connect(writer_, &QSocketNotifier::activated, this, &Pty::flush);
    // The shell may end while something it left in the background keeps the terminal open (no
    // EOF then): it is looked for now and then too.
    watcher_ = new QTimer(this);
    watcher_->setInterval(1000);
    connect(watcher_, &QTimer::timeout, this, [this] {
        if (finished_) return;
        int status = 0;
        const pid_t done = ::waitpid(pid_t(pid_), &status, WNOHANG);
        if (done <= 0) return;
        watcher_->stop();
        reader_->setEnabled(false);
        writer_->setEnabled(false);
        finished_ = true;
        emit finished(WIFEXITED(status) ? WEXITSTATUS(status) : -1);
    });
    watcher_->start();
    return true;
}

void Pty::readSome() {
    char buffer[64 * 1024];
    // Not more than a few reads at once: a program that writes without end (yes, cat of a
    // big file) leaves the window time to paint and to take keys.
    for (int i = 0; i < 4; ++i) {
        const ssize_t n = ::read(master_, buffer, sizeof buffer);
        if (n > 0) {
            emit output(QByteArray(buffer, n));
            if (size_t(n) < sizeof buffer) return;
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) return;
        // EOF, or EIO on Linux: the program and all it started closed the terminal.
        reader_->setEnabled(false);
        writer_->setEnabled(false);
        reap();
        return;
    }
}

void Pty::reap() {
    int status = 0;
    const pid_t done = ::waitpid(pid_t(pid_), &status, WNOHANG);
    if (done == 0) {
        // Closed the terminal but not ended yet: soon.
        if (!reaper_) {
            reaper_ = new QTimer(this);
            reaper_->setInterval(50);
            connect(reaper_, &QTimer::timeout, this, &Pty::reap);
        }
        if (!reaper_->isActive()) reaper_->start();
        return;
    }
    if (reaper_) reaper_->stop();
    if (watcher_) watcher_->stop();
    if (finished_) return;
    finished_ = true;
    int code = -1;
    if (done > 0 && WIFEXITED(status)) code = WEXITSTATUS(status);
    emit finished(code);
}

void Pty::write(const QByteArray& bytes) {
    if (master_ < 0 || finished_ || bytes.isEmpty()) return;
    pending_ += bytes;
    flush();
}

void Pty::flush() {
    while (!pending_.isEmpty()) {
        const ssize_t n = ::write(master_, pending_.constData(), size_t(pending_.size()));
        if (n > 0) {
            pending_.remove(0, n);
            continue;
        }
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && errno != EAGAIN) pending_.clear();  // gone
        break;
    }
    writer_->setEnabled(!pending_.isEmpty());
}

void Pty::resize(int rows, int columns) {
    if (master_ < 0) return;
    winsize size{};
    size.ws_row = (unsigned short)std::max(1, rows);
    size.ws_col = (unsigned short)std::max(1, columns);
    ::ioctl(master_, TIOCSWINSZ, &size);
}

bool Pty::othersInFront() const {
    if (master_ < 0 || finished_) return false;
    const pid_t group = ::tcgetpgrp(master_);
    return group > 0 && group != pid_t(pid_);
}

QString Pty::foregroundProgram() const {
    if (master_ < 0 || finished_) return {};
    const pid_t group = ::tcgetpgrp(master_);
    if (group <= 0) return {};
#if defined(Q_OS_MACOS)
    char name[2 * MAXCOMLEN + 1] = {};
    if (::proc_name(group, name, sizeof name) > 0) return QString::fromLocal8Bit(name);
    return {};
#else
    QFile comm(QStringLiteral("/proc/%1/comm").arg(group));
    if (!comm.open(QIODevice::ReadOnly)) return {};
    return QString::fromLocal8Bit(comm.readAll()).trimmed();
#endif
}

QString Pty::currentDirectory() const {
    if (master_ < 0 || finished_) return {};
    const pid_t group = ::tcgetpgrp(master_);
    for (const pid_t pid : {group, pid_t(pid_)}) {
        if (pid <= 0) continue;
#if defined(Q_OS_MACOS)
        struct proc_vnodepathinfo info = {};
        if (::proc_pidinfo(pid, PROC_PIDVNODEPATHINFO, 0, &info, sizeof info) == int(sizeof info) && info.pvi_cdir.vip_path[0])
            return QString::fromLocal8Bit(info.pvi_cdir.vip_path);
#else
        const QString target = QFileInfo(QStringLiteral("/proc/%1/cwd").arg(pid)).symLinkTarget();
        if (!target.isEmpty()) return target;
#endif
    }
    return {};
}

}  // namespace plumacode

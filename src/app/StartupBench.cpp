// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "app/StartupBench.h"

#include <QApplication>
#include <QDateTime>
#include <QEvent>
#include <QFile>
#include <QGuiApplication>
#include <QTimer>
#include <QWidget>

#include <cstdio>

#if defined(Q_OS_MACOS)
#include <mach/mach.h>
#include <sys/resource.h>
#include <sys/sysctl.h>
#include <unistd.h>
#elif defined(Q_OS_LINUX)
#include <sys/resource.h>
#include <unistd.h>
#elif defined(Q_OS_WIN)
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#endif

namespace {

// Milliseconds elapsed since the process was created, or -1 if unknown.
qint64 msSinceProcessStart() {
#if defined(Q_OS_MACOS)
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, getpid()};
    kinfo_proc info{};
    size_t size = sizeof(info);
    if (sysctl(mib, 4, &info, &size, nullptr, 0) != 0) return -1;
    const timeval start = info.kp_proc.p_starttime;
    const qint64 startMs = static_cast<qint64>(start.tv_sec) * 1000 + start.tv_usec / 1000;
    return QDateTime::currentMSecsSinceEpoch() - startMs;
#elif defined(Q_OS_LINUX)
    // Field 22 of /proc/self/stat is the start time in clock ticks since boot.
    QFile stat(QStringLiteral("/proc/self/stat"));
    QFile uptime(QStringLiteral("/proc/uptime"));
    if (!stat.open(QIODevice::ReadOnly) || !uptime.open(QIODevice::ReadOnly)) return -1;
    const QByteArray s = stat.readAll();
    const qsizetype close = s.lastIndexOf(')');  // the command name may contain spaces
    if (close < 0) return -1;
    const QList<QByteArray> fields = s.mid(close + 2).split(' ');
    if (fields.size() < 20) return -1;
    const double startSec = fields.at(19).toDouble() / static_cast<double>(sysconf(_SC_CLK_TCK));
    const double upSec = uptime.readAll().split(' ').value(0).toDouble();
    return static_cast<qint64>((upSec - startSec) * 1000.0);
#elif defined(Q_OS_WIN)
    FILETIME created, exited, kernel, user, now;
    if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) return -1;
    GetSystemTimePreciseAsFileTime(&now);
    const auto ticks = [](const FILETIME& t) {  // 100 ns
        return (static_cast<qint64>(t.dwHighDateTime) << 32) | t.dwLowDateTime;
    };
    return (ticks(now) - ticks(created)) / 10000;
#else
    return -1;
#endif
}

double footprintMiB() {
#if defined(Q_OS_MACOS)
    task_vm_info_data_t info{};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count) !=
        KERN_SUCCESS)
        return -1.0;
    return static_cast<double>(info.phys_footprint) / (1024.0 * 1024.0);
#elif defined(Q_OS_LINUX)
    QFile status(QStringLiteral("/proc/self/status"));
    if (!status.open(QIODevice::ReadOnly)) return -1.0;
    // /proc files report size 0, so atEnd() is true immediately: read everything at once.
    const QList<QByteArray> lines = status.readAll().split('\n');
    for (const QByteArray& line : lines) {
        if (line.startsWith("VmRSS:"))
            return line.mid(6).trimmed().split(' ').value(0).toDouble() / 1024.0;  // kB
    }
    return -1.0;
#elif defined(Q_OS_WIN)
    // The memory only this process uses (like phys_footprint on macOS), not the shared DLLs.
    PROCESS_MEMORY_COUNTERS_EX counters{};
    if (!GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                              sizeof(counters)))
        return -1.0;
    return static_cast<double>(counters.PrivateUsage) / (1024.0 * 1024.0);
#else
    return -1.0;
#endif
}

double peakRssMiB() {
#if defined(Q_OS_MACOS)
    rusage usage{};
    getrusage(RUSAGE_SELF, &usage);
    return static_cast<double>(usage.ru_maxrss) / (1024.0 * 1024.0);  // bytes on macOS
#elif defined(Q_OS_LINUX)
    rusage usage{};
    getrusage(RUSAGE_SELF, &usage);
    return static_cast<double>(usage.ru_maxrss) / 1024.0;  // KiB on Linux
#elif defined(Q_OS_WIN)
    PROCESS_MEMORY_COUNTERS counters{};
    if (!GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters))) return -1.0;
    return static_cast<double>(counters.PeakWorkingSetSize) / (1024.0 * 1024.0);
#else
    return -1.0;
#endif
}

}  // namespace

StartupBench::StartupBench() {
    clock_.start();
    marks_.append({"exec_to_main", msSinceProcessStart()});
}

void StartupBench::mark(const char* name) {
    marks_.append({name, clock_.elapsed()});
}

void StartupBench::watchFirstPaint(QWidget* widget) {
    widget->installEventFilter(this);
}

bool StartupBench::eventFilter(QObject* watched, QEvent* event) {
    if (!reported_ && event->type() == QEvent::Paint) {
        reported_ = true;
        // Report after the paint completes.
        QTimer::singleShot(0, this, [this] { report(); });
    }
    return QObject::eventFilter(watched, event);
}

void StartupBench::report() {
    mark("first_paint");
    for (const auto& [name, ms] : marks_) {
        std::printf("%s_ms=%lld ", name, static_cast<long long>(ms));
    }
    // The platform too (LIN-03: CI checks that Wayland is really used).
    // QByteArray::number, not %f: Qt sets the user's locale, which may write "28,7".
    std::printf("footprint_mib=%s peak_rss_mib=%s platform=%s\n",
                QByteArray::number(footprintMiB(), 'f', 1).constData(),
                QByteArray::number(peakRssMiB(), 'f', 1).constData(),
                qPrintable(QGuiApplication::platformName()));
    std::fflush(stdout);
    QApplication::quit();
}

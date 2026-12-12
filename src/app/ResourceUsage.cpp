// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "app/ResourceUsage.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTimer>

#include <algorithm>

#if defined(Q_OS_MACOS)
#include <libproc.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <sys/resource.h>
#include <unistd.h>
#elif defined(Q_OS_LINUX)
#include <unistd.h>
#elif defined(Q_OS_WIN)
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#include <tlhelp32.h>
#endif

namespace plumacode {

namespace {

#if defined(Q_OS_MACOS)

// rusage_info's times are in Mach time units (nanoseconds on Intel, not on Apple silicon).
qint64 machToNs(uint64_t t) {
    static const mach_timebase_info_data_t base = [] {
        mach_timebase_info_data_t b{};
        mach_timebase_info(&b);
        if (b.denom == 0) b = {1, 1};
        return b;
    }();
    return qint64(double(t) * base.numer / base.denom);
}

bool usageOf(pid_t pid, rusage_info_v4& info) {
    return proc_pid_rusage(pid, RUSAGE_INFO_V4, reinterpret_cast<rusage_info_t*>(&info)) == 0;
}

void sampleSelf(ResourceSample& s) {
    rusage_info_v4 info{};
    if (usageOf(getpid(), info)) {
        s.cpuNs = machToNs(info.ri_user_time + info.ri_system_time);
        s.memory = qint64(info.ri_phys_footprint);
        s.resident = qint64(info.ri_resident_size);
        s.readBytes = qint64(info.ri_diskio_bytesread);
        s.writeBytes = qint64(info.ri_diskio_byteswritten);
    }
    // The size of the list of descriptors, without reading it.
    const int fdBytes = proc_pidinfo(getpid(), PROC_PIDLISTFDS, 0, nullptr, 0);
    if (fdBytes > 0) {
        std::vector<proc_fdinfo> fds(size_t(fdBytes) / sizeof(proc_fdinfo) + 16);
        const int used = proc_pidinfo(getpid(), PROC_PIDLISTFDS, 0, fds.data(), int(fds.size() * sizeof(proc_fdinfo)));
        if (used >= 0) s.openFiles = used / int(sizeof(proc_fdinfo));
    }
    proc_taskinfo task{};
    if (proc_pidinfo(getpid(), PROC_PIDTASKINFO, 0, &task, sizeof(task)) == int(sizeof(task))) s.threads = task.pti_threadnum;
}

void sampleChildren(ResourceSample& s) {
    pid_t pids[256];
    const int bytes = proc_listchildpids(getpid(), pids, int(sizeof(pids)));
    // Older systems answer with the count, newer ones with the bytes.
    int n = bytes;
    if (n > int(sizeof(pids) / sizeof(pid_t))) n /= int(sizeof(pid_t));
    for (int i = 0; i < std::min<int>(n, 256); ++i) {
        rusage_info_v4 info{};
        if (pids[i] <= 0 || !usageOf(pids[i], info)) continue;
        char name[2 * MAXCOMLEN + 1] = {};
        proc_name(pids[i], name, sizeof(name));
        s.children.push_back({pids[i], QString::fromUtf8(name), machToNs(info.ri_user_time + info.ri_system_time),
                              qint64(info.ri_phys_footprint)});
    }
}

#elif defined(Q_OS_LINUX)

QByteArray readProc(const QString& path) {
    QFile f(path);
    // /proc files report size 0: read all at once.
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

// The fields of /proc/<pid>/stat after the name (which may hold spaces), from field 3 on.
QList<QByteArray> statFields(const QByteArray& stat, QString* name = nullptr) {
    const qsizetype open = stat.indexOf('('), close = stat.lastIndexOf(')');
    if (open < 0 || close < open) return {};
    if (name) *name = QString::fromUtf8(stat.mid(open + 1, close - open - 1));
    return stat.mid(close + 2).split(' ');
}

const qint64 kTick = [] {
    const long t = sysconf(_SC_CLK_TCK);
    return t > 0 ? qint64(1000000000) / t : qint64(10000000);
}();
const qint64 kPage = [] {
    const long p = sysconf(_SC_PAGESIZE);
    return p > 0 ? qint64(p) : qint64(4096);
}();

void sampleSelf(ResourceSample& s) {
    const QList<QByteArray> f = statFields(readProc(QStringLiteral("/proc/self/stat")));
    if (f.size() > 21) {
        s.cpuNs = (f[11].toLongLong() + f[12].toLongLong()) * kTick;  // utime, stime
        s.threads = f[17].toInt();
        s.resident = f[21].toLongLong() * kPage;
        s.memory = s.resident;
    }
    s.openFiles = int(QDir(QStringLiteral("/proc/self/fd")).entryList(QDir::AllEntries | QDir::System | QDir::NoDotAndDotDot).size()) - 1;  // without the one listing it
    for (const QByteArray& line : readProc(QStringLiteral("/proc/self/io")).split('\n')) {
        if (line.startsWith("read_bytes:")) s.readBytes = line.mid(11).trimmed().toLongLong();
        else if (line.startsWith("write_bytes:")) s.writeBytes = line.mid(12).trimmed().toLongLong();
    }
}

void sampleChildren(ResourceSample& s) {
    // The children of each thread (QProcess starts them from the main one, others may too).
    QList<qint64> pids;
    const QStringList tasks = QDir(QStringLiteral("/proc/self/task")).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    bool listed = false;
    for (const QString& tid : tasks) {
        QFile f(QStringLiteral("/proc/self/task/%1/children").arg(tid));
        if (!f.open(QIODevice::ReadOnly)) continue;
        listed = true;
        for (const QByteArray& pid : f.readAll().split(' '))
            if (pid.trimmed().toLongLong() > 0) pids.append(pid.trimmed().toLongLong());
    }
    if (!listed) {  // a kernel without the children file: every process, by its parent
        const qint64 self = getpid();
        for (const QString& entry : QDir(QStringLiteral("/proc")).entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            bool number = false;
            const qint64 pid = entry.toLongLong(&number);
            if (!number) continue;
            const QList<QByteArray> f = statFields(readProc(QStringLiteral("/proc/%1/stat").arg(pid)));
            if (f.size() > 1 && f[1].toLongLong() == self) pids.append(pid);
        }
    }
    for (const qint64 pid : std::as_const(pids)) {
        QString name;
        const QList<QByteArray> f = statFields(readProc(QStringLiteral("/proc/%1/stat").arg(pid)), &name);
        if (f.size() <= 21) continue;
        s.children.push_back({pid, name, (f[11].toLongLong() + f[12].toLongLong()) * kTick, f[21].toLongLong() * kPage});
    }
}

#elif defined(Q_OS_WIN)

qint64 ns(const FILETIME& t) {  // 100 ns units
    return ((qint64(t.dwHighDateTime) << 32) | t.dwLowDateTime) * 100;
}

void sampleSelf(ResourceSample& s) {
    const HANDLE self = GetCurrentProcess();
    FILETIME created, exited, kernel, user;
    if (GetProcessTimes(self, &created, &exited, &kernel, &user)) s.cpuNs = ns(kernel) + ns(user);
    PROCESS_MEMORY_COUNTERS_EX m{};
    if (GetProcessMemoryInfo(self, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m), sizeof(m))) {
        s.memory = qint64(m.PrivateUsage);
        s.resident = qint64(m.WorkingSetSize);
    }
    DWORD handles = 0;
    if (GetProcessHandleCount(self, &handles)) s.openFiles = int(handles);
    IO_COUNTERS io{};
    if (GetProcessIoCounters(self, &io)) {
        s.readBytes = qint64(io.ReadTransferCount);
        s.writeBytes = qint64(io.WriteTransferCount);
    }
}

// One look at every process gives our threads and our children.
void sampleSnapshot(ResourceSample& s, bool withChildren) {
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return;
    const DWORD self = GetCurrentProcessId();
    FILETIME selfCreated{}, e, k, u;
    GetProcessTimes(GetCurrentProcess(), &selfCreated, &e, &k, &u);
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL ok = Process32FirstW(snapshot, &entry); ok; ok = Process32NextW(snapshot, &entry)) {
        if (entry.th32ProcessID == self) s.threads = int(entry.cntThreads);
        if (!withChildren || entry.th32ParentProcessID != self) continue;
        const HANDLE child = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID);
        if (!child) continue;
        FILETIME created, exited, kernel, user;
        // A process started before us has an old parent number that is ours now: not ours.
        if (GetProcessTimes(child, &created, &exited, &kernel, &user) && CompareFileTime(&created, &selfCreated) >= 0) {
            PROCESS_MEMORY_COUNTERS m{};
            const qint64 memory = GetProcessMemoryInfo(child, &m, sizeof(m)) ? qint64(m.WorkingSetSize) : -1;
            s.children.push_back({qint64(entry.th32ProcessID), QString::fromWCharArray(entry.szExeFile), ns(kernel) + ns(user), memory});
        }
        CloseHandle(child);
    }
    CloseHandle(snapshot);
}

#endif

}  // namespace

ResourceSample sampleResources(bool withChildren) {
    ResourceSample s;
#if defined(Q_OS_MACOS) || defined(Q_OS_LINUX)
    sampleSelf(s);
    if (withChildren) sampleChildren(s);
#elif defined(Q_OS_WIN)
    sampleSelf(s);
    sampleSnapshot(s, withChildren);
#else
    Q_UNUSED(withChildren);
#endif
    return s;
}

// ---------------------------------------------------------------------------------------------

ResourceSampler* ResourceSampler::instance() {
    static ResourceSampler* sampler = new ResourceSampler(QCoreApplication::instance());
    return sampler;
}

ResourceSampler::ResourceSampler(QObject* parent) : QObject(parent) {
    clock_.start();
    timer_ = new QTimer(this);
    timer_->setInterval(kIntervalMs);
    connect(timer_, &QTimer::timeout, this, &ResourceSampler::sampleNow);
}

void ResourceSampler::acquire() {
    if (users_++ > 0) return;
    // A gap since the last sample: rates over it would mean nothing.
    lastAt_ = -1;
    sampleNow();
    timer_->start();
}

void ResourceSampler::release() {
    if (users_ == 0 || --users_ > 0) return;
    timer_->stop();
}

bool ResourceSampler::isRunning() const { return timer_->isActive(); }

void ResourceSampler::sampleNow() {
    const qint64 now = clock_.elapsed();
    ResourceSample s = sampleResources(true);
    QHash<qint64, qint64> childCpu;
    std::vector<Child> children;
    Point p;
    p.atMs = now;
    p.memory = std::max<qint64>(0, s.memory);
    p.threads = std::max(0, s.threads);
    p.openFiles = std::max(0, s.openFiles);
    p.children = int(s.children.size());
    const double seconds = lastAt_ >= 0 ? double(now - lastAt_) / 1000.0 : 0;
    for (const ProcessUsage& c : s.children) {
        childCpu.insert(c.pid, c.cpuNs);
        p.childrenMemory += std::max<qint64>(0, c.memory);
        // A process seen before: what it used since; a new one: all it used (since it started).
        const qint64 before = childCpu_.value(c.pid, 0);
        const qint64 used = std::max<qint64>(0, c.cpuNs - before);
        childrenCpuNs_ += used;
        Child child{c.pid, c.name, 0, std::max<qint64>(0, c.memory)};
        if (seconds > 0) {
            child.cpu = double(used) / 1e7 / seconds;
            p.childrenCpu += child.cpu;
        }
        children.push_back(child);
    }
    if (seconds > 0) {
        p.cpu = s.cpuNs >= 0 && last_.cpuNs >= 0 ? double(s.cpuNs - last_.cpuNs) / 1e7 / seconds : 0;
        p.readPerSecond = s.readBytes >= 0 && last_.readBytes >= 0 ? double(s.readBytes - last_.readBytes) / seconds : 0;
        p.writePerSecond = s.writeBytes >= 0 && last_.writeBytes >= 0 ? double(s.writeBytes - last_.writeBytes) / seconds : 0;
        p.cpu = std::max(0.0, p.cpu);
        p.readPerSecond = std::max(0.0, p.readPerSecond);
        p.writePerSecond = std::max(0.0, p.writePerSecond);
    }
    std::sort(children.begin(), children.end(), [](const Child& a, const Child& b) { return a.cpu > b.cpu; });
    // The first sample after a gap only sets where rates count from.
    if (lastAt_ >= 0) {
        history_.push_back(p);
        while (history_.size() > size_t(kHistory)) history_.pop_front();
    }
    lastAt_ = now;
    last_ = std::move(s);
    childCpu_ = std::move(childCpu);
    children_ = std::move(children);
    emit sampled();
}

}  // namespace plumacode

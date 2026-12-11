// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// RM-01: what PlumaCode itself uses: CPU time, memory, bytes read and written on disk, threads,
// and the same for the processes it started that are still running (git, ssh…).
//
// RM-02, RM-04: ResourceSampler takes a sample a second while something shows them (the
// Resource Monitor window, the status bar's field) and keeps the last five minutes.

#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QString>

#include <deque>
#include <vector>

class QTimer;

namespace plumacode {

struct ProcessUsage {
    qint64 pid = 0;
    QString name;
    qint64 cpuNs = -1;   // user + system, since it started
    qint64 memory = -1;  // bytes
};

// -1: not known on this system.
struct ResourceSample {
    qint64 cpuNs = -1;  // this process, every thread, user + system, since it started
    // The memory the system counts as PlumaCode's (macOS: the physical footprint, as Activity
    // Monitor; Windows: private bytes, as Task Manager; Linux: resident).
    qint64 memory = -1;
    qint64 resident = -1;
    // Since it started. macOS and Linux: what went to or came from the disk (a file read
    // again from the cache does not count); Windows: all reads and writes (files, pipes).
    qint64 readBytes = -1;
    qint64 writeBytes = -1;
    int threads = -1;
    int openFiles = -1;  // RM-05: files, pipes and sockets open (macOS limits a program from the Dock to 256)
    std::vector<ProcessUsage> children;  // the processes it started, still running
};

// Reads it now (a fraction of a millisecond; the children add one read each).
ResourceSample sampleResources(bool withChildren = true);

class ResourceSampler : public QObject {
    Q_OBJECT

public:
    static constexpr int kIntervalMs = 1000;
    static constexpr int kHistory = 300;  // 5 minutes

    struct Point {
        qint64 atMs = 0;           // since the sampler was made
        double cpu = 0;            // % of one core (two busy cores: 200)
        double childrenCpu = 0;    // the same, of its processes
        qint64 memory = 0;
        qint64 childrenMemory = 0;
        double readPerSecond = 0;  // bytes
        double writePerSecond = 0;
        int threads = 0;
        int children = 0;
        int openFiles = 0;
    };
    struct Child {
        qint64 pid = 0;
        QString name;
        double cpu = 0;  // %, over the last second
        qint64 memory = 0;
    };

    static ResourceSampler* instance();

    // Samples while at least one user holds it; the first one starts it at once.
    void acquire();
    void release();
    bool isRunning() const;

    const std::deque<Point>& history() const { return history_; }
    const std::vector<Child>& children() const { return children_; }
    const ResourceSample& last() const { return last_; }
    // CPU time of the processes started since the sampler first ran, ended ones included.
    qint64 childrenCpuNs() const { return childrenCpuNs_; }

    // Tests: one sample now, as the timer would take it.
    void sampleNow();

signals:
    void sampled();

private:
    explicit ResourceSampler(QObject* parent = nullptr);

    QTimer* timer_ = nullptr;
    int users_ = 0;
    QElapsedTimer clock_;
    qint64 lastAt_ = -1;
    ResourceSample last_;
    QHash<qint64, qint64> childCpu_;  // pid -> CPU ns at the last sample
    std::deque<Point> history_;
    std::vector<Child> children_;
    qint64 childrenCpuNs_ = 0;
};

}  // namespace plumacode

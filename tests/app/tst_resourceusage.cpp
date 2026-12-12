// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// RM-01..RM-04: PlumaCode's own CPU, memory, disk and open files, the processes it runs, the
// Resource Monitor window and the status bar's field.

#include <QElapsedTimer>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>
#include <QCheckBox>
#include <QTreeWidget>

#include <cstring>
#include <vector>

#if defined(Q_OS_UNIX)
#include <unistd.h>
#endif

#include "app/ResourceUsage.h"
#include "ui/ResourceMonitor.h"
#include "ui/StatusBar.h"

using plumacode::ResourceMonitor;
using plumacode::ResourceSample;
using plumacode::ResourceSampler;
using plumacode::sampleResources;

class TestResourceUsage : public QObject {
    Q_OBJECT

private slots:
    void sample() {
        const ResourceSample before = sampleResources();
        QVERIFY(before.cpuNs > 0);
        QVERIFY(before.memory > 1024 * 1024);
        QVERIFY(before.threads >= 1);
        QVERIFY(before.openFiles >= 3);  // stdin, stdout, stderr at least

        // Busy for 300 ms: as much CPU, give or take.
        QElapsedTimer t;
        t.start();
        volatile double x = 0;
        while (t.elapsed() < 300) x = x + 1.0;
        const ResourceSample busy = sampleResources();
        QVERIFY2(busy.cpuNs - before.cpuNs >= 200'000'000, qPrintable(QString::number(busy.cpuNs - before.cpuNs)));
        QVERIFY(busy.cpuNs - before.cpuNs < 5'000'000'000);

        // 64 MB written to: the memory grows by about as much.
        std::vector<char> block(64 * 1024 * 1024);
        std::memset(block.data(), 1, block.size());
        const ResourceSample bigger = sampleResources();
        QVERIFY2(bigger.memory - busy.memory > 40 * 1024 * 1024, qPrintable(QString::number(bigger.memory - busy.memory)));
        QCOMPARE(block[block.size() / 2], char(1));

        // A file of 16 MB written to the disk.
        QTemporaryDir dir;
        {
            QFile f(dir.filePath(QStringLiteral("out.bin")));
            QVERIFY(f.open(QIODevice::WriteOnly));
            for (int i = 0; i < 16; ++i) QCOMPARE(f.write(block.data(), 1024 * 1024), qint64(1024 * 1024));
            f.flush();
#if defined(Q_OS_UNIX)
            ::fsync(f.handle());
#endif
        }
        const ResourceSample written = sampleResources();
        QVERIFY(written.writeBytes >= 0);
        QVERIFY2(written.writeBytes - bigger.writeBytes >= 8 * 1024 * 1024,
                 qPrintable(QString::number(written.writeBytes - bigger.writeBytes)));
    }

    // The processes it started, while they run.
    void children() {
#if defined(Q_OS_WIN)
        QProcess child;
        child.start(QStringLiteral("ping"), {QStringLiteral("-n"), QStringLiteral("5"), QStringLiteral("127.0.0.1")});
        const QString name = QStringLiteral("PING.EXE");
#else
        QProcess child;
        child.start(QStringLiteral("sleep"), {QStringLiteral("5")});
        const QString name = QStringLiteral("sleep");
#endif
        QVERIFY(child.waitForStarted());
        bool found = false;
        for (int i = 0; i < 50 && !found; ++i) {
            for (const plumacode::ProcessUsage& c : sampleResources().children)
                if (c.pid == child.processId()) {
                    found = true;
                    QCOMPARE(c.name.toLower(), name.toLower());
                    QVERIFY(c.cpuNs >= 0);
                }
            if (!found) QTest::qWait(20);
        }
        QVERIFY(found);
        child.kill();
        child.waitForFinished();
        for (const plumacode::ProcessUsage& c : sampleResources().children) QVERIFY(c.pid != child.processId());
    }

    // RM-04: it samples only while someone looks.
    void sampler() {
        ResourceSampler* s = ResourceSampler::instance();
        QVERIFY(!s->isRunning());
        s->acquire();
        s->acquire();
        QVERIFY(s->isRunning());
        QTRY_VERIFY_WITH_TIMEOUT(s->history().size() >= 2, 5000);
        const ResourceSampler::Point p = s->history().back();
        QVERIFY(p.memory > 0);
        QVERIFY(p.cpu >= 0);
        QVERIFY(p.openFiles > 0);
        s->release();
        QVERIFY(s->isRunning());
        s->release();
        QVERIFY(!s->isRunning());
        s->release();  // one too many: nothing
        QVERIFY(!s->isRunning());
    }

    void window() {
        QProcess child;
#if defined(Q_OS_WIN)
        child.start(QStringLiteral("ping"), {QStringLiteral("-n"), QStringLiteral("5"), QStringLiteral("127.0.0.1")});
#else
        child.start(QStringLiteral("sleep"), {QStringLiteral("5")});
#endif
        QVERIFY(child.waitForStarted());
        ResourceMonitor* m = ResourceMonitor::instance();
        ResourceMonitor::showMonitor();
        QVERIFY(QTest::qWaitForWindowExposed(m));
        QVERIFY(ResourceSampler::instance()->isRunning());
        QTRY_VERIFY_WITH_TIMEOUT(m->summaryText().contains(QStringLiteral("files open")), 5000);
        QVERIFY(m->summaryText().contains(QStringLiteral("threads")));
        QTRY_VERIFY_WITH_TIMEOUT(m->processes()->topLevelItemCount() >= 1, 5000);
        QCOMPARE(m->processes()->topLevelItem(0)->text(1), QString::number(child.processId()));
        const QString dir = qEnvironmentVariable("PLUMACODE_SHOTS");
        if (!dir.isEmpty()) {
            QTest::qWait(3500);
            m->grab().save(dir + QStringLiteral("/resource-monitor.png"));
        }
        // The box asks for the setting to change.
        bool asked = false;
        m->setStatusBarToggler([&asked](bool on) { asked = on; });
        m->findChild<QCheckBox*>()->click();
        QVERIFY(asked);
        m->close();
        QVERIFY(!ResourceSampler::instance()->isRunning());
        child.kill();
        child.waitForFinished();
    }

    // RM-03.
    void statusBar() {
        auto* bar = new StatusBar;
        QVERIFY(bar->resourceUsageText().isEmpty());
        bar->setResourceUsageVisible(true);
        QVERIFY(ResourceSampler::instance()->isRunning());
        QVERIFY(bar->resourceUsageText().startsWith(QStringLiteral("CPU ")));
        QVERIFY(bar->resourceUsageText().endsWith(QStringLiteral(" MB")));
        delete bar;  // stops sampling
        QVERIFY(!ResourceSampler::instance()->isRunning());
    }

    void bytes() {
        QCOMPARE(ResourceMonitor::formatBytes(512), QStringLiteral("512 B"));
        QCOMPARE(ResourceMonitor::formatBytes(1536), QStringLiteral("1.5 KB"));
        QCOMPARE(ResourceMonitor::formatBytes(180.0 * 1024 * 1024), QStringLiteral("180 MB"));
        QCOMPARE(ResourceMonitor::formatBytes(2.5 * 1024 * 1024 * 1024), QStringLiteral("2.50 GB"));
    }
};

QTEST_MAIN(TestResourceUsage)
#include "tst_resourceusage.moc"

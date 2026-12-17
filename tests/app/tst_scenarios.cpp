// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// QA-03, QA-04: memory and CPU in real scenarios. A window doing nothing, a large repository
// open (its tree, git's marks, the file's blame), many tabs, a huge JSON, and tabs opened and
// closed again. Each prints what it measured; the checks only catch the gross cases (a timer
// that never stops, memory that does not come back).

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

#if defined(Q_OS_UNIX)
#include <sys/resource.h>
#endif

#include "BenchFactor.h"
#include "app/ResourceUsage.h"
#include "app/WindowManager.h"
#include "git/GitRepository.h"
#include "ui/DocumentTab.h"
#include "ui/MainWindow.h"

namespace {

double memoryMiB() {
    const qint64 m = plumacode::sampleResources(false).memory;
    return m > 0 ? double(m) / (1024 * 1024) : 0;
}

// CPU time of the process and of the children that finished, in ms (-1: not measured).
double cpuMs() {
#if defined(Q_OS_UNIX)
    auto ms = [](const timeval& t) { return double(t.tv_sec) * 1000 + double(t.tv_usec) / 1000; };
    rusage self{}, children{};
    getrusage(RUSAGE_SELF, &self);
    getrusage(RUSAGE_CHILDREN, &children);
    return ms(self.ru_utime) + ms(self.ru_stime) + ms(children.ru_utime) + ms(children.ru_stime);
#else
    const qint64 ns = plumacode::sampleResources(false).cpuNs;
    return ns >= 0 ? double(ns) / 1e6 : -1;
#endif
}

// The CPU spent while the event loop runs `ms` with nothing to do.
double idleCpu(int ms) {
    const double before = cpuMs();
    QTest::qWait(ms);
    return cpuMs() - before;
}

int idleMs() {
    const int ms = qEnvironmentVariableIntValue("PLUMACODE_IDLE_MS");
    return ms > 0 ? ms : 10000;
}

// AddressSanitizer keeps what is freed for a while and adds its own: memory says nothing then.
constexpr bool kSanitized =
#if defined(__SANITIZE_ADDRESS__)
    true;
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
    true;
#else
    false;
#endif
#else
    false;
#endif

bool git(const QStringList& args, const QString& dir) {
    QProcess p;
    p.setWorkingDirectory(dir);
    p.start(QStringLiteral("git"), args);
    return p.waitForFinished(120000) && p.exitCode() == 0;
}

}  // namespace

class TestScenarios : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(dir_.isValid());
        GitRepository::setTrashForTesting(false);
    }
    void cleanup() { GitRepository::forgetAllForTesting(); }

    // A window with nothing open, then with a file: what it costs to have it and to leave it.
    void idleWindow() {
        const double start = memoryMiB();
        WindowManager manager;
        MainWindow* w = manager.newWindow();
        w->resize(1200, 800);
        w->show();
        QVERIFY(QTest::qWaitForWindowExposed(w));
        QTest::qWait(1500);
        const double window = memoryMiB() - start;
        const double cpu = idleCpu(idleMs());
        qInfo("QA: an empty window: %.1f MiB; %.0f ms of CPU in %d s doing nothing", window, cpu, idleMs() / 1000);
        QVERIFY2(cpu < idleMs() * 0.01 * benchFactor(), qPrintable(QString::number(cpu)));
        w->setClosingForQuit();
    }

    // A large repository (this one, with its history) as the window's folder and one of its files
    // open, changed: the tree, git's status and marks, the line's blame, the branch.
    void idleRepository() {
        if (QStandardPaths::findExecutable(QStringLiteral("git")).isEmpty()) QSKIP("no git");
        const QString repo = dir_.filePath(QStringLiteral("repo"));
        if (!git({"clone", "-q", "--no-hardlinks", QStringLiteral(PLUMACODE_SOURCE_DIR), repo}, dir_.path()))
            QSKIP("the source is not a git repository");
        // macOS still tells about the clone's files for a moment: the window would read it again.
        QTest::qWait(3000);
        const QString file = repo + QStringLiteral("/src/ui/MainWindow.cpp");
        {
            QFile f(file);
            QVERIFY(f.open(QIODevice::Append));
            f.write("\n// changed\n");
        }
        const double start = memoryMiB();
        const double cpuStart = cpuMs();
        WindowManager manager;
        MainWindow* w = manager.newWindow();
        w->resize(1200, 800);
        QVERIFY(w->openFolder(repo));
        QVERIFY(w->openFile(file));
        w->show();
        QVERIFY(QTest::qWaitForWindowExposed(w));
        QTest::qWait(3000);
        const double opened = memoryMiB() - start;
        const double openCpu = cpuMs() - cpuStart;
        const double cpu = idleCpu(idleMs());
        qInfo("QA: a repository open (%.1f MiB, %.0f ms of CPU to open it); %.0f ms of CPU in %d s doing nothing",
              opened, openCpu, cpu, idleMs() / 1000);
        QVERIFY2(cpu < idleMs() * 0.01 * benchFactor(), qPrintable(QString::number(cpu)));
        w->setClosingForQuit();
    }

    // 100 tabs of a 3000-line source file.
    void manyTabs() {
        QByteArray text;
        for (int i = 0; i < 3000; ++i)
            text += "    if (value_" + QByteArray::number(i) + " > limit) { total += compute(" + QByteArray::number(i) + "); }\n";
        QStringList paths;
        for (int i = 0; i < 100; ++i) {
            const QString path = dir_.filePath(QStringLiteral("tab%1.cpp").arg(i));
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(text);
            paths << path;
        }
        WindowManager manager;
        MainWindow* w = manager.newWindow();
        w->resize(1200, 800);
        w->show();
        QVERIFY(QTest::qWaitForWindowExposed(w));
        QTest::qWait(500);
        const double before = memoryMiB();
        for (const QString& p : paths) QVERIFY(w->openFile(p));
        QVERIFY(QTest::qWaitFor([w] {
            for (DocumentTab* t : w->allTabs())
                if (t->isLoading()) return false;
            return true;
        }, 30000));
        QTest::qWait(1000);
        const double perTab = (memoryMiB() - before) / 100;
        const double cpu = idleCpu(idleMs());
        qInfo("QA: 100 tabs of %lld KiB: %.2f MiB per tab; %.0f ms of CPU in %d s doing nothing",
              qint64(text.size() / 1024), perTab, cpu, idleMs() / 1000);
        QVERIFY2(cpu < idleMs() * 0.01 * benchFactor(), qPrintable(QString::number(cpu)));
        w->setClosingForQuit();
    }

    // Tabs opened and closed again: the memory comes back (what is left after the first round,
    // caches and the allocator's, should not grow with each round).
    void tabsComeAndGo() {
        QByteArray text;
        for (int i = 0; i < 3000; ++i) text += "{\"key" + QByteArray::number(i) + "\": [1, 2, 3, \"text\"]},\n";
        QStringList paths;
        for (int i = 0; i < 30; ++i) {
            const QString path = dir_.filePath(QStringLiteral("round%1.json").arg(i));
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(text);
            paths << path;
        }
        WindowManager manager;
        MainWindow* w = manager.newWindow();
        w->resize(1200, 800);
        w->show();
        QVERIFY(QTest::qWaitForWindowExposed(w));
        auto round = [&] {
            for (const QString& p : paths) QVERIFY(w->openFile(p));
            QVERIFY(QTest::qWaitFor([w] {
                for (DocumentTab* t : w->allTabs())
                    if (t->isLoading()) return false;
                return true;
            }, 30000));
            QTest::qWait(300);
            for (DocumentTab* t : w->allTabs()) w->closeTab(t);
            QTest::qWait(300);
        };
        // The first rounds fill caches (fonts, styles, the allocator's own).
        for (int i = 0; i < 3; ++i) round();
        const double first = memoryMiB();
        const int rounds = 4;
        for (int i = 0; i < rounds; ++i) round();
        const double growth = (memoryMiB() - first) / rounds;
        qInfo("QA: 30 tabs opened and closed: %.2f MiB more each round after the third", growth);
        // It was 0.7 MiB a round, for ever: Qt read the environment for each git command
        // through Foundation, whose objects waited for an autorelease pool (macOS).
        if (first > 0 && !kSanitized) QVERIFY2(growth < 0.4, qPrintable(QString::number(growth)));
        w->setClosingForQuit();
    }

    // A huge JSON: what it costs beside its own size.
    void hugeJson() {
        const qint64 mb = qEnvironmentVariableIntValue("PLUMACODE_JSON_MB") > 0 ? qEnvironmentVariableIntValue("PLUMACODE_JSON_MB") : 50;
        const QString path = dir_.filePath(QStringLiteral("huge.json"));
        {
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("[\n");
            QByteArray row;
            for (qint64 i = 0; f.size() < mb * 1024 * 1024; ++i) {
                row = "  {\"id\": " + QByteArray::number(i) + ", \"name\": \"item " + QByteArray::number(i) +
                      "\", \"tags\": [\"a\", \"b\"], \"value\": " + QByteArray::number(i * 3.5) + "},\n";
                f.write(row);
            }
            f.write("  {}\n]\n");
        }
        WindowManager manager;
        MainWindow* w = manager.newWindow();
        w->resize(1200, 800);
        w->show();
        QVERIFY(QTest::qWaitForWindowExposed(w));
        QTest::qWait(500);
        const double before = memoryMiB();
        const double cpuBefore = cpuMs();
        QVERIFY(w->openFile(path));
        DocumentTab* tab = w->currentDocument();
        QVERIFY(QTest::qWaitFor([tab] { return !tab->isLoading(); }, 120000));
        // Then folded and coloured in the background: until half a second goes by without it.
        QElapsedTimer settling;
        settling.start();
        while (idleCpu(500) > 25 && settling.elapsed() < 60000) {
        }
        const double used = memoryMiB() - before;
        const double openCpu = cpuMs() - cpuBefore;
        const double cpu = idleCpu(idleMs());
        qInfo("QA: a JSON of %lld MiB: %.0f MiB (%.1f× its size), %.0f ms of CPU to open and fold; %.0f ms of CPU in %d s doing nothing",
              mb, used, used / double(mb), openCpu, cpu, idleMs() / 1000);
        QVERIFY2(cpu < idleMs() * 0.01 * benchFactor(), qPrintable(QString::number(cpu)));
        // The text and its styles (a byte each), the lines and their folds: 2.2 times. It was
        // 4.5: the change marks kept a copy of a text too large for them.
        if (before > 0 && !kSanitized) QVERIFY2(used < 3 * double(mb), qPrintable(QString::number(used)));
        w->setClosingForQuit();
    }

private:
    QTemporaryDir dir_;
};

QTEST_MAIN(TestScenarios)
#include "tst_scenarios.moc"

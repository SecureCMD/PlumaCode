// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// NF2-02 to NF2-05: the 2.0's measured targets. A new window with a folder of 10 000 files is
// painted in < 150 ms; each window more costs < 25 MB and each more view of a document < 2 MB;
// a change in the theme editor shows in < 100 ms with 4 windows of 8 groups; typing keeps the
// 16 ms of NF-03 with a large file shown in 4 groups. CI scales the times (BenchFactor.h).

#include <QAction>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#include <Scintilla.h>

#include <algorithm>
#include <vector>

#if defined(Q_OS_MACOS)
#include <mach/mach.h>
#elif defined(Q_OS_LINUX)
#include <unistd.h>
#endif

#include "BenchFactor.h"
#include "app/WindowManager.h"
#include "editor/EditorView.h"
#include "ui/DocumentTab.h"
#include "ui/MainWindow.h"

namespace {

// The process's memory now, in MiB (0 where it is not measured).
double memoryMiB() {
#if defined(Q_OS_MACOS)
    task_vm_info_data_t info;
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count) != KERN_SUCCESS) return 0;
    return double(info.phys_footprint) / (1024 * 1024);
#elif defined(Q_OS_LINUX)
    QFile statm(QStringLiteral("/proc/self/statm"));
    if (!statm.open(QIODevice::ReadOnly)) return 0;
    const QList<QByteArray> fields = statm.readAll().split(' ');
    return fields.size() > 1 ? double(fields[1].toLongLong()) * double(sysconf(_SC_PAGESIZE)) / (1024 * 1024) : 0;
#else
    return 0;
#endif
}

// Waits for the first paint of `widget`; returns false after `ms`.
bool waitForPaint(QWidget* widget, int ms) {
    struct Painted : QObject {
        bool painted = false;
        bool eventFilter(QObject*, QEvent* e) override {
            if (e->type() == QEvent::Paint) painted = true;
            return false;
        }
    } probe;
    widget->installEventFilter(&probe);
    const bool ok = QTest::qWaitFor([&] { return probe.painted; }, ms);
    widget->removeEventFilter(&probe);
    return ok;
}

void run(MainWindow* w, const char* command) {
    w->commands().action(QString::fromLatin1(command))->trigger();
}

}  // namespace

class TestBench2 : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QVERIFY(dir_.isValid()); }

    // NF2-02, NF2-03.
    void newWindowAndItsMemory() {
        const QString folder = dir_.filePath(QStringLiteral("big-folder"));
        for (int d = 0; d < 100; ++d) {
            QDir().mkpath(folder + QStringLiteral("/dir%1").arg(d));
            for (int f = 0; f < 100; ++f) {
                QFile file(folder + QStringLiteral("/dir%1/file%2.txt").arg(d).arg(f));
                QVERIFY(file.open(QIODevice::WriteOnly));
            }
        }
        WindowManager manager;
        MainWindow* first = manager.newWindow();
        first->show();
        QVERIFY(QTest::qWaitForWindowExposed(first));
        QTest::qWait(200);
        // A window more, with the folder, until its editor is painted.
        QElapsedTimer clock;
        clock.start();
        MainWindow* w = manager.newWindow();
        QVERIFY(w->openFolder(folder));
        w->show();
        QVERIFY(waitForPaint(w->editorViewport(), 5000));
        const qint64 ms = clock.elapsed();
        qInfo("NF2-02: a new window with a folder of 10 000 files painted in %lld ms", ms);
        QVERIFY2(ms < 150 * benchFactor(), qPrintable(QString::number(ms)));

        // Memory: three windows more, each with a small file.
        QFile small(dir_.filePath(QStringLiteral("small.txt")));
        QVERIFY(small.open(QIODevice::WriteOnly));
        small.write("int main() { return 0; }\n");
        small.close();
        QTest::qWait(300);
        const double before = memoryMiB();
        for (int i = 0; i < 3; ++i) {
            MainWindow* more = manager.newWindow();
            QVERIFY(more->openFile(small.fileName()));
            more->show();
            QVERIFY(QTest::qWaitForWindowExposed(more));
        }
        QTest::qWait(300);
        const double perWindow = (memoryMiB() - before) / 3;
        // Views: seven more of one document, in seven groups.
        MainWindow* last = manager.windows().last();
        const double beforeViews = memoryMiB();
        for (int i = 0; i < 7; ++i) run(last, "split_right");
        QTest::qWait(300);
        const double perView = (memoryMiB() - beforeViews) / 7;
        qInfo("NF2-03: %.1f MiB per window, %.2f MiB per view", perWindow, perView);
        if (before > 0) {
            QVERIFY2(perWindow < 25 * benchFactor(), qPrintable(QString::number(perWindow)));
            QVERIFY2(perView < 2 * benchFactor(), qPrintable(QString::number(perView)));
        }
        for (MainWindow* window : manager.windows()) window->setClosingForQuit();
    }

    // NF2-04: 4 windows of 8 groups.
    void themeChangeEverywhere() {
        WindowManager manager;
        QFile code(dir_.filePath(QStringLiteral("code.cpp")));
        QVERIFY(code.open(QIODevice::WriteOnly));
        for (int i = 0; i < 200; ++i) code.write("int value = 42; // a line of code\n");
        code.close();
        for (int i = 0; i < 4; ++i) {
            MainWindow* w = manager.newWindow();
            QVERIFY(w->openFile(code.fileName()));
            for (int g = 0; g < 7; ++g) run(w, "split_right");
            w->show();
            QVERIFY(QTest::qWaitForWindowExposed(w));
        }
        QTest::qWait(200);
        plumacode::Theme theme = manager.windows().first()->theme();
        std::vector<qint64> times;
        for (int i = 0; i < 6; ++i) {
            theme.editor.background ^= 0x010101;
            QElapsedTimer clock;
            clock.start();
            MainWindow::setThemePreview(theme);
            for (MainWindow* w : manager.windows()) w->repaint();
            times.push_back(clock.elapsed());
        }
        MainWindow::setThemePreview(std::nullopt);
        std::sort(times.begin(), times.end());
        const qint64 median = times[times.size() / 2];
        qInfo("NF2-04: a theme change in 4 windows of 8 groups: %lld ms (median)", median);
        QVERIFY2(median < 100 * benchFactor(), qPrintable(QString::number(median)));
        for (MainWindow* window : manager.windows()) window->setClosingForQuit();
    }

    // NF2-05: typing with a large file shown in 4 groups.
    void typingInFourViews() {
        const qint64 mb = qEnvironmentVariable("PLUMACODE_LARGE_MB").toLongLong() > 0
                              ? qEnvironmentVariable("PLUMACODE_LARGE_MB").toLongLong()
                              : 100;
        const QString path = dir_.filePath(QStringLiteral("large.cpp"));
        {
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            QByteArray block;
            for (int i = 0; block.size() < 4 * 1024 * 1024; ++i)
                block += "    if (value_" + QByteArray::number(i) + " > limit) { total += compute(" + QByteArray::number(i) + "); }\n";
            for (qint64 written = 0; written < mb * 1024 * 1024; written += block.size()) QVERIFY(f.write(block) == block.size());
        }
        MainWindow w;
        w.resize(1200, 800);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(w.openFile(path));
        DocumentTab* doc = w.currentDocument();
        QVERIFY(QTest::qWaitFor([doc] { return !doc->isLoading(); }, 60000));
        for (int i = 0; i < 3; ++i) run(&w, "split_right");
        QCOMPARE(w.groupCount(), 4);
        DocumentTab* tab = w.currentDocument();
        const sptr_t middle = tab->editor()->send(SCI_GETLENGTH) / 2;
        tab->editor()->send(SCI_GOTOPOS, middle);
        tab->editor()->send(SCI_SCROLLCARET);
        for (DocumentTab* other : w.allTabs()) other->editor()->send(SCI_SETFIRSTVISIBLELINE, tab->editor()->send(SCI_GETFIRSTVISIBLELINE));
        QTest::qWait(100);
        std::vector<qint64> keys;
        for (int i = 0; i < 100; ++i) {
            QElapsedTimer k;
            k.start();
            QTest::keyClick(tab->editor(), Qt::Key_A);
            for (DocumentTab* other : w.allTabs()) other->viewport()->repaint();  // every view shows it
            keys.push_back(k.nsecsElapsed() / 1000);
        }
        std::sort(keys.begin(), keys.end());
        const double p95 = keys[keys.size() * 95 / 100] / 1000.0;
        qInfo("NF2-05: %lld MB in 4 groups, keystroke p95 %.2f ms", mb, p95);
        QVERIFY2(p95 < 16 * benchFactor(), qPrintable(QString::number(p95)));
        tab->editor()->send(SCI_SETSAVEPOINT);
    }

private:
    QTemporaryDir dir_;
};

QTEST_MAIN(TestBench2)
#include "tst_bench2.moc"

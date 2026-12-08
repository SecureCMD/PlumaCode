// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// F-04 / roadmap phase 2: a 100 MB file opens without blocking the interface, and typing in
// it stays fast (NF-03). The interface is "blocked" when the event loop does not run: a 2 ms
// timer measures the longest gap between its ticks while the file opens.
//
// PLUMACODE_LARGE_MB changes the size (default 100); PLUMAMD_BENCH_FACTOR scales the limits
// on slow CI machines, as for the other benchmarks.

#include <QApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#include <Scintilla.h>

#include <algorithm>
#include <vector>

#include "BenchFactor.h"
#include "editor/EditorView.h"
#include "editor/LargeTextView.h"
#include "ui/DocumentTab.h"
#include "ui/MainWindow.h"

namespace {

qint64 sizeMb() {
    const qint64 mb = qEnvironmentVariable("PLUMACODE_LARGE_MB").toLongLong();
    return mb > 0 ? mb : 100;
}

// Longest gap between ticks of a fast timer while it runs.
class StallProbe {
public:
    StallProbe() {
        timer_.setInterval(2);
        QObject::connect(&timer_, &QTimer::timeout, [this] { worst_ = std::max(worst_, clock_.restart()); });
        clock_.start();
        timer_.start();
    }
    qint64 worst() const { return std::max(worst_, clock_.elapsed()); }

private:
    QTimer timer_;
    QElapsedTimer clock_;
    qint64 worst_ = 0;
};

struct OpenResult {
    qint64 openCallMs = 0;
    qint64 totalMs = 0;
    qint64 worstStallMs = 0;
};

OpenResult openAndWait(MainWindow& window, const QString& path) {
    OpenResult r;
    QElapsedTimer clock;
    StallProbe probe;
    clock.start();
    window.openFile(path);
    r.openCallMs = clock.elapsed();
    DocumentTab* tab = window.currentDocument();
    while (tab->isLoading()) QTest::qWait(5);
    QTest::qWait(50);  // first paint of the loaded document
    r.totalMs = clock.elapsed();
    r.worstStallMs = probe.worst();
    return r;
}

class Window : public MainWindow {
protected:
    Answer askToSave(DocumentTab*) override { return Answer::Discard; }
};

}  // namespace

class TestLargeFile : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void opensWithoutBlocking_data();
    void opensWithoutBlocking();

private:
    QTemporaryDir dir_;
};

void TestLargeFile::initTestCase() {
    QVERIFY(dir_.isValid());
}

void TestLargeFile::opensWithoutBlocking_data() {
    QTest::addColumn<QString>("kind");
    QTest::addColumn<bool>("wrap");
    QTest::newRow("C++, UTF-8, LF") << QStringLiteral("code.cpp") << false;
    QTest::newRow("log, CRLF (converted)") << QStringLiteral("crlf.log") << false;
    // E-08: Scintilla wraps the lines on screen first and the rest while idle.
    QTest::newRow("C++, word wrap") << QStringLiteral("wrapped.cpp") << true;
    // JS-06: Scintilla lays out a whole line on every edit (~0.45 s per MB per keystroke with
    // non-ASCII text), so a line this long opens in the large file view, which lays out only
    // what is on screen.
    QTest::newRow("minified JSON, one line (1 MB, large file view)") << QStringLiteral("minified.json") << false;
    QTest::newRow("minified JSON, word wrap (1 MB, large file view)") << QStringLiteral("wrapped.json") << true;
}

void TestLargeFile::opensWithoutBlocking() {
    QFETCH(QString, kind);
    QFETCH(bool, wrap);
    const bool oneLine = kind.endsWith(u".json");
    const qint64 bytes = oneLine ? 1024 * 1024 : sizeMb() * 1024 * 1024;
    const QString path = dir_.filePath(kind);
    {
        // Source-like lines of varying length, written in pieces.
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        const QByteArray ending = kind.startsWith(u"crlf") ? "\r\n" : "\n";
        const bool json = oneLine;
        QByteArray block;
        for (int i = 0; block.size() < 4 * 1024 * 1024; ++i) {
            if (json)
                block += "{\"id\":" + QByteArray::number(i) + ",\"name\":\"ñandú\",\"tags\":[1,2,3]},";
            else
                block += QByteArray("    if (value_") + QByteArray::number(i) + " > limit) { total += compute(" +
                         QByteArray::number(i * 7) + ", \"ñandú\"); }" + QByteArray(i % 40, ' ') + "// note" + ending;
        }
        if (json) f.write("[");
        for (qint64 written = 0; written < bytes; written += block.size()) QVERIFY(f.write(block) == block.size());
        if (json) f.write("{}]");
    }

    Window window;
    window.setWordWrap(wrap);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    const OpenResult r = openAndWait(window, path);
    DocumentTab* tab = window.currentDocument();
    QVERIFY(!tab->isLoading());
    QCOMPARE(tab->wordWrap(), wrap);
    QCOMPARE(tab->path(), QFileInfo(path).absoluteFilePath());
    QCOMPARE(tab->isLargeView(), oneLine);
    LargeTextView* large = tab->largeView();
    const qint64 length = large ? large->buffer().size() : tab->editor()->send(SCI_GETLENGTH);
    QVERIFY(length > bytes * 9 / 10);

    qInfo("%lld MB %s: open() call %lld ms, loaded and painted %lld ms, longest stall %lld ms", bytes >> 20,
          qPrintable(kind), r.openCallMs, r.totalMs, r.worstStallMs);

    // Typing in the middle of the file (NF-03): each keystroke including its repaint.
    if (large) {
        large->setSelection(length / 2, length / 2);
    } else {
        tab->editor()->send(SCI_GOTOPOS, length / 2);
        tab->editor()->send(SCI_SCROLLCARET);
    }
    QTest::qWait(50);
    std::vector<qint64> keys;
    for (int i = 0; i < 200; ++i) {
        QElapsedTimer k;
        k.start();
        QTest::keyClick(large ? static_cast<QWidget*>(large) : tab->editor(), Qt::Key_A);
        tab->viewport()->repaint();
        keys.push_back(k.nsecsElapsed() / 1000);
    }
    std::sort(keys.begin(), keys.end());
    const double p95 = keys[keys.size() * 95 / 100] / 1000.0;

    qInfo("keystroke p95 %.2f ms", p95);
    const double factor = benchFactor();
    QVERIFY2(r.worstStallMs < 100 * factor, "the interface was blocked while the file opened");
    QVERIFY2(p95 < 16 * factor, "typing is too slow (NF-03)");
}

QTEST_MAIN(TestLargeFile)
#include "tst_largefile.moc"

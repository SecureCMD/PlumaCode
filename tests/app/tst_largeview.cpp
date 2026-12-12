// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// JS-05: the view for files too large for the code editor. Rows are the same wherever their
// layout starts (inside a line of hundreds of KB too); typing, deleting, undo, the keys, find,
// go to line and saving; a file of hundreds of MB opens at once, and typing in a minified line
// of tens of MB takes the same time as anywhere.
//
// PLUMACODE_LARGE_MB changes the size of the large file (default 200).

#include <QApplication>
#include <QClipboard>
#include <QElapsedTimer>
#include <QFile>
#include <QRandomGenerator>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QWheelEvent>

#include <algorithm>
#include <vector>

#include "BenchFactor.h"
#include "core/LanguageRegistry.h"
#include "core/Theme.h"
#include "editor/LargeTextView.h"

namespace {

using Row = LargeTextView::Row;

bool sameRow(const Row& a, const Row& b) {
    return a.start == b.start && a.end == b.end && a.next == b.next;
}

void write(const QString& path, const QByteArray& bytes) {
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(bytes);
}

QByteArray onDisk(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

bool waitForLines(LargeTextView& view) {
    QElapsedTimer clock;
    clock.start();
    while (!view.lineCount() && clock.elapsed() < 300000) QTest::qWait(10);
    return view.lineCount().has_value();
}

qint64 sizeMb() {
    const qint64 mb = qEnvironmentVariable("PLUMACODE_LARGE_MB").toLongLong();
    return mb > 0 ? mb : 200;
}

}  // namespace

class TestLargeView : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void rowsAreTheSameFromAnywhere();
    void editing();
    void keys();
    void smoothScroll();
    void findAndGoToLine();
    void saving();
    void large();
    void longLine();

private:
    QTemporaryDir dir_;
};

void TestLargeView::initTestCase() {
    QVERIFY(dir_.isValid());
}

// Every row met walking down from the start is the row found for any position in it, laid out
// from wherever that position's layout starts.
void TestLargeView::rowsAreTheSameFromAnywhere() {
    QByteArray text;
    QRandomGenerator random(3);
    for (int i = 0; i < 400; ++i) {
        if (i == 150) {
            // A line of 300 KB: words, commas, tabs, two-byte and wide characters, a bad byte.
            QByteArray longLine;
            while (longLine.size() < 300 * 1024)
                longLine += "{\"k\": \"valor ñ 漢字\", \"n\": [1, 2,\t3]}," + QByteArray(random.bounded(5), 'x') + (random.bounded(50) ? "" : "\xff");
            text += longLine + '\n';
        } else {
            text += QByteArray(random.bounded(200), 'a' + char(i % 26)) + (i % 7 ? " word" : "\t") + "\n";
        }
    }
    const QString path = dir_.filePath(QStringLiteral("rows.txt"));
    write(path, text);
    LargeTextView view;
    view.resize(700, 400);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    QVERIFY(view.open(path));

    // Walking down.
    std::vector<Row> rows;
    view.scrollTo(0);
    for (;;) {
        const std::vector<Row> shown = view.rowsShown();
        QVERIFY(!shown.empty());
        for (const Row& r : shown) {
            if (!rows.empty()) QCOMPARE(r.start, rows.back().next);
            rows.push_back(r);
        }
        if (rows.back().next >= text.size() && rows.back().next == rows.back().end) break;
        if (rows.back().start >= text.size()) break;
        view.scrollTo(rows.back().next);
    }
    QVERIFY(rows.size() > 400);
    for (const Row& r : rows) QVERIFY(r.end - r.start <= qint64(view.columns()) * 4 + 4);

    // From anywhere.
    for (int i = 0; i < 300; ++i) {
        const qint64 at = random.bounded(text.size());
        view.scrollTo(at);
        const Row top = view.rowsShown().front();
        const auto it = std::find_if(rows.begin(), rows.end(), [at](const Row& r) { return r.start <= at && at < r.next; });
        QVERIFY(it != rows.end());
        QVERIFY2(sameRow(top, *it), qPrintable(QStringLiteral("at %1: %2-%3 instead of %4-%5").arg(at).arg(top.start).arg(top.next).arg(it->start).arg(it->next)));
    }
}

void TestLargeView::editing() {
    const QString path = dir_.filePath(QStringLiteral("edit.txt"));
    write(path, "first line\nsecond line\n");
    LargeTextView view;
    view.resize(600, 300);
    view.show();
    QVERIFY(view.open(path));
    QSignalSpy modified(&view, &LargeTextView::modificationChanged);
    view.setSelection(6, 6);
    QTest::keyClicks(&view, "one ");
    QCOMPARE(view.buffer().bytes(), QByteArray("first one line\nsecond line\n"));
    QVERIFY(view.isModified());
    QCOMPARE(modified.count(), 1);
    QTest::keyClick(&view, Qt::Key_Backspace);
    QTest::keyClick(&view, Qt::Key_Return);
    QCOMPARE(view.buffer().bytes(), QByteArray("first one\nline\nsecond line\n"));
    view.undo();  // the line end
    QCOMPARE(view.buffer().bytes(), QByteArray("first oneline\nsecond line\n"));
    view.undo();  // the backspace
    QCOMPARE(view.buffer().bytes(), QByteArray("first one line\nsecond line\n"));
    view.undo();  // the typing, as one step
    QCOMPARE(view.buffer().bytes(), QByteArray("first line\nsecond line\n"));
    QVERIFY(!view.isModified());
    view.redo();
    QVERIFY(view.isModified());
    // A selection replaced; cut and paste.
    view.setSelection(0, 5);
    QTest::sendKeyEvent(QTest::Click, &view, Qt::Key_unknown, QStringLiteral("ñ"), Qt::NoModifier);
    QVERIFY(view.buffer().bytes().startsWith("ñ "));
    view.setSelection(0, 2);
    view.cut();
    QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("ñ"));
    view.setSelection(view.buffer().size(), view.buffer().size());
    view.paste();
    QVERIFY(view.buffer().bytes().endsWith("\nñ"));
    // Backspace takes a whole character.
    QTest::keyClick(&view, Qt::Key_Backspace);
    QVERIFY(view.buffer().bytes().endsWith("line\n"));
    view.setReadOnly(true);
    QTest::keyClicks(&view, "x");
    QVERIFY(view.buffer().bytes().endsWith("line\n"));
}

// SS-03: a trackpad's pixels, as in the editor.
void TestLargeView::smoothScroll() {
    const QString path = dir_.filePath(QStringLiteral("smooth.txt"));
    QByteArray text;
    for (int i = 0; i < 300; ++i) text += "row " + QByteArray::number(i) + '\n';
    write(path, text);
    LargeTextView view;
    view.resize(600, 300);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    QVERIFY(view.open(path));
    const int viewportTop = view.viewport()->y();
    auto trackpad = [&view](int dy) {
        const QPointF at(100, 20);
        QWheelEvent event(at, view.mapToGlobal(at.toPoint()), QPoint(0, dy), QPoint(0, dy * 3), Qt::NoButton, Qt::NoModifier,
                          Qt::ScrollUpdate, false);
        QApplication::sendEvent(view.viewport(), &event);
    };
    trackpad(-4);
    QCOMPARE(view.top(), qint64(0));
    QCOMPARE(view.scrollOffset(), 4.0);
    QCOMPARE(view.viewport()->y(), viewportTop - 4);
    // Past a row: the top row moves.
    trackpad(-100);
    QVERIFY(view.top() > 0);
    QVERIFY(view.scrollOffset() >= 0);
    // Up past the top: the top.
    trackpad(10000);
    QCOMPARE(view.top(), qint64(0));
    QCOMPARE(view.scrollOffset(), 0.0);
    QCOMPARE(view.viewport()->y(), viewportTop);
    // A key: whole rows again.
    trackpad(-7);
    QVERIFY(view.scrollOffset() > 0);
    QTest::keyClick(&view, Qt::Key_Down);
    QCOMPARE(view.scrollOffset(), 0.0);
    QCOMPARE(view.viewport()->y(), viewportTop);
}

void TestLargeView::keys() {
    const QString path = dir_.filePath(QStringLiteral("keys.txt"));
    write(path, "abcdef\nab\nabcdefgh\r\nlast");
    LargeTextView view;
    view.resize(600, 300);
    view.show();
    QVERIFY(view.open(path));
    QCOMPARE(view.lineEnding(), QByteArray("\n"));
    view.setSelection(4, 4);
    QTest::keyClick(&view, Qt::Key_Down);
    QCOMPARE(view.caret(), qint64(9));  // the end of "ab"
    QTest::keyClick(&view, Qt::Key_Down);
    QCOMPARE(view.caret(), qint64(14));  // column 4 again
    QTest::keyClick(&view, Qt::Key_End);
    QCOMPARE(view.caret(), qint64(18));  // before CRLF
    QTest::keyClick(&view, Qt::Key_Right);
    QCOMPARE(view.caret(), qint64(20));  // over CRLF at once
    QTest::keyClick(&view, Qt::Key_Left);
    QCOMPARE(view.caret(), qint64(18));
    QTest::keyClick(&view, Qt::Key_Left, Qt::ShiftModifier);
    QCOMPARE(view.anchor(), qint64(18));
    QCOMPARE(view.caret(), qint64(17));
    QTest::keyClick(&view, Qt::Key_Home);
    QCOMPARE(view.caret(), qint64(10));
    QTest::keyClick(&view, Qt::Key_Up);
    QCOMPARE(view.caret(), qint64(7));
    view.selectAll();
    QCOMPARE(view.selectedText().size(), qint64(24));
}

void TestLargeView::findAndGoToLine() {
    QByteArray text;
    for (int i = 0; i < 100000; ++i) text += "line " + QByteArray::number(i) + (i == 77777 ? " Needle" : "") + '\n';
    const QString path = dir_.filePath(QStringLiteral("find.txt"));
    write(path, text);
    LargeTextView view;
    view.resize(600, 300);
    view.show();
    QVERIFY(view.open(path));
    QVERIFY(view.find("needle"));
    QCOMPARE(view.selectedText(), QByteArray("Needle"));
    QVERIFY(view.find("needle"));  // round the end: the same one
    QCOMPARE(view.anchor(), qint64(text.indexOf("Needle")));
    QVERIFY(!view.find("needle", true, false));
    QVERIFY(!view.find("nowhere"));
    QVERIFY(waitForLines(view));
    QCOMPARE(*view.lineCount(), qint64(100001));
    QVERIFY(view.goToLine(77778));
    QCOMPARE(view.caret(), qint64(text.indexOf("line 77777")));
    QCOMPARE(view.caretLine(), std::optional<qint64>(77778));
    QCOMPARE(view.caretColumn(), std::optional<qint64>(1));
    QVERIFY(!view.goToLine(100002));
}

void TestLargeView::saving() {
    QByteArray text;
    for (int i = 0; text.size() < 3 * 1024 * 1024; ++i) text += "row " + QByteArray::number(i) + '\n';
    const QString path = dir_.filePath(QStringLiteral("save.txt"));
    write(path, text);
    LargeTextView view;
    view.resize(600, 300);
    view.show();
    QVERIFY(view.open(path));
    view.setSelection(4, 4);
    QTest::keyClicks(&view, "first ");
    view.setSelection(view.buffer().size(), view.buffer().size());
    QTest::keyClicks(&view, "end");
    text.insert(4, "first ");
    text += "end";
    QString error;
    QVERIFY2(view.save(path, &error), qPrintable(error));
    QCOMPARE(onDisk(path), text);
    QVERIFY(!view.isModified());
    QVERIFY(view.buffer().isFileBacked());
    QTest::keyClicks(&view, "!");
    QVERIFY(view.buffer().bytes().endsWith("end!"));
    QVERIFY(waitForLines(view));

    // QA-02: saved elsewhere (Save As), shorter: the lines are still counted from the file the
    // original is read from (the new file's bytes do not match the original's spans: the count
    // read past its end and never finished).
    view.setSelection(0, view.buffer().size() / 2);
    QTest::keyClick(&view, Qt::Key_Delete);
    const QString other = dir_.filePath(QStringLiteral("save-as.txt"));
    QVERIFY2(view.save(other, &error), qPrintable(error));
    QCOMPARE(onDisk(other), view.buffer().bytes());
    view.setLanguage(LanguageRegistry::forPath(QStringLiteral("x.json")));  // counts again
    QTRY_VERIFY_WITH_TIMEOUT(view.lineCount().has_value(), 20000);
    QCOMPARE(*view.lineCount(), qint64(view.buffer().bytes().count('\n') + 1));
}

// A file of hundreds of MB: open, jump and type at once.
void TestLargeView::large() {
    const QString path = dir_.filePath(QStringLiteral("large.json"));
    {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        QByteArray block;
        for (qint64 i = 0; block.size() < (1 << 20); ++i)
            block += "  {\"id\": " + QByteArray::number(i) + ", \"name\": \"\\u00f1and\\u00fa\", \"ok\": true},\n";
        for (qint64 written = 0; written < (sizeMb() << 20); written += block.size()) f.write(block);
    }
    const double factor = benchFactor();
    LargeTextView view;
    view.setLanguage(LanguageRegistry::forPath(path));
    view.resize(1000, 700);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    QElapsedTimer clock;
    clock.start();
    QVERIFY(view.open(path));
    view.viewport()->repaint();
    const qint64 opened = clock.restart();
    view.setSelection(view.buffer().size(), view.buffer().size());
    view.viewport()->repaint();
    const qint64 toEnd = clock.restart();
    view.scrollTo(view.buffer().size() / 2);
    view.viewport()->repaint();
    const qint64 toMiddle = clock.restart();
    std::vector<qint64> keys;
    for (int i = 0; i < 50; ++i) {
        QElapsedTimer k;
        k.start();
        QTest::keyClick(&view, Qt::Key_A);
        view.viewport()->repaint();
        keys.push_back(k.nsecsElapsed() / 1000);
    }
    std::sort(keys.begin(), keys.end());
    const double p95 = keys[keys.size() * 95 / 100] / 1000.0;
    clock.restart();
    QVERIFY(waitForLines(view));
    qInfo("%lld MB: opened and painted in %lld ms, to the end %lld ms, to the middle %lld ms, keystroke p95 %.2f ms, lines counted in %lld ms",
          sizeMb(), opened, toEnd, toMiddle, p95, clock.elapsed());
    QVERIFY2(opened < 200 * factor, "opening read the file");
    QVERIFY2(toEnd < 50 * factor && toMiddle < 50 * factor, "jumping waited");
    QVERIFY2(p95 < 16 * factor, "typing is too slow (NF-03)");
}

// JS-02 here: a minified file, one line of tens of MB: typing anywhere takes what it takes in a
// short line, and the colours are those of the JSON around it.
void TestLargeView::longLine() {
    const QString path = dir_.filePath(QStringLiteral("minified.json"));
    {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("[");
        QByteArray block;
        for (qint64 i = 0; block.size() < (1 << 20); ++i)
            block += "{\"id\":" + QByteArray::number(i) + ",\"name\":\"a \\\"quoted\\\" " + QByteArray(i % 300, 'z') + "\",\"ok\":true},";
        for (int i = 0; i < 50; ++i) f.write(block);
        f.write("{}]");
    }
    LargeTextView view;
    view.setLanguage(LanguageRegistry::forPath(path));
    view.setAppearance(plumacode::Theme::builtin(false), {}, 13, 0);
    view.resize(1000, 700);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    QVERIFY(view.open(path));
    QVERIFY(waitForLines(view));  // in a string or not at each anchor
    const double factor = benchFactor();
    for (const qint64 at : {qint64(1), view.buffer().size() / 2, view.buffer().size() - 3}) {
        view.setSelection(at, at);
        std::vector<qint64> keys;
        for (int i = 0; i < 30; ++i) {
            QElapsedTimer k;
            k.start();
            QTest::keyClick(&view, Qt::Key_Space);
            view.viewport()->repaint();
            keys.push_back(k.nsecsElapsed() / 1000);
        }
        std::sort(keys.begin(), keys.end());
        const double p95 = keys[keys.size() * 95 / 100] / 1000.0;
        qInfo("50 MB on one line, at %lld: keystroke p95 %.2f ms", at, p95);
        QVERIFY2(p95 < 16 * factor, "typing in a long line is too slow");
    }
    if (const QString shots = qEnvironmentVariable("PLUMACODE_SHOTS"); !shots.isEmpty())
        view.grab().save(shots + QStringLiteral("/largeview-minified.png"));
}

QTEST_MAIN(TestLargeView)
#include "tst_largeview.moc"

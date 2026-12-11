// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// JS-05: the lines of a buffer too large to read whole, counted on another thread: the line of
// a position and the start of a line, as the plain text says, before and after edits; for JSON,
// whether each anchor is in a string.

#include <QElapsedTimer>
#include <QFile>
#include <QRandomGenerator>
#include <QTemporaryDir>
#include <QTest>

#include "core/ByteBuffer.h"
#include "core/LineIndex.h"

using plumacode::ByteBuffer;
using plumacode::LineIndex;

namespace {

qint64 naiveLineOf(const QByteArray& text, qint64 position) {
    return std::count(text.begin(), text.begin() + position, '\n');
}

qint64 naiveStartOf(const QByteArray& text, qint64 line) {
    if (line == 0) return 0;
    for (qint64 i = 0; i < text.size(); ++i)
        if (text[i] == '\n' && --line == 0) return i + 1;
    return -1;
}

bool waitFor(const LineIndex& index) {
    QElapsedTimer clock;
    clock.start();
    while (!index.isComplete() && clock.elapsed() < 20000) QTest::qWait(5);
    return index.isComplete();
}

}  // namespace

class TestLineIndex : public QObject {
    Q_OBJECT

private slots:
    void linesAndStarts();
    void afterEdits();
    void jsonStrings();
    void fromMemory();
};

void TestLineIndex::linesAndStarts() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("lines.txt"));
    QByteArray text;
    QRandomGenerator random(7);
    while (text.size() < 5 * 1024 * 1024) {
        const int length = random.bounded(300) == 0 ? 3 * 1024 * 1024 / 2 : random.bounded(120);  // a few long lines
        text += QByteArray(length, 'a' + char(random.bounded(26))) + '\n';
    }
    text += "last";
    {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(text);
    }
    std::optional<ByteBuffer> buffer = ByteBuffer::fromFile(path, nullptr, 1024);
    QVERIFY(buffer && buffer->isFileBacked());
    LineIndex index(*buffer);
    index.count(path, buffer->size(), false);
    QVERIFY(waitFor(index));
    QCOMPARE(index.progress(), 1.0);
    for (int i = 0; i < 300; ++i) {
        const qint64 position = random.bounded(text.size() + 1);
        QCOMPARE(index.lineOf(position), naiveLineOf(text, position));
    }
    const qint64 lines = naiveLineOf(text, text.size());
    for (qint64 line : {qint64(0), qint64(1), lines / 3, lines / 2, lines - 1, lines}) QCOMPARE(index.startOf(line), naiveStartOf(text, line));
    QCOMPARE(index.startOf(lines + 1), std::nullopt);
}

void TestLineIndex::afterEdits() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("edits.txt"));
    QByteArray text;
    for (int i = 0; text.size() < 4 * 1024 * 1024; ++i) text += "line " + QByteArray::number(i) + '\n';
    {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(text);
    }
    std::optional<ByteBuffer> buffer = ByteBuffer::fromFile(path, nullptr, 1024);
    LineIndex index(*buffer);
    index.count(path, buffer->size(), false);
    QVERIFY(waitFor(index));
    QRandomGenerator random(11);
    for (int edit = 0; edit < 40; ++edit) {
        const qint64 at = random.bounded(text.size());
        if (edit % 3 == 0) {
            const qint64 n = std::min<qint64>(random.bounded(5000), text.size() - at);
            buffer->remove(at, n);
            text.remove(at, n);
        } else {
            const QByteArray inserted = edit % 2 ? QByteArray("one\ntwo\n\nthree") : QByteArray("x");
            buffer->insert(at, inserted);
            text.insert(at, inserted);
        }
        for (int i = 0; i < 10; ++i) {
            const qint64 position = random.bounded(text.size() + 1);
            QCOMPARE(index.lineOf(position), naiveLineOf(text, position));
            const qint64 line = naiveLineOf(text, position);
            QCOMPARE(index.startOf(line), naiveStartOf(text, line));
        }
    }
    // QA-04: the line ends kept per run follow undo and redo too.
    const QByteArray edited = text;
    while (buffer->canUndo()) buffer->undo();
    QVERIFY(!buffer->isModified());
    text = buffer->bytes();
    for (int i = 0; i < 20; ++i) {
        const qint64 position = random.bounded(text.size() + 1);
        QCOMPARE(index.lineOf(position), naiveLineOf(text, position));
        QCOMPARE(index.startOf(naiveLineOf(text, position)), naiveStartOf(text, naiveLineOf(text, position)));
    }
    while (buffer->canRedo()) buffer->redo();
    QCOMPARE(buffer->bytes(), edited);
    for (int i = 0; i < 20; ++i) {
        const qint64 position = random.bounded(edited.size() + 1);
        QCOMPARE(index.lineOf(position), naiveLineOf(edited, position));
    }
}

// Each anchor, as a reading from the start sees it: in a string or not (an escaped quote does
// not end one; a line end does).
void TestLineIndex::jsonStrings() {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("strings.json"));
    QByteArray text = "[";
    while (text.size() < 3 * 1024 * 1024)
        text += "{\"a\":\"" + QByteArray(1000, 'x') + "\\\"" + QByteArray(30000, 'y') + "\",\"b\":[1,2]},";
    text += "{}]";
    {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(text);
    }
    std::optional<ByteBuffer> buffer = ByteBuffer::fromFile(path, nullptr, 1024);
    LineIndex index(*buffer);
    index.count(path, buffer->size(), true);
    QVERIFY(waitFor(index));
    bool string = false, escaped = false;
    int inStrings = 0;
    for (qint64 i = 0; i < text.size(); ++i) {
        if (i % LineIndex::kAnchor == 0) {
            QCOMPARE(index.inString(i), std::optional<bool>(string));
            inStrings += string;
        }
        const char c = text[i];
        if (string) {
            if (escaped) escaped = false;
            else if (c == '\\') escaped = true;
            else if (c == '"') string = false;
        } else if (c == '"') {
            string = true;
        }
    }
    QVERIFY(inStrings > 10);
    QCOMPARE(index.inString(5), std::nullopt);
}

// JS-06: a text held in memory (minified, not saved), counted the same.
void TestLineIndex::fromMemory() {
    QByteArray text = "[";
    while (text.size() < 3 * 1024 * 1024) text += "{\"a\":\"x\\\"y\\n\",\"b\":[1,2]},\n";
    text += "{}]";
    ByteBuffer buffer(text);
    LineIndex index(buffer);
    index.count(text, true);
    QVERIFY(waitFor(index));
    QRandomGenerator random(3);
    for (int i = 0; i < 200; ++i) {
        const qint64 position = random.bounded(text.size() + 1);
        QCOMPARE(index.lineOf(position), naiveLineOf(text, position));
    }
    const qint64 lines = naiveLineOf(text, text.size());
    QCOMPARE(index.startOf(lines / 2), naiveStartOf(text, lines / 2));
    for (qint64 anchor : {LineIndex::kAnchor, 7 * LineIndex::kAnchor, 40 * LineIndex::kAnchor}) {
        bool string = false, escaped = false;
        for (qint64 i = 0; i < anchor; ++i) {
            const char c = text[i];
            if (c == '\n') string = escaped = false;
            else if (string && escaped) escaped = false;
            else if (string && c == '\\') escaped = true;
            else if (c == '"') string = !string;
        }
        QCOMPARE(index.inString(anchor), std::optional<bool>(string));
    }
    buffer.insert(0, "\n\n");  // and the edits on top
    QCOMPARE(index.lineOf(buffer.size()), lines + 2);
}

QTEST_MAIN(TestLineIndex)
#include "tst_lineindex.moc"

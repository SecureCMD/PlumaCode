// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD
//
// HX-03, HX-07: the hex editor's bytes: edits anywhere, undo and redo, the saved state, large
// files read as shown, and search.

#include <QElapsedTimer>
#include <QFile>
#include <QRandomGenerator>
#include <QTemporaryDir>
#include <QTest>

#include "core/ByteBuffer.h"

using plumacode::ByteBuffer;

class TestByteBuffer : public QObject {
    Q_OBJECT

private slots:
    void editsAndUndo() {
        ByteBuffer b(QByteArray("0123456789"));
        QCOMPARE(b.size(), 10);
        QVERIFY(!b.isModified());
        b.overwrite(2, "AB");
        QCOMPARE(b.bytes(), QByteArray("01AB456789"));
        QVERIFY(b.isEdited(2) && b.isEdited(3) && !b.isEdited(4));
        b.insert(0, "xx");
        QCOMPARE(b.bytes(), QByteArray("xx01AB456789"));
        b.remove(5, 3);  // "B45"
        QCOMPARE(b.bytes(), QByteArray("xx01A6789"));
        b.overwrite(8, "ZZZ");  // past the end: grows
        QCOMPARE(b.bytes(), QByteArray("xx01A678ZZZ"));
        QVERIFY(b.isModified());

        auto step = b.undo();
        QVERIFY(step);
        QCOMPARE(step->position, 8);
        QCOMPARE(b.bytes(), QByteArray("xx01A6789"));
        b.undo();
        b.undo();
        QCOMPARE(b.bytes(), QByteArray("01AB456789"));
        b.redo();
        QCOMPARE(b.bytes(), QByteArray("xx01AB456789"));
        b.undo();
        b.undo();
        QCOMPARE(b.bytes(), QByteArray("0123456789"));
        QVERIFY(!b.isModified());
        QVERIFY(!b.canUndo());
        // A new edit drops what could be redone.
        b.insert(10, "!");
        QVERIFY(!b.canRedo());
        QCOMPARE(b.read(8, 100), QByteArray("89!"));
        QCOMPARE(b.at(10), uchar('!'));
        QCOMPARE(b.at(11), uchar(0));
    }

    // Typing: one step, also when the second digit changes the byte the first one wrote.
    void typingIsOneStep() {
        ByteBuffer b(QByteArray("\x00\x00\x00\x00", 4));
        b.overwrite(0, "\xA0", 1);
        b.overwrite(0, "\xAB", 1);
        b.overwrite(1, "\xC0", 1);
        b.overwrite(1, "\xCD", 1);
        QCOMPARE(b.bytes(), QByteArray("\xAB\xCD\x00\x00", 4));
        b.closeStep();
        b.overwrite(2, "\xEE", 1);
        b.undo();
        QCOMPARE(b.bytes(), QByteArray("\xAB\xCD\x00\x00", 4));
        b.undo();
        QCOMPARE(b.bytes(), QByteArray("\x00\x00\x00\x00", 4));
        QVERIFY(!b.isModified());
        // Inserting as one types, too.
        b.insert(4, "a", 2);
        b.insert(5, "b", 2);
        b.insert(6, "c", 2);
        QCOMPARE(b.read(4, 3), QByteArray("abc"));
        b.undo();
        QCOMPARE(b.size(), 4);
    }

    void savedState() {
        ByteBuffer b(QByteArray("abc"));
        b.overwrite(0, "x", 1);
        b.markSaved();
        QVERIFY(!b.isModified());
        b.overwrite(1, "y", 1);  // would merge, but saving ended the step
        QVERIFY(b.isModified());
        b.undo();
        QVERIFY(!b.isModified());
        QCOMPARE(b.bytes(), QByteArray("xbc"));
        b.undo();
        QVERIFY(b.isModified());
        b.redo();
        QVERIFY(!b.isModified());
    }

    // Random edits against a plain QByteArray doing the same.
    void randomEdits() {
        QRandomGenerator random(42);
        QByteArray model(4000, Qt::Uninitialized);
        for (char& c : model) c = char(random.bounded(256));
        ByteBuffer b(model);
        QList<QByteArray> history{model};
        for (int i = 0; i < 2000; ++i) {
            const qint64 at = random.bounded(int(model.size() + 1));
            const qint64 remove = random.bounded(std::min<int>(20, int(model.size() - at) + 1));
            QByteArray insert(random.bounded(10), Qt::Uninitialized);
            for (char& c : insert) c = char(random.bounded(256));
            if (remove == 0 && insert.isEmpty()) continue;  // no step
            b.replace(at, remove, insert);
            model.replace(at, remove, insert);
            history.append(model);
            if (i % 97 == 0) QCOMPARE(b.bytes(), model);
        }
        QCOMPARE(b.bytes(), model);
        for (int i = int(history.size()) - 2; i >= 0; --i) {
            QVERIFY(b.undo());
            if (i % 101 == 0) QCOMPARE(b.bytes(), history[i]);
        }
        QCOMPARE(b.bytes(), history.first());
        for (int i = 0; i < 500; ++i) b.redo();
        QCOMPARE(b.bytes(), history[500]);
    }

    void search() {
        ByteBuffer b(QByteArray("Hello, hello. HELLO!\x00\xFF\x00", 23));
        QCOMPARE(b.find("hello", 0), 7);
        QCOMPARE(b.find("hello", 0, true, true), 0);
        QCOMPARE(b.find("hello", 1, true, true), 7);
        QCOMPARE(b.find("hello", 23, false, true), 14);
        QCOMPARE(b.find("hello", 14, false, true), 7);
        QCOMPARE(b.find("hello", 7, false), std::nullopt);
        QCOMPARE(b.find(QByteArray("\x00\xFF", 2), 0), 20);
        QCOMPARE(b.find("bye", 0), std::nullopt);
        // A match across edits (pieces).
        b.overwrite(1, "E", 1);
        b.insert(3, "-");
        QCOMPARE(b.read(0, 7), QByteArray("HEl-lo,"));
        QCOMPARE(b.find("El-l", 0), 1);
    }

    // A file over the limit is read as shown; edits, search and detaching work the same.
    void largeFile() {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("big.bin"));
        QByteArray data(3 * 1024 * 1024 + 123, Qt::Uninitialized);
        for (qsizetype i = 0; i < data.size(); ++i) data[i] = char((i * 7) % 251);
        data.replace(2 * 1024 * 1024 + 65530, 6, "NEEDLE");  // across two blocks
        {
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(data);
        }
        QElapsedTimer timer;
        timer.start();
        std::optional<ByteBuffer> b = ByteBuffer::fromFile(path, nullptr, 1024 * 1024);
        QVERIFY(b);
        QVERIFY(b->isFileBacked());
        QCOMPARE(b->size(), data.size());
        QCOMPARE(b->read(1000, 200000), data.mid(1000, 200000));
        QCOMPARE(b->find("NEEDLE", 0), 2 * 1024 * 1024 + 65530);
        QCOMPARE(b->find("NEEDLE", data.size(), false), 2 * 1024 * 1024 + 65530);
        const QByteArray original = data;
        b->overwrite(5, "abc");
        data.replace(5, 3, "abc");
        QVERIFY(b->detachFromFile());
        QVERIFY(!b->isFileBacked());
        QCOMPARE(b->bytes(), data);
        b->undo();
        QCOMPARE(b->bytes(), original);
        QVERIFY2(timer.elapsed() < 5000, qPrintable(QString::number(timer.elapsed())));
        QVERIFY(!ByteBuffer::fromFile(dir.filePath(QStringLiteral("missing"))));
    }
};

QTEST_GUILESS_MAIN(TestByteBuffer)
#include "tst_bytebuffer.moc"

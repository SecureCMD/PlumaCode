// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// HX-03, HX-07: the hex editor's bytes: edits anywhere, undo and redo, the saved state, large
// files read as shown, and search. HX-19: search with wildcards, and replacing all as one step. HX-21: a file on a
// server read a block at a time.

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

    // QA-03: undo and redo mixed with typing (merged steps that also remove) and replacing all,
    // against a model: each step keeps only the bytes it changed.
    void randomUndoRedo() {
        QRandomGenerator random(7);
        QByteArray start(3000, Qt::Uninitialized);
        for (char& c : start) c = char('a' + random.bounded(26));
        ByteBuffer b(start);
        QList<QByteArray> undo{start};  // undo.last() is the current state
        QList<QByteArray> redo;
        auto randomBytes = [&random](int n) {
            QByteArray out(n, Qt::Uninitialized);
            for (char& c : out) c = char('a' + random.bounded(26));
            return out;
        };
        qint64 typingAt = -1;
        for (int i = 0; i < 3000; ++i) {
            QByteArray model = undo.last();
            const int what = random.bounded(10);
            if (what < 2 && b.canUndo()) {
                QVERIFY(b.undo());
                redo.append(undo.takeLast());
                typingAt = -1;
            } else if (what < 4 && b.canRedo()) {
                QVERIFY(b.redo());
                undo.append(redo.takeLast());
                typingAt = -1;
            } else if (what < 7) {
                // Typing over (insert mode off): a merged step that removes as it goes.
                const bool merges = typingAt >= 0 && random.bounded(4) != 0;
                if (!merges) {
                    b.closeStep();
                    typingAt = random.bounded(int(model.size() + 1));
                }
                const QByteArray typed = randomBytes(1 + random.bounded(3));
                const qint64 remove = std::min<qint64>(typed.size(), model.size() - typingAt);
                b.replace(typingAt, remove, typed, 1);
                model.replace(typingAt, remove, typed);
                typingAt += typed.size();
                if (merges)
                    undo.last() = model;  // the same step
                else
                    undo.append(model);
                redo.clear();
            } else if (what < 9) {
                b.closeStep();
                typingAt = -1;
                const qint64 at = random.bounded(int(model.size() + 1));
                const qint64 remove = random.bounded(std::min<int>(30, int(model.size() - at) + 1));
                const QByteArray insert = randomBytes(random.bounded(8));
                if (remove == 0 && insert.isEmpty()) continue;
                b.replace(at, remove, insert);
                model.replace(at, remove, insert);
                undo.append(model);
                redo.clear();
            } else {
                b.closeStep();
                typingAt = -1;
                std::vector<qint64> positions;
                for (qint64 at = random.bounded(50); at + 3 <= model.size(); at += 3 + random.bounded(200))
                    positions.push_back(at);
                if (positions.empty()) continue;
                const QByteArray with = randomBytes(random.bounded(6));
                if (with.isEmpty() && random.bounded(2)) continue;
                b.replaceAll(positions, 3, with);
                for (auto it = positions.rbegin(); it != positions.rend(); ++it) model.replace(*it, 3, with);
                undo.append(model);
                redo.clear();
            }
            QCOMPARE(b.bytes(), undo.last());
        }
        while (b.canUndo()) {
            QVERIFY(b.undo());
            redo.append(undo.takeLast());
            QCOMPARE(b.bytes(), undo.last());
        }
        QCOMPARE(b.bytes(), start);
        while (b.canRedo()) {
            QVERIFY(b.redo());
            undo.append(redo.takeLast());
        }
        QCOMPARE(b.bytes(), undo.last());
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
    // JS-05: saved a block at a time; over its own file, it reads the new one from then on;
    // cancelled, the file is as it was.
    void saveTo() {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("big.txt"));
        QByteArray data;
        for (int i = 0; data.size() < 9 * 1024 * 1024; ++i) data += "line " + QByteArray::number(i) + "\n";
        {
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(data);
        }
        std::optional<ByteBuffer> b = ByteBuffer::fromFile(path, nullptr, 1024 * 1024);
        QVERIFY(b && b->isFileBacked());
        b->insert(10, "inserted ");
        b->remove(5 * 1024 * 1024, 100);
        b->insert(b->size(), "end\n");
        data.insert(10, "inserted ");
        data.remove(5 * 1024 * 1024, 100);
        data += "end\n";
        auto onDisk = [&path] {
            QFile f(path);
            return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
        };

        // Cancelled: nothing changes.
        const QByteArray before = onDisk();
        QString error;
        QVERIFY(!b->saveTo(path, &error, [](qint64 written) { return written < (4 << 20); }));
        QCOMPARE(onDisk(), before);
        QVERIFY(b->isModified());
        QCOMPARE(b->bytes(), data);

        // Elsewhere: the history stays.
        const QString other = dir.filePath(QStringLiteral("copy.txt"));
        QVERIFY(b->saveTo(other, &error));
        QFile copy(other);
        QVERIFY(copy.open(QIODevice::ReadOnly));
        QCOMPARE(copy.readAll(), data);
        QVERIFY(!b->isModified());
        QVERIFY(b->canUndo());

        // Over its own file: read from the new one, with no history.
        b->insert(0, "x");
        data.insert(0, "x");
        const quint64 version = b->version();
        QVERIFY(b->saveTo(path, &error));
        QCOMPARE(onDisk(), data);
        QVERIFY(b->isFileBacked());
        QVERIFY(!b->isModified());
        QVERIFY(!b->canUndo());
        QVERIFY(b->version() > version);
        QCOMPARE(b->bytes(), data);
        b->insert(1, "y");
        QCOMPARE(b->read(0, 3), QByteArray("xyl"));
    }

    void wildcardsAndReplaceAll() {
        ByteBuffer b(QByteArray::fromHex("4D5A90004D5B91004D5A9F00"));
        const QByteArray mask = QByteArray::fromHex("FF00F0");
        const QByteArray pattern = QByteArray::fromHex("4D0090");
        QCOMPARE(b.find(pattern, 0, true, false, mask), std::optional<qint64>(0));
        QCOMPARE(b.find(pattern, 1, true, false, mask), std::optional<qint64>(4));
        QCOMPARE(b.find(pattern, 5, true, false, mask), std::optional<qint64>(8));
        QCOMPARE(b.find(pattern, 9, true, false, mask), std::nullopt);
        QCOMPARE(b.find(pattern, 12, false, false, mask), std::optional<qint64>(8));
        QCOMPARE(b.find(pattern, 8, false, false, mask), std::optional<qint64>(4));
        // All wildcards: anywhere.
        QCOMPARE(b.find(QByteArray(2, '\0'), 3, true, false, QByteArray(2, '\0')), std::optional<qint64>(3));
        // A mask of another length is no pattern.
        QCOMPARE(b.find(pattern, 0, true, false, QByteArray(2, char(0xFF))), std::nullopt);
        // Case folds under a mask too.
        ByteBuffer t(QByteArray("xxHeLLo"));
        QCOMPARE(t.find("he?lo", 0, true, true, QByteArray::fromHex("FFFF00FFFF")), std::optional<qint64>(2));

        // Replace all: one step, shorter and longer.
        b.replaceAll({0, 8}, 3, "AB");
        QCOMPARE(b.bytes(), QByteArray::fromHex("4142004D5B9100414200"));
        QVERIFY(b.isModified());
        b.undo();
        QCOMPARE(b.bytes(), QByteArray::fromHex("4D5A90004D5B91004D5A9F00"));
        QVERIFY(!b.isModified());
        b.redo();
        QCOMPARE(b.bytes(), QByteArray::fromHex("4142004D5B9100414200"));
        b.undo();
        b.replaceAll({0, 4, 8}, 1, "xyz");
        QCOMPARE(b.bytes(), QByteArray("xyz\x5A\x90\x00xyz\x5B\x91\x00xyz\x5A\x9F\x00", 18));
        QVERIFY(b.isEdited(0) && b.isEdited(8) && !b.isEdited(3));
        b.undo();
        b.replaceAll({1, 5}, 2, "");
        QCOMPARE(b.bytes(), QByteArray::fromHex("4D004D004D5A9F00"));

        // Many, against a plain array, over pieces already edited.
        QByteArray plain(20000, 'a');
        for (int i = 0; i < plain.size(); i += 7) plain[i] = 'b';
        ByteBuffer big(plain);
        big.overwrite(100, "bbbb");
        plain.replace(100, 4, "bbbb");
        std::vector<qint64> at;
        for (qint64 i = 0; i < plain.size(); ++i)
            if (plain[i] == 'b') at.push_back(i);
        big.replaceAll(at, 1, "XY");
        QByteArray expected;
        for (const char c : plain) expected += c == 'b' ? QByteArray("XY") : QByteArray(1, c);
        QCOMPARE(big.bytes(), expected);
        big.undo();
        QCOMPARE(big.bytes(), plain);
    }
    void fromServer() {
        const qint64 block = ByteBuffer::kServerBlock;
        QByteArray file(5 * block + 100, '\0');
        for (qsizetype i = 0; i < file.size(); ++i) file[i] = char(i * 7 + 1);
        // The requests, answered when the test says.
        std::vector<std::pair<qint64, ByteBuffer::Deliver>> asked;
        ByteBuffer b = ByteBuffer::fromServer(file.size(), file.left(block + 10), [&](qint64 offset, qint64 length, ByteBuffer::Deliver deliver) {
            QCOMPARE(length, std::min(block, qint64(file.size()) - offset));
            asked.push_back({offset, deliver});
        });
        QCOMPARE(b.size(), file.size());
        QVERIFY(!b.isComplete());
        QVERIFY(b.isAvailable(0, block));          // the first block came with the file
        QVERIFY(!b.isAvailable(block, 1));         // the second only in part: not kept
        QCOMPARE(b.read(0, 16), file.left(16));
        QVERIFY(asked.empty());
        // Reading what is not here asks for it once, and gives zeros meanwhile.
        QCOMPARE(b.read(3 * block, 4), QByteArray(4, '\0'));
        QCOMPARE(b.at(3 * block + 1), uchar(0));
        QCOMPARE(asked.size(), size_t(1));
        QCOMPARE(asked[0].first, 3 * block);
        asked[0].second(file.mid(3 * block, block));
        QVERIFY(b.isAvailable(3 * block, block));
        QCOMPARE(b.read(3 * block, 4), file.mid(3 * block, 4));
        // The last block is short; across two blocks, both asked for.
        b.read(5 * block - 2, 10);
        QCOMPARE(asked.size(), size_t(3));
        asked[2].second(file.mid(5 * block));
        asked[1].second(file.mid(4 * block, block));
        QCOMPARE(b.read(5 * block - 2, 10), file.mid(5 * block - 2, 10));
        // Typed bytes are always there.
        b.overwrite(2 * block, "xy");
        QVERIFY(b.isAvailable(2 * block, 2));
        QVERIFY(!b.isAvailable(2 * block, 3));
        // A delivery after the buffer is gone does nothing.
        b.read(block + 20, 1);
        ByteBuffer::Deliver late = asked.back().second;
        // At last, all of it.
        QVERIFY(!b.completeWith(file.left(10)));
        QVERIFY(b.completeWith(file));
        QVERIFY(b.isComplete());
        late(QByteArray(block, 'z'));  // after completing: ignored
        QByteArray expected = file;
        expected.replace(2 * block, 2, "xy");
        QCOMPARE(b.bytes(), expected);
        { ByteBuffer gone = ByteBuffer::fromServer(file.size(), {}, [&](qint64, qint64, ByteBuffer::Deliver d) { late = d; });
          gone.at(0); }
        late(file.left(block));  // its buffer is gone
    }
};

QTEST_GUILESS_MAIN(TestByteBuffer)
#include "tst_bytebuffer.moc"

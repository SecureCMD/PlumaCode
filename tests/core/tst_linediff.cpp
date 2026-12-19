// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// DG-01: the changed lines between two versions of a text, as the margin marks them.

#include <QElapsedTimer>
#include <QTest>

#include "core/LineDiff.h"

using plumacode::LineChange;
using Kind = plumacode::LineChange::Kind;

namespace {

QList<LineChange> diff(const char* base, const char* current) {
    const auto changes = plumacode::diffLines(QByteArrayView(base), QByteArrayView(current));
    return changes.value_or(QList<LineChange>{{Kind::Modified, -1, -1}});
}

}  // namespace

class TestLineDiff : public QObject {
    Q_OBJECT

private slots:
    void kinds() {
        QCOMPARE(diff("a\nb\nc\n", "a\nb\nc\n"), QList<LineChange>{});
        // Added, modified, deleted.
        QCOMPARE(diff("a\nc\n", "a\nb\nc\n"), (QList<LineChange>{{Kind::Added, 1, 1}}));
        QCOMPARE(diff("a\nb\nc\n", "a\nB\nc\n"), (QList<LineChange>{{Kind::Modified, 1, 1}}));
        QCOMPARE(diff("a\nb\nc\n", "a\nc\n"), (QList<LineChange>{{Kind::Deleted, 1, 1}}));
        // At the start and at the end.
        QCOMPARE(diff("b\n", "a\nb\n"), (QList<LineChange>{{Kind::Added, 0, 1}}));
        QCOMPARE(diff("a\nb\n", "a\n"), (QList<LineChange>{{Kind::Deleted, 1, 1}}));
        QCOMPARE(diff("a\nb\n", "a\nb\nc\nd\n"), (QList<LineChange>{{Kind::Added, 2, 2}}));
        // Without a final line break.
        QCOMPARE(diff("a\nb", "a\nbb"), (QList<LineChange>{{Kind::Modified, 1, 1}}));
        // An empty base (one empty line): its line is modified into the new ones.
        QCOMPARE(diff("", "x\ny"), (QList<LineChange>{{Kind::Modified, 0, 2}}));
    }

    void severalChanges() {
        // Two lines replaced by three, a line deleted further on, a line added at the end.
        QCOMPARE(diff("1\n2\n3\n4\n5\n6\n7\n", "1\nX\nY\nZ\n4\n5\n7\n8\n"),
                 (QList<LineChange>{{Kind::Modified, 1, 3}, {Kind::Deleted, 6, 1}, {Kind::Added, 7, 1}}));
        // A line split in two: modified and added.
        QCOMPARE(diff("a\nhello world\nb\n", "a\nhello\nworld\nb\n"), (QList<LineChange>{{Kind::Modified, 1, 2}}));
        // Two lines joined: one modified.
        QCOMPARE(diff("a\nhello\nworld\nb\n", "a\nhello world\nb\n"), (QList<LineChange>{{Kind::Modified, 1, 1}}));
        // The same line repeated: the change is found where it is.
        QCOMPARE(diff("x\nx\nx\nx\n", "x\nx\ny\nx\nx\n"), (QList<LineChange>{{Kind::Added, 2, 1}}));
    }

    // DG-05: the base lines each change replaces.
    void baseLines() {
        const auto changes = plumacode::diffLines(QByteArrayView("1\n2\n3\n4\n5\n6\n7\n"), QByteArrayView("1\nX\nY\nZ\n4\n5\n7\n8\n"));
        QVERIFY(changes);
        QCOMPARE(changes->size(), 3);
        QCOMPARE((*changes)[0].baseLine, 1);  // "2" and "3"
        QCOMPARE((*changes)[0].baseCount, 2);
        QCOMPARE((*changes)[1].baseLine, 5);  // "6"
        QCOMPARE((*changes)[1].baseCount, 1);
        QCOMPARE((*changes)[2].baseCount, 0);  // added
    }

    // GH-09: a line of the base, in the current text.
    void mapLines() {
        const QByteArray base = "a\nb\nc\nd\ne\nf\n";
        auto map = [&base](const QByteArray& current) {
            const auto changes = plumacode::diffLines(base, current);
            QList<qsizetype> out;
            for (qsizetype l = 0; l < 6; ++l) out << plumacode::mapLine(*changes, l);
            return out;
        };
        QCOMPARE(map(base), (QList<qsizetype>{0, 1, 2, 3, 4, 5}));
        // Two lines added before c, one at the end.
        QCOMPARE(map("a\nb\nx\ny\nc\nd\ne\nf\nz\n"), (QList<qsizetype>{0, 1, 4, 5, 6, 7}));
        // b deleted: its comment goes to the line after (c).
        QCOMPARE(map("a\nc\nd\ne\nf\n"), (QList<qsizetype>{0, 1, 1, 2, 3, 4}));
        // c and d into one line, a line added at the top.
        QCOMPARE(map("new\na\nb\nCD\ne\nf\n"), (QList<qsizetype>{1, 2, 3, 3, 4, 5}));
        // Everything after a deleted.
        QCOMPARE(map("a\n"), (QList<qsizetype>{0, 1, 1, 1, 1, 1}));
    }

    void tooDifferentOrCancelled() {
        QByteArray base;
        QByteArray current;
        for (int i = 0; i < 300; ++i) {
            base += "base " + QByteArray::number(i) + '\n';
            current += "other " + QByteArray::number(i) + '\n';
        }
        QVERIFY(!plumacode::diffLines(base, current, nullptr, 100));
        QVERIFY(plumacode::diffLines(base, current, nullptr, 1000));
        std::atomic<bool> cancel{true};
        QVERIFY(!plumacode::diffLines(base, current, &cancel));
    }

    // NF2-08: a few changes in a 10 MB text are found quickly.
    void largeText() {
        QByteArray base;
        base.reserve(10 * 1024 * 1024);
        int line = 0;
        while (base.size() < 10 * 1024 * 1024) base += "    some code on line " + QByteArray::number(line++) + ";\n";
        QByteArray current = base;
        current.replace("line 1000;", "line 1000; // edited");
        current.replace("line 200000;\n", "");
        current.insert(current.size() / 2, "a new line\n");
        QElapsedTimer clock;
        clock.start();
        const auto changes = plumacode::diffLines(base, current);
        const qint64 ms = clock.elapsed();
        QVERIFY(changes);
        QCOMPARE(changes->size(), 3);
        QVERIFY2(ms < 300, qPrintable(QString::number(ms)));
    }
};

QTEST_APPLESS_MAIN(TestLineDiff)
#include "tst_linediff.moc"

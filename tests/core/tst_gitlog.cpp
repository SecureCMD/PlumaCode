// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// GT-30: `git log` read, and the graph of branches laid out in lanes: a straight history, a
// branch and its merge, two tips, and a layout that goes on from one page to the next.

#include <QTest>

#include "core/GitLog.h"

using namespace plumacode::gitlog;
using namespace Qt::StringLiterals;

namespace {

Commit commit(const QString& oid, const QStringList& parents) {
    Commit c;
    c.oid = oid;
    c.parents = parents;
    return c;
}

// The lines of a row as text, sorted: "0>1" top lane to bottom lane, "*>1" dot to bottom,
// "0>*" top to dot.
QStringList lines(const Row& r) {
    QStringList out;
    for (const Row::Line& l : r.lines)
        out << (l.fromDot ? u"*"_s : QString::number(l.from)) + u'>' + (l.toDot ? u"*"_s : QString::number(l.to));
    out.sort();
    return out;
}

}  // namespace

class TestGitLog : public QObject {
    Q_OBJECT

private slots:
    void parse() {
        const QByteArray out = "aaa\0bbb ccc\0Ana Ñ\0ana@x.org\0001700000000\0HEAD -> main, origin/main, tag: v1.0\0Merge things\x1e\n"
                               "bbb\0\0Bo\0bo@x.org\0001600000000\0\0First\x1e\n"_ba;
        const QList<Commit> c = parseLog(out);
        QCOMPARE(c.size(), 2);
        QCOMPARE(c[0].oid, u"aaa"_s);
        QCOMPARE(c[0].parents, (QStringList{u"bbb"_s, u"ccc"_s}));
        QCOMPARE(c[0].author, u"Ana Ñ"_s);
        QCOMPARE(c[0].date, 1700000000);
        QCOMPARE(c[0].refs, (QStringList{u"HEAD -> main"_s, u"origin/main"_s, u"tag: v1.0"_s}));
        QCOMPARE(c[0].subject, u"Merge things"_s);
        QVERIFY(c[1].parents.isEmpty());
        QVERIFY(c[1].refs.isEmpty());
    }

    void straight() {
        Graph g;
        const QList<Row> rows = g.add({commit(u"c"_s, {u"b"_s}), commit(u"b"_s, {u"a"_s}), commit(u"a"_s, {})});
        for (const Row& r : rows) QCOMPARE(r.lane, 0);
        QCOMPARE(lines(rows[0]), QStringList{u"*>0"_s});
        QCOMPARE(lines(rows[1]), (QStringList{u"*>0"_s, u"0>*"_s}));
        QCOMPARE(lines(rows[2]), QStringList{u"0>*"_s});
        QCOMPARE(rows[0].lanes, 1);
    }

    // m merges f into d: f in lane 1 from m down to f, then back into b.
    //   m      lane 0, parents d and f
    //   f      lane 1
    //   d      lane 0
    //   b      lane 0, where both meet
    void branchAndMerge() {
        Graph g;
        const QList<Row> rows = g.add({commit(u"m"_s, {u"d"_s, u"f"_s}), commit(u"f"_s, {u"b"_s}), commit(u"d"_s, {u"b"_s}),
                                       commit(u"b"_s, {})});
        QVERIFY(rows[0].merge);
        QCOMPARE(lines(rows[0]), (QStringList{u"*>0"_s, u"*>1"_s}));
        QCOMPARE(rows[1].lane, 1);
        QCOMPARE(lines(rows[1]), (QStringList{u"*>1"_s, u"0>0"_s, u"1>*"_s}));
        QCOMPARE(rows[2].lane, 0);
        QCOMPARE(lines(rows[2]), (QStringList{u"*>0"_s, u"0>*"_s, u"1>1"_s}));
        QCOMPARE(rows[3].lane, 0);
        QCOMPARE(lines(rows[3]), (QStringList{u"0>*"_s, u"1>*"_s}));
        QCOMPARE(rows[1].lanes, 2);
    }

    // Two tips (all branches): the second starts in a lane of its own.
    void twoTips() {
        Graph g;
        const QList<Row> rows = g.add({commit(u"x"_s, {u"a"_s}), commit(u"y"_s, {u"a"_s}), commit(u"a"_s, {})});
        QCOMPARE(rows[0].lane, 0);
        QCOMPARE(rows[1].lane, 1);
        QCOMPARE(lines(rows[2]), (QStringList{u"0>*"_s, u"1>*"_s}));
        QVERIFY(rows[0].lines.first().colour != rows[1].lines.first().colour);
    }

    // A page, then the next: the same as all at once.
    void pages() {
        const QList<Commit> all{commit(u"m"_s, {u"d"_s, u"f"_s}), commit(u"f"_s, {u"b"_s}), commit(u"d"_s, {u"b"_s}), commit(u"b"_s, {})};
        Graph whole;
        const QList<Row> once = whole.add(all);
        Graph paged;
        QList<Row> rows = paged.add(all.mid(0, 2));
        rows += paged.add(all.mid(2));
        QCOMPARE(rows.size(), once.size());
        for (qsizetype i = 0; i < rows.size(); ++i) {
            QCOMPARE(rows[i].lane, once[i].lane);
            QCOMPARE(lines(rows[i]), lines(once[i]));
        }
    }

    // kPatchLogFormat: a commit's changes after it are left out.
    void withPatches() {
        const QByteArray out = "\x1e" "aaa\0bbb\0Ana\0a@x\0" "1700000000\0\0Change\0\ndiff --git a/f b/f\n@@ -1 +1 @@\n-x\n+y\n"
                               "\x1e" "bbb\0\0Ana\0a@x\0" "1600000000\0\0First\0\ndiff --git a/f b/f\n"_ba;
        const QList<Commit> c = parseLog(out);
        QCOMPARE(c.size(), 2);
        QCOMPARE(c[0].subject, u"Change"_s);
        QCOMPARE(c[1].subject, u"First"_s);
    }
};

QTEST_GUILESS_MAIN(TestGitLog)
#include "tst_gitlog.moc"

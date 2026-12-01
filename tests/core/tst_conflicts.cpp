// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// GT-40: conflict markers found (with and without diff3's base, CRLF, half markers left out)
// and resolved by keeping one side or both.

#include <QTest>

#include "core/Conflicts.h"

using namespace plumacode::conflicts;
using namespace Qt::StringLiterals;

class TestConflicts : public QObject {
    Q_OBJECT

private slots:
    void findThem() {
        const QByteArray text = "a\n<<<<<<< HEAD\nmine\n=======\ntheirs\n>>>>>>> feature/x\nb\n"
                                "<<<<<<< ours\nm\n||||||| base\nold\n=======\nt\n>>>>>>> theirs\n"_ba;
        const QList<Conflict> c = find(text);
        QCOMPARE(c.size(), 2);
        QCOMPARE(c[0].start, 1);
        QCOMPARE(c[0].middle, 3);
        QCOMPARE(c[0].end, 5);
        QCOMPARE(c[0].base, -1);
        QCOMPARE(c[0].oursLabel, u"HEAD"_s);
        QCOMPARE(c[0].theirsLabel, u"feature/x"_s);
        QCOMPARE(c[1].base, 9);
        // Not conflicts: a line of seven "=" alone, a start never ended, "<<<<<<<<" (eight).
        QVERIFY(find("=======\n<<<<<<< x\nhalf\n"_ba).isEmpty());
        QVERIFY(find("<<<<<<<< x\na\n=======\nb\n>>>>>>> y\n"_ba).isEmpty());
    }

    void resolve() {
        const QByteArray text = "a\n<<<<<<< HEAD\nmine\n=======\ntheirs\n>>>>>>> x\nb\n"_ba;
        const Conflict c = find(text).first();
        QCOMPARE(resolution(text, c, Keep::Ours), "mine\n"_ba);
        QCOMPARE(resolution(text, c, Keep::Theirs), "theirs\n"_ba);
        QCOMPARE(resolution(text, c, Keep::Both), "mine\ntheirs\n"_ba);
        // diff3: the base is left out.
        const QByteArray three = "<<<<<<< a\nm\n||||||| b\nold\n=======\nt\n>>>>>>> c\n"_ba;
        QCOMPARE(resolution(three, find(three).first(), Keep::Ours), "m\n"_ba);
        // CRLF, and one side empty.
        const QByteArray crlf = "<<<<<<< a\r\nm\r\n=======\r\n>>>>>>> c\r\n"_ba;
        QCOMPARE(resolution(crlf, find(crlf).first(), Keep::Ours), "m\r\n"_ba);
        QCOMPARE(resolution(crlf, find(crlf).first(), Keep::Theirs), QByteArray());
    }
};

QTEST_GUILESS_MAIN(TestConflicts)
#include "tst_conflicts.moc"

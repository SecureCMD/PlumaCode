// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Fuzzy matching for the command palette (B-04) and Goto Anything (B-03).

#include <QElapsedTimer>
#include <QTest>

#include <algorithm>

#include "BenchFactor.h"
#include "core/FuzzyMatcher.h"

using plumacode::fuzzyMatch;

namespace {

// The texts that match, best first.
QStringList ranked(const QString& query, const QStringList& texts) {
    QList<std::pair<int, QString>> scored;
    for (const QString& t : texts)
        if (const auto m = fuzzyMatch(query, t)) scored.append({m->score, t});
    std::stable_sort(scored.begin(), scored.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    QStringList out;
    for (const auto& s : scored) out << s.second;
    return out;
}

}  // namespace

class TestFuzzy : public QObject {
    Q_OBJECT

private slots:
    void matchesInOrderIgnoringCase() {
        QVERIFY(fuzzyMatch(u"dup", u"Line: Duplicate Line"));
        QVERIFY(fuzzyMatch(u"DUPL", u"duplicate"));
        QVERIFY(!fuzzyMatch(u"lud", u"duplicate"));
        QVERIFY(!fuzzyMatch(u"dupx", u"duplicate"));
        QVERIFY(!fuzzyMatch(u"duplicates", u"duplicate"));
        // Spaces match anything; an empty query matches everything.
        QVERIFY(fuzzyMatch(u"dup line", u"Duplicate Line"));
        QCOMPARE(fuzzyMatch(u"", u"x")->score, 0);
        QCOMPARE(fuzzyMatch(u"  ", u"x")->score, 0);
        // Not ASCII.
        QVERIFY(fuzzyMatch(u"ñan", u"Mañana"));
        QVERIFY(fuzzyMatch(u"ÉTÉ", u"été"));
    }

    void positionsAreTheBestOnes() {
        // Word starts, not the first letters found.
        QCOMPARE(fuzzyMatch(u"dl", u"Edit: Delete Line")->positions, (QList<int>{6, 13}));
        QCOMPARE(fuzzyMatch(u"line", u"Online: Line")->positions, (QList<int>{8, 9, 10, 11}));
        QCOMPARE(fuzzyMatch(u"tc", u"toggleComment")->positions, (QList<int>{0, 6}));
    }

    void ranking() {
        const QStringList commands = {QStringLiteral("Edit: Undo"),          QStringLiteral("Line: Duplicate Line"),
                                      QStringLiteral("Line: Delete Line"),   QStringLiteral("Code Folding: Fold All"),
                                      QStringLiteral("Selection: Split into Lines"), QStringLiteral("Line: Move Line Down"),
                                      QStringLiteral("File: Save All"),      QStringLiteral("Find: Go to Line…")};
        // Both "D… L…" commands first, the one with the letters closer together ahead.
        QCOMPARE(ranked(QStringLiteral("dl"), commands).mid(0, 2),
                 (QStringList{QStringLiteral("Line: Delete Line"), QStringLiteral("Line: Duplicate Line")}));
        QCOMPARE(ranked(QStringLiteral("delete"), commands).first(), QStringLiteral("Line: Delete Line"));
        QCOMPARE(ranked(QStringLiteral("save all"), commands).first(), QStringLiteral("File: Save All"));
        QCOMPARE(ranked(QStringLiteral("goto"), commands).first(), QStringLiteral("Find: Go to Line…"));
        QCOMPARE(ranked(QStringLiteral("fold al"), commands).first(), QStringLiteral("Code Folding: Fold All"));
        // Consecutive letters beat scattered ones (word starts, though, count more: "dl" finds
        // "Duplicate Line").
        QCOMPARE(ranked(QStringLiteral("line"), {QStringLiteral("blxixnxe"), QStringLiteral("Online")}).first(),
                 QStringLiteral("Online"));
        // A file name ranks above a match spread over the path (Goto Anything).
        QCOMPARE(ranked(QStringLiteral("main"),
                        {QStringLiteral("src/markdown/MdInlines.cpp"), QStringLiteral("src/main.cpp")}).first(),
                 QStringLiteral("src/main.cpp"));
    }

    // B-04: well under 5 ms for a few hundred commands.
    void fastEnough() {
        QStringList texts;
        for (int i = 0; i < 2000; ++i)
            texts << QStringLiteral("Category %1: Some Command Name With Several Words %2").arg(i % 17).arg(i);
        QElapsedTimer timer;
        timer.start();
        int matched = 0;
        for (const QString& t : texts)
            if (fuzzyMatch(u"swrd", t)) ++matched;
        const qint64 us = timer.nsecsElapsed() / 1000;
        QCOMPARE(matched, 2000);
        qInfo("2000 texts: %lld us", us);
        QVERIFY(us < 20000 * benchFactor());
    }
};

QTEST_MAIN(TestFuzzy)
#include "tst_fuzzy.moc"

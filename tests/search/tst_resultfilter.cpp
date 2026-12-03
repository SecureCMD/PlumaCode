// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// B-23: filters on Find in Files' results, one after another as `grep -v | grep -v`.

#include <QTest>

#include "search/ResultFilter.h"

using plumacode::ResultFilter;
using plumacode::stageRemoving;

class TestResultFilter : public QObject {
    Q_OBJECT

private slots:
    void parse_data() {
        QTest::addColumn<QString>("input");
        QTest::addColumn<bool>("keep");
        QTest::addColumn<bool>("onPath");
        QTest::addColumn<bool>("regex");
        QTest::addColumn<QString>("text");
        QTest::newRow("text") << QString::fromUtf8("autocomplete\", true") << false << false << false << QString::fromUtf8("autocomplete\", true");
        QTest::newRow("spaces around") << QString::fromUtf8("  foo bar  ") << false << false << false << QString::fromUtf8("foo bar");
        QTest::newRow("minus") << QString::fromUtf8("-foo") << false << false << false << QString::fromUtf8("foo");
        QTest::newRow("a leading minus") << QString::fromUtf8("--foo") << false << false << false << QString::fromUtf8("-foo");
        QTest::newRow("keep") << QString::fromUtf8("+foo") << true << false << false << QString::fromUtf8("foo");
        QTest::newRow("path") << QString::fromUtf8("path:components/autocomplete") << false << true << false << QString::fromUtf8("components/autocomplete");
        QTest::newRow("keep path") << QString::fromUtf8("+path:src/") << true << true << false << QString::fromUtf8("src/");
        QTest::newRow("regex") << QString::fromUtf8("/fo+\\(/") << false << false << true << QString::fromUtf8("/fo+\\(/");
        QTest::newRow("regex any case") << QString::fromUtf8("/todo/i") << false << false << true << QString::fromUtf8("/todo/i");
        QTest::newRow("a slash alone") << QString::fromUtf8("/") << false << false << false << QString::fromUtf8("/");
    }

    void parse() {
        QFETCH(QString, input);
        const auto filter = ResultFilter::parse(input);
        QVERIFY(filter);
        QTEST(filter->keep, "keep");
        QTEST(filter->onPath, "onPath");
        QTEST(filter->regex.has_value(), "regex");
        QTEST(filter->text, "text");
        // Written back, it reads the same.
        const auto again = ResultFilter::parse(filter->written());
        QVERIFY(again);
        QCOMPARE(again->keep, filter->keep);
        QCOMPARE(again->onPath, filter->onPath);
        QCOMPARE(again->text, filter->text);
    }

    void nothingToFilter() {
        QVERIFY(!ResultFilter::parse(QString()));
        QVERIFY(!ResultFilter::parse(QStringLiteral("  ")));
        QVERIFY(!ResultFilter::parse(QStringLiteral("+")));
        QVERIFY(!ResultFilter::parse(QStringLiteral("path:")));
        QString error;
        QVERIFY(!ResultFilter::parse(QStringLiteral("/(/"), &error));
        QVERIFY(!error.isEmpty());
    }

    void hits() {
        const auto text = *ResultFilter::parse(QStringLiteral("Auto"));
        QVERIFY(text.hits(QStringLiteral("import Auto from"), QStringLiteral("a.ts")));
        QVERIFY(!text.hits(QStringLiteral("import auto from"), QStringLiteral("Auto.ts")));  // its case; the line only
        const auto path = *ResultFilter::parse(QStringLiteral("path:components/"));
        QVERIFY(path.hits(QStringLiteral("x"), QStringLiteral("src/components/a.ts")));
        QVERIFY(path.hits(QStringLiteral("x"), QStringLiteral("components/a.ts")));
        QVERIFY(!path.hits(QStringLiteral("x"), QStringLiteral("src/mycomponents/a.ts")));  // a name's start
        QVERIFY(!path.hits(QStringLiteral("components/"), QStringLiteral("src/a.ts")));
        const auto file = *ResultFilter::parse(QStringLiteral("path:a.txt"));
        QVERIFY(file.hits(QString(), QStringLiteral("a.txt")) && file.hits(QString(), QStringLiteral("src/a.txt")));
        QVERIFY(!file.hits(QString(), QStringLiteral("data.txt")));
        const auto re = *ResultFilter::parse(QStringLiteral("/^\\s*\\/\\//"));  // comment lines
        QVERIFY(re.hits(QStringLiteral("   // todo"), QString()));
        QVERIFY(!re.hits(QStringLiteral("x // todo"), QString()));
        const auto anyCase = *ResultFilter::parse(QStringLiteral("/todo/i"));
        QVERIFY(anyCase.hits(QStringLiteral("TODO"), QString()));
    }

    // The request: leave out what has `"autocomplete", true`, then what has `components/autocomplete`.
    void stages() {
        QList<ResultFilter> filters{*ResultFilter::parse(QStringLiteral("\"autocomplete\", true")),
                                    *ResultFilter::parse(QStringLiteral("components/autocomplete"))};
        const QString path = QStringLiteral("src/app.ts");
        QCOMPARE(stageRemoving(filters, QStringLiteral("set(\"autocomplete\", true)"), path), 0);
        QCOMPARE(stageRemoving(filters, QStringLiteral("import x from \"components/autocomplete\""), path), 1);
        QCOMPARE(stageRemoving(filters, QStringLiteral("autocomplete: false"), path), -1);
        // Keep only, then leave out.
        filters.prepend(*ResultFilter::parse(QStringLiteral("+path:src/")));
        QCOMPARE(stageRemoving(filters, QStringLiteral("autocomplete: false"), QStringLiteral("test/a.ts")), 0);
        // A filter turned off lets everything through.
        filters[0].enabled = false;
        QCOMPARE(stageRemoving(filters, QStringLiteral("autocomplete: false"), QStringLiteral("test/a.ts")), -1);
    }
};

QTEST_GUILESS_MAIN(TestResultFilter)
#include "tst_resultfilter.moc"

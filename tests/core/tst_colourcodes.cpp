// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD
//
// E-09: #RRGGBB colour codes found in text, and the text colour that reads on each.

#include <QTest>

#include "core/ColourCodes.h"

using namespace plumacode;

class TestColourCodes : public QObject {
    Q_OBJECT

private slots:
    void finds() {
        const QString text = QStringLiteral("color: #FF8800; background:#00aaFF\n#123abc");
        const QList<colours::ColourCode> codes = colours::find(text);
        QCOMPARE(codes.size(), 3);
        QCOMPARE(codes[0].start, text.indexOf(u'#'));
        QCOMPARE(codes[0].length, 7);
        QCOMPARE(codes[0].colour, quint32(0xFF8800));
        QCOMPARE(codes[1].colour, quint32(0x00AAFF));
        QCOMPARE(codes[2].start, text.size() - 7);  // at the very end
        QCOMPARE(codes[2].colour, quint32(0x123ABC));
    }

    void notCodes_data() {
        QTest::addColumn<QString>("text");
        QTest::newRow("too short") << QStringLiteral("#12345");
        QTest::newRow("short form") << QStringLiteral("#fff");
        QTest::newRow("seven digits") << QStringLiteral("#1234567");
        QTest::newRow("with alpha") << QStringLiteral("#12345678");
        QTest::newRow("not hex") << QStringLiteral("#12345g");
        QTest::newRow("inside a word") << QStringLiteral("a#123456");
        QTest::newRow("followed by a letter") << QStringLiteral("#123456z");
        QTest::newRow("a heading") << QStringLiteral("## 123456");
        QTest::newRow("after another hash") << QStringLiteral("##123456");
        QTest::newRow("an HTML entity") << QStringLiteral("&#123456;");
    }

    void notCodes() {
        QFETCH(QString, text);
        QVERIFY(colours::find(text).isEmpty());
    }

    void around() {
        // Brackets, quotes and punctuation around a code do not matter.
        for (const char* t : {"(#a1b2c3)", "\"#a1b2c3\"", "'#a1b2c3',", "[#a1b2c3]", "`#a1b2c3`", "#a1b2c3."}) {
            const QList<colours::ColourCode> codes = colours::find(QString::fromLatin1(t));
            QVERIFY2(codes.size() == 1, t);
            QCOMPARE(codes[0].colour, quint32(0xA1B2C3));
        }
        QCOMPARE(colours::find(QStringLiteral("#000000#ffffff")).size(), 0);  // stuck together
    }

    void textColour() {
        QCOMPARE(colours::textOn(quint32(0xFFFFFF)), quint32(0x000000));
        QCOMPARE(colours::textOn(quint32(0xFFFF00)), quint32(0x000000));
        QCOMPARE(colours::textOn(quint32(0x000000)), quint32(0xFFFFFF));
        QCOMPARE(colours::textOn(quint32(0x0000FF)), quint32(0xFFFFFF));
        QCOMPARE(colours::textOn(quint32(0x808080)), quint32(0x000000));
    }
};

QTEST_GUILESS_MAIN(TestColourCodes)
#include "tst_colourcodes.moc"

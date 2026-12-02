// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// E-09: colour codes (#RGB, #RGBA, #RRGGBB, #RRGGBBAA) found in text, blended with a background
// when they have alpha, and the text colour that reads on each.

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
        QTest::newRow("two digits") << QStringLiteral("#ab");
        QTest::newRow("five digits") << QStringLiteral("#12345");
        QTest::newRow("seven digits") << QStringLiteral("#1234567");
        QTest::newRow("nine digits") << QStringLiteral("#123456789");
        QTest::newRow("an issue") << QStringLiteral("fixes #123");
        QTest::newRow("a longer issue") << QStringLiteral("see #1024.");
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

    void otherForms() {
        const QString text = QStringLiteral("#fff #F0A8 #11223380 #333 #9999 #1a2 #ace");
        const QList<colours::ColourCode> codes = colours::find(text);
        QCOMPARE(codes.size(), 7);
        QCOMPARE(codes[0].length, 4);
        QCOMPARE(codes[0].colour, quint32(0xFFFFFF));
        QCOMPARE(codes[0].alpha, 255);
        QCOMPARE(codes[1].colour, quint32(0xFF00AA));  // #RGBA: each digit twice
        QCOMPARE(codes[1].alpha, 0x88);
        QCOMPARE(codes[2].length, 9);
        QCOMPARE(codes[2].colour, quint32(0x112233));
        QCOMPARE(codes[2].alpha, 0x80);
        QCOMPARE(codes[3].colour, quint32(0x333333));  // digits only, all the same: a grey
        QCOMPARE(codes[4].colour, quint32(0x999999));
        QCOMPARE(codes[4].alpha, 0x99);
        QCOMPARE(codes[5].colour, quint32(0x11AA22));
        QCOMPARE(codes[6].colour, quint32(0xAACCEE));
    }

    void blend() {
        colours::ColourCode red;
        red.colour = 0xFF0000;
        QCOMPARE(colours::over(red, 0x0000FF), quint32(0xFF0000));  // opaque: itself
        red.alpha = 0;
        QCOMPARE(colours::over(red, 0x0000FF), quint32(0x0000FF));  // transparent: the background
        red.alpha = 0x80;
        QCOMPARE(colours::over(red, 0xFFFFFF), quint32(0xFF7F7F));
        QCOMPARE(colours::over(red, 0x000000), quint32(0x800000));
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

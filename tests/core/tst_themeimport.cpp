// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD
//
// T-13: VS Code and TextMate themes as PlumaCode themes.

#include <QTest>

#include "core/Theme.h"
#include "core/ThemeImport.h"
#include "ThemeImportSamples.h"

using plumacode::Theme;
using plumacode::Token;

class TestThemeImport : public QObject {
    Q_OBJECT

private slots:
    void vsCode() {
        const QByteArray json = kVsCodeTheme;
        QString error;
        const auto text = plumacode::themeimport::convert(json, QStringLiteral("Midnight"), &error);
        QVERIFY2(text, qPrintable(error));
        const auto theme = Theme::fromJsonc(*text, &error);
        QVERIFY2(theme, qPrintable(error + QString::fromUtf8(*text)));
        QVERIFY(theme->dark);
        QCOMPARE(theme->editor.background, plumacode::Rgb(0x101820));
        QCOMPARE(theme->editor.caret, plumacode::Rgb(0xFFCC00));
        QCOMPARE(theme->style(Token::Comment).color, plumacode::Rgb(0x6A9955));  // the first rule wins
        QVERIFY(theme->style(Token::Comment).italic);
        QCOMPARE(theme->style(Token::Keyword).color, plumacode::Rgb(0xC586C0));
        QCOMPARE(theme->style(Token::String).color, plumacode::Rgb(0xCE9178));
        QVERIFY(theme->style(Token::Number).bold);
        QVERIFY(theme->ui.styled);
        QCOMPARE(theme->ui.statusBar, plumacode::Rgb(0x334455));
        QCOMPARE(theme->name, QStringLiteral("Midnight"));
    }

    void tmTheme() {
        const QByteArray xml = kTmTheme;
        QString error;
        const auto text = plumacode::themeimport::convert(xml, QString(), &error);
        QVERIFY2(text, qPrintable(error));
        const auto theme = Theme::fromJsonc(*text, &error);
        QVERIFY2(theme, qPrintable(error));
        QVERIFY(!theme->dark);
        QCOMPARE(theme->name, QStringLiteral("Paper"));
        QCOMPARE(theme->editor.background, plumacode::Rgb(0xFAFAF0));
        QCOMPARE(theme->editor.caret, plumacode::Rgb(0x000000));
        QCOMPARE(theme->editor.currentLine, plumacode::Rgb(0xF0F0E0));
        QCOMPARE(theme->style(Token::Comment).color, plumacode::Rgb(0x808080));
        QVERIFY(theme->style(Token::Comment).italic);
        QCOMPARE(theme->style(Token::Keyword).color, plumacode::Rgb(0x0000C0));
    }

    void plumaCodeThemesAreLeftAlone() {
        QString error = QStringLiteral("x");
        QVERIFY(!plumacode::themeimport::convert(R"({ "name": "Mine", "editor": { "background": "#000000" } })", {}, &error));
        QVERIFY(error.isEmpty());
        QVERIFY(!plumacode::themeimport::convert("<plist><broken", {}, &error));
        QVERIFY(!error.isEmpty());
    }
};

QTEST_APPLESS_MAIN(TestThemeImport)
#include "tst_themeimport.moc"

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// JSONC parsing and themes (core/Jsonc, core/Theme).

#include <QJsonArray>
#include <QJsonObject>
#include <QTest>

#include "core/Jsonc.h"
#include "core/Theme.h"

using plumacode::Theme;
using plumacode::Token;

class TestTheme : public QObject {
    Q_OBJECT

private slots:
    void jsoncCommentsAndTrailingCommas();
    void jsoncKeepsCommentLikeTextInStrings();
    void jsoncErrorsHaveLineNumbers();
    void builtinThemesAreComplete();
    void userThemeOverridesOnlyItsKeys();
    void userThemeInheritsItsKind();
    void invalidValuesAreRejected();
    void shortColours();
    void lightAndDarkVariants();
    void scrollBars();
};

void TestTheme::jsoncCommentsAndTrailingCommas() {
    const QByteArray text = R"({
        // line comment
        "a": 1, /* block
                   comment */
        "b": [1, 2, 3,],
        "c": {"d": true,},
    })";
    QString error;
    const QJsonDocument doc = plumacode::parseJsonc(text, &error);
    QVERIFY2(doc.isObject(), qPrintable(error));
    QCOMPARE(doc.object().value("a").toInt(), 1);
    QCOMPARE(doc.object().value("b").toArray().size(), 3);
    QVERIFY(doc.object().value("c").toObject().value("d").toBool());
}

void TestTheme::jsoncKeepsCommentLikeTextInStrings() {
    const QJsonDocument doc = plumacode::parseJsonc(R"({"url": "https://x.y/*z*/", "q": "say \"// hi\"", "e": "a,}"})");
    QCOMPARE(doc.object().value("url").toString(), QStringLiteral("https://x.y/*z*/"));
    QCOMPARE(doc.object().value("q").toString(), QStringLiteral("say \"// hi\""));
    QCOMPARE(doc.object().value("e").toString(), QStringLiteral("a,}"));
}

void TestTheme::jsoncErrorsHaveLineNumbers() {
    QString error;
    const QJsonDocument doc = plumacode::parseJsonc("{\n  // ok\n  \"a\": 1\n  \"b\": 2\n}", &error);
    QVERIFY(doc.isNull());
    QVERIFY2(error.startsWith(QStringLiteral("line 4")) || error.startsWith(QStringLiteral("line 3")), qPrintable(error));
}

void TestTheme::builtinThemesAreComplete() {
    const Theme& light = Theme::builtin(false);
    const Theme& dark = Theme::builtin(true);
    QCOMPARE(light.name, QStringLiteral("Light"));
    QCOMPARE(dark.name, QStringLiteral("Dark"));
    QVERIFY(!light.dark);
    QVERIFY(dark.dark);
    for (Token t : {Token::Comment, Token::Keyword, Token::String, Token::Number, Token::Preprocessor, Token::Link}) {
        QVERIFY(light.style(t).hasColor);
        QVERIFY(dark.style(t).hasColor);
    }
    QVERIFY(light.style(Token::Comment).italic);
    QVERIFY(light.style(Token::Keyword).bold);
    QVERIFY(light.markdown.colors.background != dark.markdown.colors.background);
    QVERIFY(light.markdown.colors.text != dark.markdown.colors.text);
    QCOMPARE(light.markdown.maxWidth, 760.0);
    QCOMPARE(light.markdown.headingScale[0], 2.0);
    // G-14: the DOS window frames the current group in white, the others in grey.
    const Theme& dos = Theme::dos();
    QVERIFY(dos.ui.styled);
    QCOMPARE(dos.ui.border, plumacode::Rgb(0xAAAAAA));
    QCOMPARE(dos.ui.activeBorder, plumacode::Rgb(0xFFFFFF));
}

void TestTheme::userThemeOverridesOnlyItsKeys() {
    QString error;
    const auto theme = Theme::fromJsonc(R"({
        "name": "Sepia",
        "markdown": { "maxWidth": 680, "colors": { "background": "#F4ECD8" } },
        "syntax": { "keyword": { "color": "#AA0000" } },
    })", &error);
    QVERIFY2(theme, qPrintable(error));
    const Theme& light = Theme::builtin(false);
    QCOMPARE(theme->name, QStringLiteral("Sepia"));
    QCOMPARE(theme->markdown.maxWidth, 680.0);
    QCOMPARE(theme->markdown.colors.background, 0xF4ECD8u);
    QCOMPARE(theme->markdown.colors.text, light.markdown.colors.text);  // inherited
    QCOMPARE(theme->style(Token::Keyword).color, 0xAA0000u);
    QVERIFY(theme->style(Token::Keyword).bold);                         // inherited attribute
    QCOMPARE(theme->style(Token::String).color, light.style(Token::String).color);
}

void TestTheme::userThemeInheritsItsKind() {
    const auto theme = Theme::fromJsonc(R"({"dark": true, "markdown": {"fontSize": 17}})");
    QVERIFY(theme);
    QVERIFY(theme->dark);
    QCOMPARE(theme->markdown.colors.background, Theme::builtin(true).markdown.colors.background);
    QCOMPARE(theme->markdown.fontSize, 17.0);
}

void TestTheme::invalidValuesAreRejected() {
    QString error;
    QVERIFY(!Theme::fromJsonc(R"({"markdown": {"colors": {"text": "red"}}})", &error));
    QVERIFY2(error.contains(QStringLiteral("text")), qPrintable(error));
    QVERIFY(!Theme::fromJsonc(R"({"markdown": {"lineHeight": 9}})", &error));
    QVERIFY2(error.contains(QStringLiteral("lineHeight")), qPrintable(error));
    QVERIFY(!Theme::fromJsonc("[1, 2]", &error));
    QVERIFY(!Theme::fromJsonc("{ not json", &error));
}

void TestTheme::shortColours() {
    const auto theme = Theme::fromJsonc(R"({"editor": {"background": "#abc"}})");
    QVERIFY(theme);
    QCOMPARE(theme->editor.background, 0xAABBCCu);
}


// T-11: a variant for each appearance of the system, on top of the rest of the file.
void TestTheme::lightAndDarkVariants() {
    const QByteArray jsonc = R"({
        "base": "light",
        "editor": { "background": "#111111" },
        "dark": { "dark": true, "editor": { "background": "#222222" } },
        "light": { "editor": { "caret": "#333333" } },
    })";
    const auto plain = Theme::fromJsonc(jsonc);
    QVERIFY(plain);
    QCOMPARE(plain->editor.background, plumacode::Rgb(0x111111));
    const auto dark = Theme::fromJsonc(jsonc, nullptr, nullptr, true);
    QVERIFY(dark);
    QVERIFY(dark->dark);
    QCOMPARE(dark->editor.background, plumacode::Rgb(0x222222));
    const auto light = Theme::fromJsonc(jsonc, nullptr, nullptr, false);
    QVERIFY(light);
    QCOMPARE(light->editor.background, plumacode::Rgb(0x111111));
    QCOMPARE(light->editor.caret, plumacode::Rgb(0x333333));
}

// The scroll bars' colours follow the selected item and the background until a theme sets them,
// also through "base"; the width is 2 to 64 pixels.
void TestTheme::scrollBars() {
    const Theme& dos = Theme::dos();
    QVERIFY(!dos.ui.scrollBar);
    QCOMPARE(dos.ui.scrollBarColor(), dos.ui.highlight);
    QCOMPARE(dos.ui.scrollBarHandleColor(), dos.ui.background);
    QCOMPARE(dos.ui.scrollBarWidth, 16.0);

    const auto set = Theme::fromJsonc(R"({"base": "dos", "ui": {"scrollBar": "#112233", "scrollBarHandle": "#445566", "scrollBarWidth": 8}})");
    QVERIFY(set);
    QCOMPARE(set->ui.scrollBarColor(), 0x112233u);
    QCOMPARE(set->ui.scrollBarHandleColor(), 0x445566u);
    QCOMPARE(set->ui.scrollBarWidth, 8.0);
    // A theme on top of that one keeps them, even when it changes the colours they came from.
    const auto onTop = Theme::fromJsonc(R"({"ui": {"highlight": "#000001", "background": "#000002"}})", nullptr, &*set);
    QVERIFY(onTop);
    QCOMPARE(onTop->ui.scrollBarColor(), 0x112233u);
    QCOMPARE(onTop->ui.scrollBarWidth, 8.0);
    // Unset, they follow.
    const auto follow = Theme::fromJsonc(R"({"base": "dos", "ui": {"highlight": "#000001", "background": "#000002"}})");
    QVERIFY(follow);
    QCOMPARE(follow->ui.scrollBarColor(), 0x000001u);
    QCOMPARE(follow->ui.scrollBarHandleColor(), 0x000002u);

    QString error;
    QVERIFY(!Theme::fromJsonc(R"({"ui": {"scrollBarWidth": 100}})", &error));
    QVERIFY(error.contains(QLatin1String("scrollBarWidth")));
    QVERIFY(!Theme::fromJsonc(R"({"ui": {"scrollBar": "blue"}})", &error));
}

QTEST_APPLESS_MAIN(TestTheme)
#include "tst_theme.moc"

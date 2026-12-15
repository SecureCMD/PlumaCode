// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// T-13: VS Code and TextMate themes as PlumaCode themes. T-17: with what they include, and out
// of VS Code extensions (.vsix, zip archives).

#include <QHash>
#include <QDir>
#include <QTest>

#include <cmath>

#include "core/Theme.h"
#include "core/ThemeImport.h"
#include "core/Zip.h"
#include "ThemeImportSamples.h"
#include "ZipSamples.h"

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

    // E-30: the white space's colour, transparent in VS Code, as it shows over the editor; and
    // unset, the text faint over the background.
    void whitespace() {
        const QByteArray json = R"({ "type": "dark", "colors": { "editor.background": "#000000",
                                     "editor.foreground": "#FFFFFF", "editorWhitespace.foreground": "#FFFFFF40" } })";
        QString error;
        const auto text = plumacode::themeimport::convert(json, QStringLiteral("Faint"), &error);
        QVERIFY2(text, qPrintable(error));
        const auto theme = Theme::fromJsonc(*text, &error);
        QVERIFY2(theme, qPrintable(error));
        QCOMPARE(theme->editor.whitespaceColor(), plumacode::Rgb(0x404040));
        Theme plain;
        plain.editor.background = 0x000000;
        plain.editor.foreground = 0xFFFFFF;
        QVERIFY(!plain.editor.whitespace);
        QCOMPARE(plain.editor.whitespaceColor(), plumacode::Rgb(0x474747));
    }

    // Editor colours with transparency show as they would over the editor, not opaque.
    void transparentColours() {
        const QByteArray json = R"({ "type": "light", "colors": { "editor.background": "#FFFFFF",
            "editor.lineHighlightBackground": "#00000020", "editor.selectionBackground": "#4C4F6930" } })";
        QString error;
        const auto text = plumacode::themeimport::convert(json, QStringLiteral("Glass"), &error);
        QVERIFY2(text, qPrintable(error));
        const auto theme = Theme::fromJsonc(*text, &error);
        QVERIFY2(theme, qPrintable(error));
        QCOMPARE(theme->editor.currentLine, plumacode::Rgb(0xDFDFDF));
        QCOMPARE(theme->editor.selection, plumacode::Rgb(0xDDDEE3));
    }

    // E-31: the bracket pairs' colours, and the one of a bracket without a pair.
    void brackets() {
        const QByteArray json = R"({ "type": "dark", "colors": { "editor.background": "#000000",
            "editorBracketHighlight.foreground1": "#111111", "editorBracketHighlight.foreground2": "#222222",
            "editorBracketHighlight.unexpectedBracket.foreground": "#FF0000" } })";
        QString error;
        const auto text = plumacode::themeimport::convert(json, QStringLiteral("Pairs"), &error);
        QVERIFY2(text, qPrintable(error));
        const auto theme = Theme::fromJsonc(*text, &error);
        QVERIFY2(theme, qPrintable(error + QString::fromUtf8(*text)));
        QCOMPARE(theme->editor.bracketColors(true), (std::vector<plumacode::Rgb>{0x111111, 0x222222}));
        QCOMPARE(theme->editor.unmatchedBracketColor(), plumacode::Rgb(0xFF0000));
        // Unset: VS Code's.
        QCOMPARE(Theme().editor.bracketColors(true).front(), plumacode::Rgb(0xFFD700));
        QVERIFY(!Theme::fromJsonc(R"({ "editor": { "brackets": ["#12"] } })", &error));
    }

    // TM-04: the terminal's colours, from VS Code's; what is not given, the editor's and the
    // default ANSI colours.
    void terminalColours() {
        const QByteArray json = R"({ "type": "dark", "colors": { "editor.background": "#101010",
            "editor.foreground": "#EEEEEE", "terminal.foreground": "#C0C0C0", "terminal.ansiRed": "#FF0001",
            "terminal.ansiBrightCyan": "#00FFFE", "terminal.selectionBackground": "#FFFFFF80" } })";
        QString error;
        const auto text = plumacode::themeimport::convert(json, QStringLiteral("Shell"), &error);
        QVERIFY2(text, qPrintable(error));
        const auto theme = Theme::fromJsonc(*text, &error);
        QVERIFY2(theme, qPrintable(error + QString::fromUtf8(*text)));
        QCOMPARE(theme->terminalForeground(), plumacode::Rgb(0xC0C0C0));
        QCOMPARE(theme->terminalBackground(), plumacode::Rgb(0x101010));  // the editor's
        QCOMPARE(theme->terminalSelection(), plumacode::Rgb(0x888888));   // over the background
        QCOMPARE(theme->terminalAnsi()[1], plumacode::Rgb(0xFF0001));
        QCOMPARE(theme->terminalAnsi()[14], plumacode::Rgb(0x00FFFE));
        QCOMPARE(theme->terminalAnsi()[2], Theme::defaultAnsi(true)[2]);
        // The DOS theme: the prompt's grey on black, the VGA colours.
        QCOMPARE(Theme::dos().terminalBackground(), plumacode::Rgb(0x000000));
        QCOMPARE(Theme::dos().terminalAnsi()[3], plumacode::Rgb(0xAA5500));
        QVERIFY(!Theme::fromJsonc(R"({ "terminal": { "red": "red" } })", &error));
        QVERIFY(error.contains(QLatin1String("red")));
    }

    // T-20: every theme that comes with PlumaCode loads, with its name and kind; and its
    // resource is listed (a file left out of the list, or a name wrong, fails here).
    void bundledThemes() {
        QStringList ids;
        for (const Theme::Bundled& b : Theme::bundledThemes()) {
            const std::optional<Theme> theme = Theme::bundled(b.id);
            QVERIFY2(theme, qPrintable(b.id));
            QCOMPARE(theme->name, b.name);
            QCOMPARE(theme->dark, b.dark);
            QVERIFY2(theme->editor.background != theme->editor.foreground, qPrintable(b.id));
            // Every text of the window reads on its background: a colour the theme does not give is
            // not the DOS theme's (black on Monokai's dark panels).
            auto lum = [](plumacode::Rgb c) {
                return (0.299 * ((c >> 16) & 0xFF) + 0.587 * ((c >> 8) & 0xFF) + 0.114 * (c & 0xFF)) / 255.0;
            };
            const Theme::Ui& u = theme->ui;
            const std::pair<const char*, std::pair<plumacode::Rgb, plumacode::Rgb>> pairs[] = {
                {"text", {u.text, u.background}},          {"panelText", {u.panelText, u.panel}},
                {"fieldText", {u.fieldText, u.field}},     {"menuText", {u.menuText, u.menu}},
                {"statusBarText", {u.statusBarText, u.statusBar}}, {"activeTabText", {u.activeTabText, u.activeTab}},
            };
            for (const auto& [name, colours] : pairs)
                QVERIFY2(std::abs(lum(colours.first) - lum(colours.second)) >= 0.3,
                         qPrintable(b.id + u' ' + QString::fromLatin1(name)));
            ids << b.id + QStringLiteral(".jsonc");
        }
        QStringList files = QDir(QStringLiteral(":/themes/bundled")).entryList(QDir::Files);
        files.sort();
        ids.sort();
        QCOMPARE(files, ids);
        QVERIFY(Theme::findBundled(QStringLiteral("Tokyo Night")));
        QCOMPARE(Theme::findBundled(QStringLiteral("DRACULA"))->id, QStringLiteral("dracula"));
        QVERIFY(!Theme::findBundled(QStringLiteral("themes/dracula.jsonc")));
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

    // T-17: "include" (a theme it goes on top of) and "tokenColors" in another file, as VS Code
    // reads them: its own colours and rules first.
    void includes() {
        const QHash<QString, QByteArray> files{
            {QStringLiteral("themes/base.json"), kIncludedBase},
            {QStringLiteral("themes/rules.tmTheme"), kIncludedRules},
            {QStringLiteral("themes/loop.json"), kIncludeLoop},
        };
        const plumacode::themeimport::Loader load = [&files](const QString& path) -> std::optional<QByteArray> {
            if (files.contains(path)) return files.value(path);
            return std::nullopt;
        };
        // Its colours over the base's, its rules first; the base's type.
        const QByteArray own = kIncluding;
        QString error;
        auto text = plumacode::themeimport::convert(own, QStringLiteral("Mine"), &error, QStringLiteral("themes/mine.json"), load);
        QVERIFY2(text, qPrintable(error));
        auto theme = Theme::fromJsonc(*text, &error);
        QVERIFY2(theme, qPrintable(error));
        QVERIFY(theme->dark);
        QCOMPARE(theme->editor.background, plumacode::Rgb(0x202020));
        QCOMPARE(theme->editor.foreground, plumacode::Rgb(0xEEEEEE));
        QCOMPARE(theme->style(Token::Comment).color, plumacode::Rgb(0xAAAAAA));
        QCOMPARE(theme->style(Token::String).color, plumacode::Rgb(0x222222));
        // The rules in a TextMate file.
        text = plumacode::themeimport::convert(kRulesElsewhere, {}, &error,
                                               QStringLiteral("themes/x.json"), load);
        QVERIFY2(text, qPrintable(error));
        theme = Theme::fromJsonc(*text, &error);
        QCOMPARE(theme->style(Token::Number).color, plumacode::Rgb(0x333333));
        // Missing, or including itself: said, not imported halfway.
        QVERIFY(!plumacode::themeimport::convert(kIncludeMissing, {}, &error, QStringLiteral("themes/x.json"), load));
        QVERIFY2(error.contains(QStringLiteral("gone.json")), qPrintable(error));
        QVERIFY(!plumacode::themeimport::convert(files.value(QStringLiteral("themes/loop.json")), {}, &error, QStringLiteral("themes/loop.json"), load));
        QVERIFY(!error.isEmpty());
        QCOMPARE(plumacode::themeimport::resolvePath(QStringLiteral("extension/themes/a.json"), QStringLiteral("../b/./c.json")),
                 QStringLiteral("extension/b/c.json"));
        QCOMPARE(plumacode::themeimport::resolvePath(QString(), QStringLiteral("./c.json")), QStringLiteral("c.json"));
    }

    void extensionThemes() {
        const auto themes = plumacode::themeimport::extensionThemes(kExtensionPackage, QStringLiteral("extension"));
        QCOMPARE(themes.size(), 2);
        QCOMPARE(themes[0].label, QStringLiteral("Night"));
        QCOMPARE(themes[0].path, QStringLiteral("extension/themes/night.json"));
        QCOMPARE(themes[1].label, QStringLiteral("Day"));
        QCOMPARE(themes[1].path, QStringLiteral("extension/themes/day.json"));
        QVERIFY(plumacode::themeimport::extensionThemes("not json", {}).isEmpty());
    }

    void zipArchives() {
        const QByteArray big(100000, 'x');
        const QByteArray zip = zipsample::make({{QStringLiteral("extension/package.json"), "{}", false},
                                                {QStringLiteral("extension/themes/a.json"), big},
                                                {QStringLiteral("extension/images/"), {}, false},
                                                {QStringLiteral("extension/icon.png"), "PNG"}},
                                               "a comment");
        QString error;
        auto files = plumacode::zip::read(zip, {}, &error);
        QVERIFY2(files, qPrintable(error));
        QCOMPARE(files->size(), 3);
        QCOMPARE(files->value(QStringLiteral("extension/package.json")), QByteArray("{}"));
        QCOMPARE(files->value(QStringLiteral("extension/themes/a.json")), big);
        // Only those wanted.
        files = plumacode::zip::read(zip, [](const QString& name) { return name.endsWith(QLatin1String(".json")); });
        QCOMPARE(files->size(), 2);
        // Not a zip, or cut short.
        QVERIFY(!plumacode::zip::read("hello", {}, &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(!plumacode::zip::read(QByteArray(zip).remove(40, 200), {}, &error));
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

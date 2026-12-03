// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Settings (C-01): defaults and the user's file, validation one key at a time, changes applied
// while the editor runs; theme (U-03), font and zoom (U-04).

#include <QAbstractButton>
#include <QAction>
#include <QDir>
#include <QFile>
#include <QFontDatabase>
#include <QJsonObject>
#include <QMenuBar>
#include <QSignalSpy>
#include <QStyle>
#include <QStyleHints>
#include <QTabBar>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>

#include <Scintilla.h>

#include "app/SettingsStore.h"
#include "core/Jsonc.h"
#include "core/Settings.h"
#include "search/FileIndexer.h"
#include "editor/EditorView.h"
#include "editor/PixelFonts.h"
#include "ui/DocumentTab.h"
#include "ui/InfoBar.h"
#include "ui/MainWindow.h"

using plumacode::Settings;

namespace {

bool writeFile(const QString& path, const QByteArray& bytes) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
}

std::optional<Settings> parse(const QByteArray& jsonc, QStringList* problems = nullptr) {
    QStringList ignored;
    return Settings::fromJsonc(jsonc, Settings::defaults(), problems ? problems : &ignored);
}

QAction* menuAction(QMainWindow* w, const QString& action) {
    for (QAction* m : w->menuBar()->actions()) {
        if (!m->menu()) continue;
        for (QAction* a : m->menu()->actions())
            if (a->text().remove(u'&') == action) return a;
    }
    return nullptr;
}

// Background colour of the editor, as 0xRRGGBB.
quint32 background(const EditorView* e) {
    const auto bgr = quint32(e->send(SCI_STYLEGETBACK, STYLE_DEFAULT));
    return ((bgr & 0xFF) << 16) | (bgr & 0xFF00) | ((bgr >> 16) & 0xFF);
}

double fontSize(const EditorView* e) {
    return double(e->send(SCI_STYLEGETSIZEFRACTIONAL, STYLE_DEFAULT)) / SC_FONT_SIZE_MULTIPLIER;
}

QByteArray fontFamily(const EditorView* e) {
    QByteArray name(256, '\0');
    const auto length = e->send(SCI_STYLEGETFONT, STYLE_DEFAULT, reinterpret_cast<sptr_t>(name.data()));
    name.truncate(length);
    return name;
}

// A window whose prompts are answered by the test: a dialog would block it.
class Window : public MainWindow {
public:
    QStringList errors;

protected:
    Answer askToSave(DocumentTab*) override {
        errors << QStringLiteral("asked to save");
        return Answer::Discard;
    }
    bool askSaveAsUtf8(DocumentTab*, const QString& reason) override {
        errors << reason;
        return false;
    }
    QString askSavePath(DocumentTab*) override { return {}; }
    void showError(const QString& title, const QString& text) override { errors << title + QStringLiteral(": ") + text; }
};

}  // namespace

class TestSettings : public QObject {
    Q_OBJECT

private slots:
    void init() {
        QVERIFY(dir_.isValid());
        path_ = dir_.filePath(QStringLiteral("config/settings.jsonc"));
        QFile::remove(path_);
        SettingsStore::setUserPathForTesting(path_);
        QGuiApplication::styleHints()->unsetColorScheme();
    }

    void defaultsParse() {
        QStringList problems;
        const auto parsed = Settings::fromJsonc(Settings::defaultsJsonc(), Settings{}, &problems);
        QVERIFY(parsed);
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join(u'\n')));
        const Settings& d = Settings::defaults();
        QCOMPARE(d.theme, Settings::ThemeChoice::Dos);
        QCOMPARE(d.fontFamily, QStringLiteral("Px437 IBM VGA 8x16"));
        QCOMPARE(d.fontSize, 13.0);
        QCOMPARE(d.tabSize, 4);
        QVERIFY(d.indentUsingSpaces);
        QVERIFY(d.detectIndentation);
        QVERIFY(!d.markdown.sourceByDefault);
        QVERIFY(!d.markdown.remoteImagesAlways);
    }

    // F-10: macOS's font smoothing, off by default (thin letters, as in VS Code).
    void fontSmoothing() {
        QVERIFY(!Settings::defaults().fontSmoothing);
        const auto on = parse(R"({"fontSmoothing": true})");
        QVERIFY(on && on->fontSmoothing);
        QStringList problems;
        const auto wrong = parse(R"({"fontSmoothing": "yes"})", &problems);
        QVERIFY(wrong && !wrong->fontSmoothing);
        QCOMPARE(problems.size(), 1);
    }

    // E-30: "renderWhitespace", and View → Show Whitespace for the window.
    void renderWhitespace() {
        QCOMPARE(Settings::defaults().renderWhitespace, Settings::Whitespace::None);
        const auto leading = parse(R"({"renderWhitespace": "leading"})");
        QVERIFY(leading);
        QCOMPARE(leading->renderWhitespace, Settings::Whitespace::Leading);

        MainWindow w;
        DocumentTab* tab = w.currentDocument();
        QVERIFY(tab);
        QCOMPARE(tab->editor()->send(SCI_GETVIEWWS), sptr_t(SCWS_INVISIBLE));
        QCOMPARE(tab->editor()->send(SCI_GETTABDRAWMODE), sptr_t(SCTD_STRIKEOUT));
        QAction* toggle = w.commands().action(QStringLiteral("toggle_whitespace"));
        QVERIFY(toggle && toggle->isCheckable() && !toggle->isChecked());
        toggle->trigger();
        QVERIFY(toggle->isChecked());
        QCOMPARE(tab->editor()->send(SCI_GETVIEWWS), sptr_t(SCWS_VISIBLEALWAYS));
        // A document opened afterwards shows them too.
        DocumentTab* other = w.newDocument();
        QCOMPARE(other->editor()->send(SCI_GETVIEWWS), sptr_t(SCWS_VISIBLEALWAYS));
        toggle->trigger();
        QCOMPARE(tab->editor()->send(SCI_GETVIEWWS), sptr_t(SCWS_INVISIBLE));
    }

    // C-06: every setting PlumaCode reads is in the default settings, and nothing else is.
    void everySettingIsDocumented() {
        const QJsonObject defaults = plumacode::parseJsonc(Settings::defaultsJsonc()).object();
        QStringList documented;
        for (auto it = defaults.begin(); it != defaults.end(); ++it) {
            documented << it.key();
            if (it.value().isObject())
                for (const QString& key : it.value().toObject().keys()) documented << it.key() + u'.' + key;
        }
        QStringList known = Settings::knownKeys();
        known.sort();
        documented.sort();
        QCOMPARE(known, documented);
    }

    // C-06: the editor's look.
    void displaySettings() {
        const Settings::Display d = Settings::defaults().display;
        QVERIFY(d.lineNumbers && d.renderLineHighlight && d.indentGuides && d.folding && d.matchBrackets && d.colorDecorators);
        QVERIFY(d.scrollBeyondLastLine && d.rulers.isEmpty() && d.cursorBlinking);
        QStringList problems;
        const auto s = parse(R"({"lineNumbers": false, "rulers": [80, 120], "cursorStyle": "block", "cursorWidth": 2,
                                 "scrollBeyondLastLine": false, "indentGuides": false})", &problems);
        QVERIFY2(s && problems.isEmpty(), qPrintable(problems.join(u'\n')));
        QVERIFY(!s->display.lineNumbers && !s->display.indentGuides && !s->display.scrollBeyondLastLine);
        QCOMPARE(s->display.rulers, (QList<int>{80, 120}));
        QCOMPARE(s->display.cursorStyle, Settings::Display::Cursor::Block);
        parse(R"({"rulers": [0, "x"]})", &problems);
        QCOMPARE(problems.size(), 1);

        MainWindow w;
        EditorView* e = w.currentDocument()->editor();
        QVERIFY(e->send(SCI_GETMARGINWIDTHN, 0) > 0);
        QCOMPARE(e->send(SCI_GETINDENTATIONGUIDES), sptr_t(SC_IV_LOOKBOTH));
        QVERIFY(writeFile(path_, R"({"lineNumbers": false, "indentGuides": false, "folding": false, "rulers": [80],
                                     "cursorStyle": "block", "cursorBlinking": false, "scrollBeyondLastLine": false,
                                     "renderLineHighlight": false})"));
        w.settings()->reload();
        QCOMPARE(e->send(SCI_GETMARGINWIDTHN, 0), sptr_t(0));
        QCOMPARE(e->send(SCI_GETMARGINWIDTHN, 2), sptr_t(0));
        QCOMPARE(e->send(SCI_GETINDENTATIONGUIDES), sptr_t(SC_IV_NONE));
        QCOMPARE(e->send(SCI_GETEDGEMODE), sptr_t(EDGE_MULTILINE));
        QCOMPARE(e->send(SCI_GETCARETSTYLE) & CARETSTYLE_INS_MASK, sptr_t(CARETSTYLE_BLOCK));
        QCOMPARE(e->send(SCI_GETCARETPERIOD), sptr_t(0));
        QCOMPARE(e->send(SCI_GETENDATLASTLINE), sptr_t(1));
        QCOMPARE(e->send(SCI_GETCARETLINEVISIBLE), sptr_t(0));
    }

    void grabThemes() {  // TEMPORARY
        if (!qEnvironmentVariableIsSet("GRABDIR")) QSKIP("no");
        const QString file = QDir::temp().filePath(QStringLiteral("sample.cpp"));
        QVERIFY(writeFile(file, "// A sample\n#include <vector>\n\nint sum(const std::vector<int>& v) {\n    int total = 0;  /* running */\n    for (int x : v) {\n        if (x > 0) total += x * 2;\n    }\n    return total + std::string(\"done\").size();\n}\n"));
        MainWindow w;
        QVERIFY(w.openFile(file));
        w.resize(760, 300);
        w.show();
        for (const QString id : qEnvironmentVariable("GRABTHEMES").split(u',')) {
            w.settings()->setValue({QStringLiteral("theme")}, id);
            QTest::qWait(500);
            w.grab().save(qEnvironmentVariable("GRABDIR") + u'/' + id + QStringLiteral(".png"));
        }
    }

    // MB-01, MB-03: the menu bar's items; an unknown one is reported and left out.
    void menuBarItems() {
        QCOMPARE(Settings::defaults().menuBarItems, QStringList{QStringLiteral("clock")});  // on by default
        QVERIFY(Settings::defaults().clockFormat.isEmpty());
        QStringList problems;
        const auto s = parse(R"({"menuBarItems": ["clock", "weather", "clock"], "clockFormat": "HH:mm"})", &problems);
        QVERIFY(s);
        QCOMPARE(s->menuBarItems, QStringList{QStringLiteral("clock")});
        QCOMPARE(s->clockFormat, QStringLiteral("HH:mm"));
        QCOMPARE(problems.size(), 1);
        QVERIFY2(problems.first().contains(QLatin1String("weather")), qPrintable(problems.first()));
        // An empty list turns the clock off.
        const auto none = parse(R"({"menuBarItems": []})", &problems);
        QVERIFY(none && none->menuBarItems.isEmpty());
    }

    void userValuesOverrideTheDefaults() {
        QStringList problems;
        const auto s = parse(R"({
            // comments and trailing commas are fine
            "theme": "dark",
            "fontFamily": "Menlo",
            "fontSize": 15.5,
            "tabSize": 2,
            "indentUsingSpaces": false,
            "markdown": { "defaultMode": "source", "remoteImages": "always", "maxWidth": 900, },
        })", &problems);
        QVERIFY(s);
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join(u'\n')));
        QCOMPARE(s->theme, Settings::ThemeChoice::Dark);
        QCOMPARE(s->fontFamily, QStringLiteral("Menlo"));
        QCOMPARE(s->fontSize, 15.5);
        QCOMPARE(s->tabSize, 2);
        QVERIFY(!s->indentUsingSpaces);
        QVERIFY(s->detectIndentation);  // not in the file: the default
        QVERIFY(s->markdown.sourceByDefault);
        QVERIFY(s->markdown.remoteImagesAlways);
        QCOMPARE(s->markdown.maxWidth, 900.0);
    }

    void wrongValuesAreReportedOneByOne_data() {
        QTest::addColumn<QByteArray>("jsonc");
        QTest::addColumn<QString>("problem");
        QTest::newRow("size type") << QByteArray(R"({"fontSize": "big"})") << "\"fontSize\" must be a number from 6 to 72";
        QTest::newRow("size range") << QByteArray(R"({"fontSize": 200})") << "\"fontSize\" must be a number from 6 to 72";
        QTest::newRow("attachments") << QByteArray(R"({"markdown": {"attachmentsFolder": " "}})")
                                     << "\"markdown.attachmentsFolder\" must name a folder";
        QTest::newRow("tab size") << QByteArray(R"({"tabSize": 2.5})") << "\"tabSize\" must be a whole number from 1 to 16";
        QTest::newRow("bool") << QByteArray(R"({"indentUsingSpaces": "yes"})") << "\"indentUsingSpaces\" must be true or false";
        QTest::newRow("theme") << QByteArray(R"({"theme": 3})") << "\"theme\" must be \"dos\", \"system\", \"light\", \"dark\", a theme that comes with PlumaCode (\"dracula\"…) or the path to a theme file";
        QTest::newRow("typo") << QByteArray(R"({"fontsize": 14})") << "\"fontsize\" is not a setting";
        QTest::newRow("choice") << QByteArray(R"({"markdown": {"defaultMode": "wysiwyg"}})")
                                << "\"markdown.defaultMode\" must be \"preview\" or \"source\"";
        QTest::newRow("nested typo") << QByteArray(R"({"markdown": {"maxwidth": 800}})") << "\"markdown.maxwidth\" is not a setting";
        QTest::newRow("nested type") << QByteArray(R"({"markdown": true})") << "\"markdown\" must be an object { … }";
        QTest::newRow("list type") << QByteArray(R"({"fileExcludePatterns": "*.o"})")
                                   << "\"fileExcludePatterns\" must be a list of strings [\"…\", …]";
        QTest::newRow("list item") << QByteArray(R"({"folderExcludePatterns": [".git", 3]})")
                                   << "\"folderExcludePatterns\" must be a list of strings [\"…\", …]";
        QTest::newRow("zero or range") << QByteArray(R"({"markdown": {"maxWidth": 50}})")
                                       << "\"markdown.maxWidth\" must be 0 or a number from 200 to 10000";
    }

    // The side bar's and the index's defaults are the settings' defaults.
    void excludePatternDefaults() {
        const plumacode::FolderFilter filter = plumacode::FolderFilter::defaults();
        QCOMPARE(Settings::defaults().folderExcludePatterns, filter.folderExcludes);
        QCOMPARE(Settings::defaults().fileExcludePatterns, filter.fileExcludes);
        const auto s = parse(R"({"fileExcludePatterns": [], "folderExcludePatterns": ["build", "out/tmp"]})");
        QVERIFY(s);
        QVERIFY(s->fileExcludePatterns.isEmpty());
        QCOMPARE(s->folderExcludePatterns, (QStringList{QStringLiteral("build"), QStringLiteral("out/tmp")}));
    }

    void wrongValuesAreReportedOneByOne() {
        QFETCH(QByteArray, jsonc);
        QFETCH(QString, problem);
        QStringList problems;
        // A good value next to the wrong one still applies.
        QByteArray withGood = jsonc;
        withGood.insert(1, "\"tabSize\": 3, ");
        if (jsonc.contains("tabSize")) withGood = jsonc;
        const auto s = parse(withGood, &problems);
        QVERIFY(s);
        QCOMPARE(problems, QStringList{problem});
        if (!jsonc.contains("tabSize")) QCOMPARE(s->tabSize, 3);
        // The wrong one keeps its default.
        QCOMPARE(s->fontSize, 13.0);
        QCOMPARE(s->theme, Settings::ThemeChoice::Dos);
        QVERIFY(!s->markdown.sourceByDefault);
    }

    void syntaxErrorsSayWhere() {
        QStringList problems;
        QVERIFY(!parse("{\n  \"fontSize\": 14\n  \"tabSize\": 2\n}", &problems));
        QCOMPARE(problems.size(), 1);
        QVERIFY2(problems.first().contains(QStringLiteral("line 3")), qPrintable(problems.first()));
        problems.clear();
        QVERIFY(!parse("[1, 2]", &problems));
        QVERIFY(!problems.isEmpty());
    }

    void themeFiles() {
        QTemporaryDir dir;
        QVERIFY(writeFile(dir.filePath(QStringLiteral("themes/mine.jsonc")),
                          R"({ "dark": true, "editor": { "background": "#102030" } })"));
        Settings s = *parse(R"({"theme": "themes/mine.jsonc", "markdown": {"maxWidth": 640}})");
        QCOMPARE(s.theme, Settings::ThemeChoice::File);
        QStringList problems;
        const plumacode::Theme theme = s.resolveTheme(false, dir.path(), &problems);
        QVERIFY(problems.isEmpty());
        QCOMPARE(theme.editor.background, 0x102030u);
        // What the file leaves out comes from the built-in dark theme.
        QCOMPARE(theme.editor.foreground, plumacode::Theme::builtin(true).editor.foreground);
        QCOMPARE(theme.markdown.maxWidth, 640.0);  // the setting wins over the theme

        // T-20: a theme that comes with PlumaCode, by id or name.
        s = *parse(R"({"theme": "Tokyo Night"})");
        QCOMPARE(s.theme, Settings::ThemeChoice::Bundled);
        QCOMPARE(s.themeFile, QStringLiteral("tokyo-night"));
        QCOMPARE(s.resolveTheme(false, dir.path(), &problems).name, QStringLiteral("Tokyo Night"));
        QVERIFY(problems.isEmpty());

        s = *parse(R"({"theme": "missing.jsonc"})");
        const plumacode::Theme fallback = s.resolveTheme(true, dir.path(), &problems);
        QCOMPARE(problems.size(), 1);
        QVERIFY(problems.first().startsWith(QStringLiteral("\"theme\": cannot use")));
        QCOMPARE(fallback.editor.background, plumacode::Theme::builtin(true).editor.background);
    }

    void storeWithoutAFile() {
        SettingsStore store(path_);
        QCOMPARE(store.settings(), Settings::defaults());
        QVERIFY(store.problems().isEmpty());
        QVERIFY(!QFile::exists(path_));  // reading never creates it
    }

    // C-05: as VS Code's, the user's file starts with nothing set; the defaults are in a file of
    // their own, to copy from.
    void userTemplateStartsEmpty() {
        SettingsStore store(path_);
        QVERIFY(store.ensureFile());
        QFile f(path_);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray content = f.readAll();
        QString error;
        const QJsonDocument doc = plumacode::parseJsonc(content, &error);
        QVERIFY2(doc.isObject(), qPrintable(error));
        QVERIFY(doc.object().isEmpty());
        QVERIFY(content.contains("default settings"));
        store.reload();
        QVERIFY(store.problems().isEmpty());
        QCOMPARE(store.settings(), Settings::defaults());

        QVERIFY(store.ensureDefaultsFile());
        QFile d(store.defaultsPath());
        QVERIFY(d.open(QIODevice::ReadOnly));
        const QByteArray defaults = d.readAll();
        QVERIFY(defaults.startsWith("// PlumaCode's default settings. This file is read-only"));
        QVERIFY(defaults.contains("\n    \"fontSize\": 13,"));
        QVERIFY(!defaults.contains('\r'));
        QStringList problems;
        QCOMPARE(Settings::fromJsonc(defaults, Settings{}, &problems), Settings::defaults());
        QVERIFY(problems.isEmpty());
        // Written again only when PlumaCode's defaults are not those.
        d.close();
        QVERIFY(writeFile(store.defaultsPath(), "{}"));
        QVERIFY(store.ensureDefaultsFile());
        QVERIFY(d.open(QIODevice::ReadOnly));
        QCOMPARE(d.readAll(), defaults);
    }

    // C-05: a setting changed but left commented out does not apply: it is found, to be told.
    void commentedOutSettings() {
        const QByteArray jsonc =
            "// \"theme\": \"light\" in the header is prose\n"     // 1: before the object
            "{\n"                                                  // 2
            "    // \"theme\": \"dark\",\n"                        // 3: changed
            "    // \"language\": \"system\",\n"                   // 4: the default
            "    // \"dos\": the colours of a DOS text screen\n"   // 5: prose
            "    \"fontSize\": 14,\n"                              // 6
            "    // \"fontSize\": 20,\n"                           // 7: set above: a note
            "    // \"markdown\": {\n"                             // 8
            "    //     \"fontSize\": 16,\n"                       // 9: changed, in an object commented out
            "    //     \"defaultMode\": \"preview\",\n"           // 10: the default
            "    // },\n"                                          // 11
            "    \"markdown\": {\n"                                // 12
            "        // \"maxWidth\": 900,\n"                      // 13: changed, in the file's object
            "    },\n"                                             // 14
            "    // \"notASetting\": 3,\n"                         // 15
            "    // \"tabSize\": \"wide\",\n"                      // 16: not a value it takes
            "    // \"tabSize\": 4\n"                              // 17: the default
            "}\n";
        QStringList problems;
        const std::optional<Settings> effective = Settings::fromJsonc(jsonc, Settings::defaults(), &problems);
        QVERIFY(effective);
        QVERIFY(problems.isEmpty());
        const QList<Settings::Commented> found = Settings::commentedOut(jsonc, *effective);
        QStringList got;
        for (const Settings::Commented& c : found)
            got << QStringLiteral("%1 %2 %3 %4").arg(c.line).arg(c.key, c.value).arg(c.nested ? "nested" : "");
        QCOMPARE(got, (QStringList{QStringLiteral("3 theme \"dark\" "), QStringLiteral("9 markdown.fontSize 16 nested"),
                                   QStringLiteral("13 markdown.maxWidth 900 ")}));
        // The old template, untouched: nothing to tell.
        QCOMPARE(Settings::commentedOut("{\n    // \"theme\": \"dos\",\n    // \"fontSize\": 13,\n}\n", Settings::defaults()).size(), 0);
        QCOMPARE(Settings::commentedOut("{ broken", Settings::defaults()).size(), 0);
    }

    // MD-07 "always" and other choices made in the app are written into the file, which keeps
    // its comments and the rest of its text.
    void oneValueIsSetKeepingTheText() {
        using plumacode::setJsoncValue;
        const QStringList path{QStringLiteral("markdown"), QStringLiteral("remoteImages")};
        // Already there: only its value changes, the comment beside it stays.
        const QByteArray there = "{\n  // a comment\n  \"markdown\": {\"remoteImages\": \"ask\", /* why */ \"fontSize\": 14},\n}\n";
        QCOMPARE(*setJsoncValue(there, path, QStringLiteral("always")),
                 QByteArray("{\n  // a comment\n  \"markdown\": {\"remoteImages\": \"always\", /* why */ \"fontSize\": 14},\n}\n"));
        // Commented out does not count: it is added, in the object that is there.
        const QByteArray commented = "{\n    \"markdown\": {\n        // \"remoteImages\": \"ask\",\n    },\n}\n";
        QCOMPARE(*setJsoncValue(commented, path, QStringLiteral("always")),
                 QByteArray("{\n    \"markdown\": {\n        \"remoteImages\": \"always\",\n        // \"remoteImages\": \"ask\",\n    },\n}\n"));
        // No object for it: made, with the indentation of the file.
        QCOMPARE(*setJsoncValue("{\n}\n", path, QStringLiteral("always")),
                 QByteArray("{\n    \"markdown\": {\n        \"remoteImages\": \"always\",\n    },\n}\n"));
        QCOMPARE(*setJsoncValue("{}", {QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")}, 3),
                 QByteArray("{\n    \"a\": {\n        \"b\": {\n            \"c\": 3,\n        },\n    },}"));
        // Strings that look like JSON and comments that look like members are not members.
        const QByteArray tricky = "{\"x\": \"} \\\" {\", /* \"markdown\": {} */ \"y\": [1, {\"markdown\": 2}]}";
        const QByteArray set = *setJsoncValue(tricky, path, true);
        QCOMPARE(plumacode::parseJsonc(set).object().value(QStringLiteral("markdown")).toObject().value(QStringLiteral("remoteImages")), QJsonValue(true));
        QVERIFY(set.contains("\"x\": \"} \\\" {\""));
        // A broken file, or a path through something that is not an object, is left alone.
        QVERIFY(!setJsoncValue("{\"markdown\": ", path, 1));
        QVERIFY(!setJsoncValue("{\"markdown\": 5}", path, 1));
        QVERIFY(!setJsoncValue("[]", path, 1));
    }

    void theStoreSetsAValue() {
        SettingsStore store(path_);
        QSignalSpy changed(&store, &SettingsStore::changed);
        QVERIFY(store.setValue({QStringLiteral("markdown"), QStringLiteral("remoteImages")}, QStringLiteral("always")));
        QVERIFY(store.settings().markdown.remoteImagesAlways);
        QVERIFY(changed.count() >= 1);
        QFile f(path_);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray content = f.readAll();
        QVERIFY(content.contains("\"remoteImages\": \"always\""));
        QVERIFY(content.contains("default settings"));  // the template, still explained
        QVERIFY(store.problems().isEmpty());
        // A broken file is not touched.
        QVERIFY(writeFile(path_, R"({"fontSize": 21,)"));
        QString error;
        QVERIFY(!store.setValue({QStringLiteral("fontSize")}, 12, &error));
        QVERIFY(!error.isEmpty());
    }

    void storeFollowsTheFile() {
        SettingsStore store(path_);
        QSignalSpy changed(&store, &SettingsStore::changed);
        QVERIFY(writeFile(path_, R"({"fontSize": 20})"));  // created after the store
        QTRY_COMPARE_WITH_TIMEOUT(store.settings().fontSize, 20.0, 5000);
        QVERIFY(changed.count() >= 1);
        // A broken file keeps the last good settings and says why.
        QVERIFY(writeFile(path_, R"({"fontSize": 21,)"));
        QTRY_VERIFY_WITH_TIMEOUT(!store.problems().isEmpty(), 5000);
        QCOMPARE(store.settings().fontSize, 20.0);
        QVERIFY(writeFile(path_, R"({"fontSize": 22})"));
        QTRY_COMPARE_WITH_TIMEOUT(store.settings().fontSize, 22.0, 5000);
        QVERIFY(store.problems().isEmpty());
    }

    void windowAppliesTheSettings() {
        QVERIFY(writeFile(path_, R"({"theme": "dark", "fontSize": 17, "fontFamily": "Courier New"})"));
        Window w;
        EditorView* e = w.currentDocument()->editor();
        QCOMPARE(background(e), plumacode::Theme::builtin(true).editor.background);
        QCOMPARE(fontSize(e), 17.0);
        QCOMPARE(fontFamily(e), QByteArray("Courier New"));
        QVERIFY(w.currentDocument()->infoBar()->text().isEmpty());
    }

    void changesApplyWhenTheSettingsTabIsSaved() {
        Window w;
        w.show();
        DocumentTab* other = w.currentDocument();
        const quint32 lightOrSystem = background(other->editor());
        QAction* open = menuAction(&w, QStringLiteral("Settings…"));
        QVERIFY(open);
        QCOMPARE(open->shortcut(), QKeySequence(Qt::CTRL | Qt::Key_Comma));
        open->trigger();
        DocumentTab* tab = w.currentDocument();
        QCOMPARE(tab->path(), QFileInfo(path_).absoluteFilePath());
        QCOMPARE(tab->language().name, QStringLiteral("JSON"));

        // Edited and saved in the editor: applied at once, in every tab.
        tab->editor()->setContent(R"({"theme": "light", "fontSize": 18, "fontFamily": ""})");
        QVERIFY2(w.save(tab), qPrintable(w.errors.join(u'\n')));
        QCOMPARE(fontSize(tab->editor()), 18.0);
        QCOMPARE(background(other->editor()), plumacode::Theme::builtin(false).editor.background);
        Q_UNUSED(lightOrSystem);

        // A mistake: the bar on the settings tab says what is wrong; the rest still applies.
        tab->editor()->setContent(R"({"fontSize": "huge", "tabSize": 2, "fontFamily": ""})");
        QVERIFY2(w.save(tab), qPrintable(w.errors.join(u'\n')));
        QVERIFY2(tab->infoBar()->text().contains(QStringLiteral("\"fontSize\" must be a number")),
                 qPrintable(tab->infoBar()->text()));
        QCOMPARE(fontSize(tab->editor()), 13.0);
        QCOMPARE(w.settings()->settings().tabSize, 2);
        // A broken file keeps what applied.
        tab->editor()->setContent(R"({"fontSize": 15, )");
        QVERIFY2(w.save(tab), qPrintable(w.errors.join(u'\n')));
        QVERIFY(tab->infoBar()->text().contains(QStringLiteral("line")));
        QCOMPARE(w.settings()->settings().tabSize, 2);
        // Fixed: the bar goes away.
        tab->editor()->setContent(R"({"fontSize": 15, "fontFamily": ""})");
        QVERIFY2(w.save(tab), qPrintable(w.errors.join(u'\n')));
        QVERIFY(tab->infoBar()->text().isEmpty());
        QCOMPARE(fontSize(other->editor()), 15.0);
    }

    // C-05: Settings… opens the user's file and, at its right, the defaults, read-only. A
    // setting changed but left commented out is told, and the // can be removed from the bar.
    void settingsOpenBesideTheDefaults() {
        // A file made before, as the old template was: every setting commented out.
        QVERIFY(writeFile(path_, "{\n    // \"tabSize\": 4,\n    // \"wordWrap\": false,\n}\n"));
        Window w;
        w.show();
        QVERIFY(w.currentDocument()->infoBar()->text().isEmpty());
        QAction* open = menuAction(&w, QStringLiteral("Settings…"));
        QVERIFY(open);
        open->trigger();
        DocumentTab* tab = w.currentDocument();
        QCOMPARE(tab->path(), QFileInfo(path_).absoluteFilePath());
        QCOMPARE(w.groupCount(), 2);
        QCOMPARE(w.groupOf(tab), w.group(0));
        auto* defaults = qobject_cast<DocumentTab*>(w.group(1)->currentWidget());
        QVERIFY(defaults);
        QCOMPARE(defaults->path(), QFileInfo(w.settings()->defaultsPath()).absoluteFilePath());
        QVERIFY(defaults->isLocked());
        QVERIFY(defaults->editor()->send(SCI_GETREADONLY));
        QVERIFY(!tab->editor()->send(SCI_GETREADONLY));
        // Again: the same two tabs.
        open->trigger();
        QCOMPARE(w.groupCount(), 2);
        QCOMPARE(w.group(1)->count(), 1);
        QCOMPARE(w.currentDocument(), tab);
        QAction* openDefaults = menuAction(&w, QStringLiteral("Default Settings"));
        QVERIFY(openDefaults);
        openDefaults->trigger();
        QCOMPARE(w.currentDocument(), defaults);

        // The value changed, the // left: it does not apply, and the bar says so.
        tab->editor()->setContent("{\n    // \"theme\": \"dark\",\n    // \"tabSize\": 2,\n    // \"wordWrap\": false,\n}\n");
        QVERIFY2(w.save(tab), qPrintable(w.errors.join(u'\n')));
        QCOMPARE(w.settings()->settings().tabSize, 4);
        InfoBar* bar = tab->infoBar();
        QVERIFY2(bar->text().contains(QStringLiteral("commented out")), qPrintable(bar->text()));
        QVERIFY2(bar->text().contains(QStringLiteral("\"theme\": \"dark\" (line 2), \"tabSize\": 2 (line 3)")), qPrintable(bar->text()));
        QVERIFY(bar->trigger(QStringLiteral("Remove the //")));
        QCOMPARE(tab->editor()->content(), QByteArray("{\n    \"theme\": \"dark\",\n    \"tabSize\": 2,\n    // \"wordWrap\": false,\n}\n"));
        QVERIFY2(w.save(tab), qPrintable(w.errors.join(u'\n')));
        QCOMPARE(w.settings()->settings().tabSize, 2);
        QCOMPARE(w.settings()->settings().theme, Settings::ThemeChoice::Dark);
        QVERIFY(bar->text().isEmpty());
    }

    void problemsAtStartupShowOnTheDocument() {
        QVERIFY(writeFile(path_, R"({"fontSiz": 14})"));
        Window w;
        InfoBar* bar = w.currentDocument()->infoBar();
        QVERIFY2(bar->text().contains(QStringLiteral("\"fontSiz\" is not a setting")), qPrintable(bar->text()));
        QVERIFY(bar->actionTexts().contains(QStringLiteral("Open Settings")));
        QVERIFY(bar->trigger(QStringLiteral("Open Settings")));
        QCOMPARE(w.currentDocument()->path(), QFileInfo(path_).absoluteFilePath());
        // The message moved next to the file.
        QVERIFY(w.currentDocument()->infoBar()->text().contains(QStringLiteral("fontSiz")));
    }

    void externalEditsApplyToo() {
        Window w;
        QVERIFY(writeFile(path_, R"({"fontSize": 19, "fontFamily": ""})"));  // not a pixel font
        QTRY_COMPARE_WITH_TIMEOUT(fontSize(w.currentDocument()->editor()), 19.0, 5000);
    }

    void themeFileIsWatched() {
        const QString theme = QFileInfo(path_).absolutePath() + QStringLiteral("/my-theme.jsonc");
        QVERIFY(writeFile(theme, R"({"editor": {"background": "#ABCDEF"}})"));
        QVERIFY(writeFile(path_, R"({"theme": "my-theme.jsonc"})"));
        Window w;
        EditorView* e = w.currentDocument()->editor();
        QCOMPARE(background(e), 0xABCDEFu);
        QVERIFY(writeFile(theme, R"({"editor": {"background": "#123456"}})"));
        QTRY_COMPARE_WITH_TIMEOUT(background(e), 0x123456u, 5000);
        // A theme that breaks: reported, and the built-in theme is used.
        QVERIFY(writeFile(theme, R"({"editor": {"background": "blue"}})"));
        QTRY_VERIFY_WITH_TIMEOUT(!w.settings()->problems().isEmpty(), 5000);
        QVERIFY(w.currentDocument()->infoBar()->text().contains(QStringLiteral("my-theme.jsonc")));
    }

    void systemThemeIsFollowed() {
        QVERIFY(writeFile(path_, R"({"theme": "system"})"));  // the default is "dos"
        Window w;
        EditorView* e = w.currentDocument()->editor();
        QGuiApplication::styleHints()->setColorScheme(Qt::ColorScheme::Dark);
        if (!QTest::qWaitFor([] { return QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark; }, 2000))
            QSKIP("This platform does not switch colour schemes.");
        QTRY_COMPARE(background(e), plumacode::Theme::builtin(true).editor.background);
        QGuiApplication::styleHints()->setColorScheme(Qt::ColorScheme::Light);
        QTRY_COMPARE(background(e), plumacode::Theme::builtin(false).editor.background);
    }

    void chosenThemeSetsTheWindowAppearance() {
        QVERIFY(writeFile(path_, R"({"theme": "dark"})"));
        Window w;
        if (!QTest::qWaitFor([] { return QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark; }, 2000))
            QSKIP("This platform does not switch colour schemes.");
        QVERIFY(w.theme().dark);
        QVERIFY(writeFile(path_, R"({"theme": "light"})"));
        w.settings()->reload();
        QVERIFY(QTest::qWaitFor([] { return QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Light; }, 2000));
        QVERIFY(!w.theme().dark);
        // "system" gives the choice back to the system.
        QVERIFY(writeFile(path_, R"({"theme": "system"})"));
        w.settings()->reload();
        QCOMPARE(w.theme().dark, QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark);
    }

    // The default theme: the blue editor, and a dark window (its Markdown preview is the dark
    // theme's).
    void dosThemeIsTheDefault() {
        Window w;
        EditorView* e = w.currentDocument()->editor();
        QCOMPARE(w.theme().name, QStringLiteral("DOS"));
        QVERIFY(w.theme().dark);
        QCOMPARE(background(e), quint32(0x0000AA));
        QCOMPARE(w.theme().markdown.colors.background, plumacode::Theme::builtin(true).markdown.colors.background);
        for (const plumacode::TextStyle& style : w.theme().syntax) QVERIFY(!style.bold && !style.italic);
        // The window around the editors too: cyan status bar, pixel font. Other themes leave it
        // to the system.
        QVERIFY(w.theme().ui.styled);
        QVERIFY(w.styleSheet().contains(QStringLiteral("QStatusBar { background: #00aaaa;")));
        QVERIFY(w.styleSheet().contains(QStringLiteral("Px437 IBM VGA 8x16")));
        QVERIFY(QFontDatabase::hasFamily(QStringLiteral("Px437 IBM VGA 8x16")));
        QVERIFY(writeFile(path_, R"({"theme": "dark"})"));
        w.settings()->reload();
        QVERIFY(!w.theme().ui.styled);
        QVERIFY(w.styleSheet().isEmpty());
    }

    void zoomAppliesToEveryDocument() {
        Window w;
        DocumentTab* first = w.currentDocument();
        DocumentTab* second = w.newDocument();
        QAction* in = menuAction(&w, QStringLiteral("Zoom In"));
        QAction* out = menuAction(&w, QStringLiteral("Zoom Out"));
        QAction* reset = menuAction(&w, QStringLiteral("Actual Size"));
        QVERIFY(in && out && reset);
        QVERIFY(in->shortcuts().contains(QKeySequence(QKeySequence::ZoomIn)));
        QVERIFY(in->shortcuts().contains(QKeySequence(Qt::CTRL | Qt::Key_Equal)));
        QCOMPARE(out->shortcut(), QKeySequence(QKeySequence::ZoomOut));
        QCOMPARE(reset->shortcut(), QKeySequence(Qt::CTRL | Qt::Key_0));
        in->trigger();
        in->trigger();
        QCOMPARE(first->editor()->zoom(), 2);
        QCOMPARE(second->editor()->zoom(), 2);
        QCOMPARE(w.newDocument()->editor()->zoom(), 2);  // new tabs too
        out->trigger();
        QCOMPARE(first->editor()->zoom(), 1);
        // Zooming one editor with the wheel zooms all of them.
        second->editor()->send(SCI_SETZOOM, 4);
        QCOMPARE(first->editor()->zoom(), 4);
        reset->trigger();
        QCOMPARE(first->editor()->zoom(), 0);
        QCOMPARE(second->editor()->zoom(), 0);
        // Changing the font size keeps the zoom.
        in->trigger();
        QVERIFY(writeFile(path_, R"({"fontSize": 16, "fontFamily": ""})"));  // not a pixel font
        w.settings()->reload();
        QCOMPARE(fontSize(first->editor()), 16.0);
        QCOMPARE(first->editor()->zoom(), 1);
    }

    // The default font comes with PlumaCode and is drawn sharp: at a whole multiple of its 16 px
    // cell, whatever the size in points, and the zoom moves one multiple at a time.
    void pixelFontsStaySharp() {
        QVERIFY(pixelfonts::families().contains(QStringLiteral("Px437 IBM VGA 8x16")));
        QVERIFY(pixelfonts::families().contains(QStringLiteral("PxPlus IBM BIOS")));
        QCOMPARE(pixelfonts::cellHeight(QStringLiteral("Px437 IBM EGA 8x14")), 14);
        QCOMPARE(pixelfonts::cellHeight(QStringLiteral("Menlo")), 0);
        QCOMPARE(pixelfonts::crispPixelSize(QStringLiteral("Px437 IBM VGA 8x16"), 13, 72), 16);  // macOS
        QCOMPARE(pixelfonts::crispPixelSize(QStringLiteral("Px437 IBM VGA 8x16"), 13, 96), 16);  // 17.3 px
        QCOMPARE(pixelfonts::crispPixelSize(QStringLiteral("Px437 IBM VGA 8x16"), 24, 96), 32);
        QCOMPARE(pixelfonts::crispPixelSize(QStringLiteral("Px437 IBM VGA 8x16"), 13, 72, 1), 32);
        QCOMPARE(pixelfonts::crispPixelSize(QStringLiteral("Px437 IBM VGA 8x16"), 13, 72, -3), 16);
        QCOMPARE(pixelfonts::crispPixelSize(QStringLiteral("Px437 IBM BIOS"), 13, 72), 16);  // 2 x 8
        for (const QString& family : pixelfonts::families()) {
            QVERIFY2(pixelfonts::ensureLoaded(family), qPrintable(family));
            QVERIFY2(QFontDatabase::hasFamily(family), qPrintable(family));
        }

        Window w;
        EditorView* e = w.currentDocument()->editor();
        QCOMPARE(fontFamily(e), QByteArray("Px437 IBM VGA 8x16"));
        const double dpi = e->logicalDpiY();
        const auto pixels = [&] { return (fontSize(e) + e->zoom()) * dpi / 72.0; };
        QCOMPARE(qRound(pixels()), 16);
        w.setZoom(1);
        QCOMPARE(qRound(pixels()), 32);
        w.setZoom(-2);
        QCOMPARE(qRound(pixels()), 16);
        w.setZoom(0);
    }

    void wordWrapForTheWindow() {
        // E-08: off by default; View > Word Wrap (Alt+Z) turns it on for every document of the
        // window, new ones too, without changing the text.
        Window w;
        DocumentTab* first = w.currentDocument();
        DocumentTab* second = w.newDocument();
        QAction* wrap = menuAction(&w, QStringLiteral("Word Wrap"));
        QVERIFY(wrap);
        QVERIFY(wrap->isCheckable());
        QVERIFY(!wrap->isChecked());
        QCOMPARE(wrap->shortcut(), QKeySequence(Qt::ALT | Qt::Key_Z));
        QVERIFY(!first->wordWrap());

        w.resize(500, 400);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        const QByteArray line = QByteArray("word ").repeated(200);
        second->editor()->send(SCI_SETTEXT, 0, reinterpret_cast<sptr_t>(line.constData()));
        EditorView* e = second->editor();
        QCOMPARE(e->send(SCI_WRAPCOUNT, 0), 1);

        wrap->trigger();
        QVERIFY(wrap->isChecked());
        QVERIFY(first->wordWrap());
        QVERIFY(second->wordWrap());
        // The one line now takes several on screen, and is still one line in the file.
        QTRY_VERIFY(e->send(SCI_WRAPCOUNT, 0) > 5);
        QCOMPARE(e->send(SCI_GETLINECOUNT), 1);
        QCOMPARE(second->content(), line);

        // The window's choice stays when the settings change.
        QVERIFY(writeFile(path_, R"({"fontSize": 15})"));
        w.settings()->reload();
        QVERIFY(first->wordWrap());
        wrap->trigger();
        QVERIFY(!wrap->isChecked());
        QVERIFY(!second->wordWrap());
        QTRY_COMPARE(e->send(SCI_WRAPCOUNT, 0), 1);
        QVERIFY(!w.newDocument()->wordWrap());  // new tabs follow the window
        wrap->trigger();
        QVERIFY(w.newDocument()->wordWrap());
    }

    void wordWrapSetting() {
        // "wordWrap": true makes it the default; a window that has not chosen follows it.
        QVERIFY(writeFile(path_, R"({"wordWrap": true})"));
        Window w;
        QVERIFY(w.currentDocument()->wordWrap());
        QVERIFY(menuAction(&w, QStringLiteral("Word Wrap"))->isChecked());
        QVERIFY(writeFile(path_, R"({"wordWrap": false})"));
        w.settings()->reload();
        QVERIFY(!w.currentDocument()->wordWrap());
        QVERIFY(!menuAction(&w, QStringLiteral("Word Wrap"))->isChecked());
        // A wrong value is reported and keeps the default.
        QVERIFY(writeFile(path_, R"({"wordWrap": "yes"})"));
        w.settings()->reload();
        QVERIFY(w.settings()->problems().join(u'\n').contains(QStringLiteral("\"wordWrap\" must be true or false")));
        QVERIFY(!w.currentDocument()->wordWrap());
    }

    void indentationSettings() {
        QVERIFY(writeFile(path_, R"({"tabSize": 2, "indentUsingSpaces": false})"));
        Window w;
        EditorView* e = w.currentDocument()->editor();
        QVERIFY(e->usesTabs());
        QCOMPARE(e->indentWidth(), 2);
        // Detection still wins for a file that tells.
        const QString spaces = dir_.filePath(QStringLiteral("spaces.py"));
        QVERIFY(writeFile(spaces, "def f():\n    return 1\n"));
        QVERIFY(w.openFile(spaces));
        QVERIFY(!w.currentDocument()->editor()->usesTabs());
        QCOMPARE(w.currentDocument()->editor()->indentWidth(), 4);
        // Without detection, the settings apply to every file opened from now on.
        QVERIFY(writeFile(path_, R"({"tabSize": 3, "detectIndentation": false})"));
        w.settings()->reload();
        const QString other = dir_.filePath(QStringLiteral("other.py"));
        QVERIFY(writeFile(other, "def g():\n    return 2\n"));
        QVERIFY(w.openFile(other));
        QVERIFY(!w.currentDocument()->editor()->usesTabs());
        QCOMPARE(w.currentDocument()->editor()->indentWidth(), 3);
        // The file already open keeps its indentation.
        QVERIFY(w.openFile(spaces));
        QCOMPARE(w.currentDocument()->editor()->indentWidth(), 4);
    }

    // WS-12: a folder's own settings (.plumacode/settings.jsonc) go on top of the user's, in its
    // window only, and follow the file.
    void folderSettings() {
        QVERIFY(writeFile(path_, R"({"tabSize": 8, "wordWrap": true})"));
        const QString folder = dir_.filePath(QStringLiteral("project-ws12"));
        const QString own = folder + QStringLiteral("/.plumacode/settings.jsonc");
        QVERIFY(writeFile(own, R"({"tabSize": 2, "gutterDiff": false})"));
        MainWindow inFolder;
        MainWindow elsewhere;
        QVERIFY(inFolder.openFolder(folder));
        QCOMPARE(inFolder.settings()->settings().tabSize, 2);
        QVERIFY(!inFolder.settings()->settings().gutterDiff);
        QVERIFY(inFolder.settings()->settings().wordWrap);  // the user's, where the folder says nothing
        QCOMPARE(elsewhere.settings()->settings().tabSize, 8);
        QVERIFY(elsewhere.settings()->settings().gutterDiff);
        // Changed: it applies; a mistake is told with the file's name.
        QVERIFY(writeFile(own, R"({"tabSize": 3, "fontSize": "big"})"));
        QTRY_COMPARE_WITH_TIMEOUT(inFolder.settings()->settings().tabSize, 3, 5000);
        QVERIFY2(inFolder.settings()->problems().join(u'|').contains(QStringLiteral(".plumacode/settings.jsonc")),
                 qPrintable(inFolder.settings()->problems().join(u'|')));
        // Closing the folder: the user's again.
        inFolder.closeFolder();
        QCOMPARE(inFolder.settings()->settings().tabSize, 8);
    }

    // TT-05: the tabs opened under one theme close after a change to another that puts the
    // close buttons on the other side (DOS: at the right; macOS's style: at the left).
    void closeButtonsAfterAThemeChange() {
        QVERIFY(writeFile(path_, "{ \"theme\": \"dos\" }\n"));
        const QString file = QFileInfo(path_).absolutePath() + QStringLiteral("/new file.txt");
        QVERIFY(writeFile(file, ""));
        Window w;
        w.show();
        QVERIFY(w.openFile(file));
        QVERIFY(w.openFile(QFileInfo(path_).absolutePath() + QStringLiteral("/settings.jsonc")));
        QTabWidget* group = w.groupOf(w.currentDocument());
        QCOMPARE(group->count(), 2);
        // Under the system's look the side may be the other one (macOS) or the same.
        QVERIFY(writeFile(path_, "{ \"theme\": \"system\" }\n"));
        w.settings()->reload();
        QTabBar* bar = group->tabBar();
        const auto side = QTabBar::ButtonPosition(bar->style()->styleHint(QStyle::SH_TabBar_CloseButtonPosition, nullptr, bar));
        const auto other = side == QTabBar::LeftSide ? QTabBar::RightSide : QTabBar::LeftSide;
        QTRY_VERIFY(bar->tabButton(0, side));
        for (int i = 0; i < group->count(); ++i) {
            QVERIFY(bar->tabButton(i, side));
            QVERIFY(!bar->tabButton(i, other));
        }
        // A click on each closes it.
        while (group->count() > 0 && w.documents().size() > 1) {
            const int before = int(w.documents().size());
            auto* close = qobject_cast<QAbstractButton*>(bar->tabButton(0, side));
            QVERIFY(close);
            QTest::mouseClick(close, Qt::LeftButton);
            QCOMPARE(int(w.documents().size()), before - 1);
        }
    }

private:
    QTemporaryDir dir_;
    QString path_;
};

QTEST_MAIN(TestSettings)
#include "tst_settings.moc"

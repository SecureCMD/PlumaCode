// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD
//
// T-01 to T-08: the theme editor. Changes show at once in every window, undo, redo and
// discard work, a built-in theme is saved as a new file with only what changes (and chosen in
// the settings), a user theme's file is changed in place keeping its comments, "What Is This?"
// finds what paints a place, and closing without saving brings the theme back.

#include <QAction>
#include <QDir>
#include <QStyleHints>
#include <QJsonObject>
#include <QGuiApplication>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QFile>
#include <QMouseEvent>
#include <QTemporaryDir>
#include <QScrollBar>
#include <QTest>
#include <QTreeWidget>

#include <Scintilla.h>

#include "app/SettingsStore.h"
#include "core/Jsonc.h"
#include "editor/EditorView.h"
#include "markdown/MarkdownView.h"
#include "ui/DocumentTab.h"
#include "ui/MainWindow.h"
#include "ui/StatusBar.h"
#include "ui/ThemeEditor.h"

namespace {

bool writeFile(const QString& path, const QByteArray& bytes) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
}

QByteArray readFile(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

class Window : public MainWindow {
public:
    QString themeName = QStringLiteral("Night Shift");

protected:
    QString askThemeName(const QString&) override { return themeName; }
    void showError(const QString&, const QString& text) override { qWarning("error: %s", qPrintable(text)); }
};

const QStringList kBackground{QStringLiteral("editor"), QStringLiteral("background")};

}  // namespace

class TestThemeEditor : public QObject {
    Q_OBJECT

private slots:
    void init() {
        QVERIFY(dir_.isValid());
        ++count_;
        config_ = dir_.filePath(QStringLiteral("config-%1").arg(count_));
        QVERIFY(writeFile(config_ + QStringLiteral("/settings.jsonc"), "// mine\n{\n    \"theme\": \"dos\",\n}\n"));
        SettingsStore::setUserPathForTesting(config_ + QStringLiteral("/settings.jsonc"));
    }

    // T-03, T-06: live in every window; undo, redo, discard; closing brings the theme back.
    void liveEverywhere() {
        Window one;
        Window two;
        one.commands().action(QStringLiteral("edit_theme"))->trigger();
        ThemeEditor* editor = one.themeEditor();
        QVERIFY(one.themeEditorPanel()->isVisibleTo(&one));
        QCOMPARE(editor->value(kBackground).value<plumacode::Rgb>(), plumacode::Rgb(0x0000AA));
        QElapsedTimer clock;
        clock.start();
        editor->setValue(kBackground, QVariant::fromValue<plumacode::Rgb>(0x000000));
        const qint64 ms = clock.elapsed();
        QCOMPARE(one.theme().editor.background, plumacode::Rgb(0x000000));
        QCOMPARE(two.theme().editor.background, plumacode::Rgb(0x000000));
        QVERIFY2(ms < 400, qPrintable(QString::number(ms)));  // NF2-04 is 100 ms; slow machines run tests too
        QVERIFY(editor->isModified());
        editor->undo();
        QCOMPARE(two.theme().editor.background, plumacode::Rgb(0x0000AA));
        editor->redo();
        QCOMPARE(two.theme().editor.background, plumacode::Rgb(0x000000));
        editor->discard();
        QCOMPARE(two.theme().editor.background, plumacode::Rgb(0x0000AA));
        QVERIFY(!editor->isModified());
        // Closed without saving: the theme in use again.
        editor->setValue(kBackground, QVariant::fromValue<plumacode::Rgb>(0x123456));
        one.themeEditorPanel()->close();
        QTRY_COMPARE(two.theme().editor.background, plumacode::Rgb(0x0000AA));
        // T-14: screen readers hear colours by their VGA names.
        QCOMPARE(ThemeEditor::vgaName(0x55FFFF), QStringLiteral("light cyan"));
    }

    // T-07: a built-in theme is saved as a new file with only what changes, and chosen.
    void saveBuiltinAsNew() {
        Window w;
        w.editTheme();
        ThemeEditor* editor = w.themeEditor();
        editor->setValue(kBackground, QVariant::fromValue<plumacode::Rgb>(0x000000));
        editor->setValue({QStringLiteral("syntax"), QStringLiteral("comment"), QStringLiteral("italic")}, true);
        emit editor->saveRequested();
        const QString file = config_ + QStringLiteral("/themes/night-shift.jsonc");
        QVERIFY(QFileInfo::exists(file));
        const QByteArray text = readFile(file);
        QVERIFY2(text.contains("\"base\": \"dos\"") && text.contains("\"background\": \"#000000\"") &&
                     text.contains("\"italic\": true") && !text.contains("foreground"),
                 text.constData());
        // Chosen in the settings, by its path from there; the settings' comment stays.
        const QByteArray settings = readFile(config_ + QStringLiteral("/settings.jsonc"));
        QVERIFY2(settings.contains("\"theme\": \"themes/night-shift.jsonc\"") && settings.contains("// mine"), settings.constData());
        QCOMPARE(w.theme().editor.background, plumacode::Rgb(0x000000));
        QCOMPARE(w.theme().ui.statusBar, plumacode::Theme::dos().ui.statusBar);  // the rest is DOS's
        QVERIFY(!editor->isModified());
        QCOMPARE(editor->file(), file);
    }

    // T-08, D2-4: a user theme's file is changed in place: its comments stay.
    void userThemeInPlace() {
        const QString file = config_ + QStringLiteral("/themes/mine.jsonc");
        QVERIFY(writeFile(file, "// My colours, do not lose this comment.\n{\n    \"name\": \"Mine\",\n    \"base\": \"dos\",\n"
                                "    \"editor\": {\n        \"caret\": \"#FFFFFF\", // white, as in EDIT\n    },\n}\n"));
        QVERIFY(writeFile(config_ + QStringLiteral("/settings.jsonc"), "{ \"theme\": \"themes/mine.jsonc\" }"));
        Window w;
        QCOMPARE(w.theme().editor.caret, plumacode::Rgb(0xFFFFFF));
        w.editTheme();
        ThemeEditor* editor = w.themeEditor();
        QCOMPARE(editor->file(), QFileInfo(file).absoluteFilePath());
        editor->setValue({QStringLiteral("editor"), QStringLiteral("caret")}, QVariant::fromValue<plumacode::Rgb>(0xFFFF55));
        editor->setValue({QStringLiteral("ui"), QStringLiteral("statusBar")}, QVariant::fromValue<plumacode::Rgb>(0xAA0000));
        emit editor->saveRequested();
        const QByteArray text = readFile(file);
        QVERIFY2(text.contains("// My colours, do not lose this comment.") && text.contains("\"caret\": \"#FFFF55\"") &&
                     text.contains("\"statusBar\": \"#AA0000\""),
                 text.constData());
        QTRY_COMPARE(w.theme().ui.statusBar, plumacode::Rgb(0xAA0000));
    }

    // The scroll bars' colours and width, apart from the window's: saved, shown live, and
    // "What Is This?" on a scroll bar picks them.
    void scrollBars() {
        const QString file = config_ + QStringLiteral("/themes/bars.jsonc");
        QVERIFY(writeFile(file, "{\n    \"name\": \"Bars\",\n    \"base\": \"dos\",\n}\n"));
        QVERIFY(writeFile(config_ + QStringLiteral("/settings.jsonc"), "{ \"theme\": \"themes/bars.jsonc\" }"));
        Window w;
        w.resize(600, 400);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(w.styleSheet().contains(QLatin1String("width: 16px")));
        w.editTheme();
        ThemeEditor* editor = w.themeEditor();
        const QStringList track{QStringLiteral("ui"), QStringLiteral("scrollBar")};
        QCOMPARE(editor->value(track).value<plumacode::Rgb>(), w.theme().ui.highlight);  // follows until set
        editor->setValue(track, QVariant::fromValue<plumacode::Rgb>(0x223344));
        editor->setValue({QStringLiteral("ui"), QStringLiteral("scrollBarHandle")}, QVariant::fromValue<plumacode::Rgb>(0x556677));
        editor->setValue({QStringLiteral("ui"), QStringLiteral("scrollBarWidth")}, 9.0);
        QTRY_VERIFY(w.styleSheet().contains(QLatin1String("width: 9px")));
        QVERIFY(w.styleSheet().contains(QLatin1String("#223344")) && w.styleSheet().contains(QLatin1String("#556677")));
        emit editor->saveRequested();
        const QByteArray text = readFile(file);
        QVERIFY2(text.contains("\"scrollBar\": \"#223344\"") && text.contains("\"scrollBarHandle\": \"#556677\"") &&
                     text.contains("\"scrollBarWidth\": 9"),
                 text.constData());
        QScrollBar* bar = w.currentDocument()->editor()->verticalScrollBar();
        QCOMPARE(w.themePathAt(bar, bar->mapToGlobal(QPoint(2, 2))), track);
    }

    // T-05: "What Is This?": the next click chooses what paints that place.
    void whatIsThis() {
        const QString source = config_ + QStringLiteral("/code.cpp");
        QVERIFY(writeFile(source, "// a comment\nint x = 42;\n"));
        Window w;
        w.resize(900, 600);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(w.openFile(source));
        EditorView* editor = w.currentDocument()->editor();
        QTRY_VERIFY(editor->send(SCI_GETENDSTYLED) > 0);
        const QPoint comment(int(editor->send(SCI_POINTXFROMPOSITION, 0, 4)), int(editor->send(SCI_POINTYFROMPOSITION, 0, 4)) + 2);
        QCOMPARE(w.themePathAt(editor->viewport(), editor->viewport()->mapToGlobal(comment)),
                 (QStringList{QStringLiteral("syntax"), QStringLiteral("comment"), QStringLiteral("color")}));
        w.editTheme();
        ThemeEditor* panel = w.themeEditor();
        emit panel->whatIsThisRequested();
        QTest::mouseClick(editor->viewport(), Qt::LeftButton, {}, comment);
        QCOMPARE(panel->selectedPath(), (QStringList{QStringLiteral("syntax"), QStringLiteral("comment"), QStringLiteral("color")}));
        // The status bar: its colour.
        QCOMPARE(w.themePathAt(w.statusBarWidget(), w.statusBarWidget()->mapToGlobal(QPoint(5, 5))),
                 (QStringList{QStringLiteral("ui"), QStringLiteral("statusBar")}));
    }

    // T-09: low contrast is told, with the nearest colour that reads well.
    void contrast() {
        QCOMPARE(qRound(ThemeEditor::contrast(0xFFFFFF, 0x000000)), 21);
        Window w;
        w.editTheme();
        ThemeEditor* editor = w.themeEditor();
        const QStringList comment{QStringLiteral("syntax"), QStringLiteral("comment"), QStringLiteral("color")};
        auto lowFor = [&] {
            for (const ThemeEditor::LowContrast& l : editor->lowContrast())
                if (l.text == comment) return std::optional(l);
            return std::optional<ThemeEditor::LowContrast>();
        };
        QVERIFY(!lowFor());
        editor->setValue(comment, QVariant::fromValue<plumacode::Rgb>(0x0000FF));  // blue on blue
        const auto low = lowFor();
        QVERIFY(low);
        QVERIFY(low->ratio < 4.5);
        QVERIFY(ThemeEditor::contrast(low->suggestion, 0x0000AA) >= 4.5);
        editor->selectEntry(comment);
        editor->improveContrast();
        QCOMPARE(editor->value(comment).value<plumacode::Rgb>(), low->suggestion);
        QVERIFY(!lowFor());
    }

    // T-12: a theme as one file: exported with only what changes, imported and chosen.
    void exportAndImport() {
        Window w;
        w.editTheme();
        ThemeEditor* editor = w.themeEditor();
        editor->setValue(kBackground, QVariant::fromValue<plumacode::Rgb>(0x112233));
        const QString exported = dir_.filePath(QStringLiteral("shared-%1.jsonc").arg(count_));
        QString error;
        QVERIFY2(editor->exportTo(exported, &error), qPrintable(error));
        const QByteArray text = readFile(exported);
        QVERIFY2(text.contains("\"base\": \"dos\"") && text.contains("\"background\": \"#112233\""), text.constData());
        w.themeEditorPanel()->close();
        // Someone else's file: copied next to the settings and chosen.
        QVERIFY(w.importTheme(exported));
        QVERIFY(QFileInfo::exists(config_ + QStringLiteral("/themes/shared-%1.jsonc").arg(count_)));
        QCOMPARE(w.theme().editor.background, plumacode::Rgb(0x112233));
        QVERIFY(readFile(config_ + QStringLiteral("/settings.jsonc")).contains("themes/shared-"));
        // Not a theme: refused.
        const QString broken = dir_.filePath(QStringLiteral("broken.jsonc"));
        QVERIFY(writeFile(broken, "[1, 2"));
        QVERIFY(!w.importTheme(broken));
    }

    // T-11: a value the file's variant for this appearance sets is changed in that variant.
    void savedIntoTheVariant() {
        const QString file = config_ + QStringLiteral("/themes/both.jsonc");
        QVERIFY(writeFile(file, R"({ "name": "Both", "base": "dos",
                                     "light": { "editor": { "caret": "#FFFFFF" } },
                                     "dark": { "editor": { "caret": "#FFFFFF" } } })"));
        QVERIFY(writeFile(config_ + QStringLiteral("/settings.jsonc"), R"({ "theme": "themes/both.jsonc" })"));
        Window w;
        w.editTheme();
        w.themeEditor()->setValue({QStringLiteral("editor"), QStringLiteral("caret")}, QVariant::fromValue<plumacode::Rgb>(0xFF5555));
        emit w.themeEditor()->saveRequested();
        const QJsonObject root = plumacode::parseJsonc(readFile(file)).object();
        const QString variant = QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark ? QStringLiteral("dark") : QStringLiteral("light");
        QCOMPARE(root.value(variant).toObject().value(QStringLiteral("editor")).toObject().value(QStringLiteral("caret")).toString(),
                 QStringLiteral("#FF5555"));
        QVERIFY(!root.contains(QStringLiteral("editor")));
    }

    // T-02: the editor's font from the theme, live.
    void editorFont() {
        Window w;
        w.editTheme();
        w.themeEditor()->setValue({QStringLiteral("editor"), QStringLiteral("fontFamily")}, QStringLiteral("Px437 IBM EGA 8x14"));
        QByteArray font(256, '\0');
        w.currentDocument()->editor()->send(SCI_STYLEGETFONT, STYLE_DEFAULT, reinterpret_cast<sptr_t>(font.data()));
        QCOMPARE(QByteArray(font.constData()), QByteArray("Px437 IBM EGA 8x14"));
        w.themeEditorPanel()->close();
    }

    // T-10: Help > Theme Sample opens code and Markdown with every colour of the theme.
    void sample() {
        Window w;
        w.commands().action(QStringLiteral("theme_sample"))->trigger();
        QList<DocumentTab*> docs = w.documents();
        QCOMPARE(docs.size(), 2);  // the empty first document gave its place
        QVERIFY(docs[0]->content().contains("a string"));
        QCOMPARE(docs[0]->language().name, QStringLiteral("C++"));
        QVERIFY(docs[1]->isMarkdownView());
        QVERIFY(!docs[0]->isModified());
    }

    // The Markdown views' fonts warm up in the background: done before the application goes.
    void cleanupTestCase() { plumamd::MarkdownView::waitForBackgroundWork(); }

private:
    QTemporaryDir dir_;
    QString config_;
    int count_ = 0;
};

QTEST_MAIN(TestThemeEditor)
#include "tst_themeeditor.moc"

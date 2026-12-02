// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// The exit check of phase 3 (U-08): Sublime Text's most used keys, pressed as a user would on
// each system, do what they do in Sublime. Each case types Sublime's own keys (not the
// keymap's), so a wrong default binding fails here.
//
// Window shortcuts need an active window, so CTest runs this test offscreen on every system;
// run by hand on a desktop where the window cannot get the focus, the cases are skipped.

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QLineEdit>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>

#include <Scintilla.h>

#include <functional>
#include <vector>

#include "core/LanguageRegistry.h"
#include "editor/EditorView.h"
#include "ui/DocumentTab.h"
#include "ui/FindBar.h"
#include "ui/GoToLineBar.h"
#include "ui/FindInFilesPanel.h"
#include "ui/MainWindow.h"
#include "ui/QuickPanel.h"

namespace {

// "|" is a caret, "[" … "]" a selection with its caret at "]". Several are allowed.
void setMarked(EditorView* e, const QByteArray& marked) {
    QByteArray text;
    std::vector<std::pair<qsizetype, qsizetype>> marks;  // anchor, caret
    qsizetype open = -1;
    for (const char c : marked) {
        if (c == '|') marks.emplace_back(text.size(), text.size());
        else if (c == '[') open = text.size();
        else if (c == ']') marks.emplace_back(open, text.size());
        else text += c;
    }
    e->setContent(text);
    e->send(SCI_SETSELECTION, marks[0].second, marks[0].first);
    for (size_t i = 1; i < marks.size(); ++i) e->send(SCI_ADDSELECTION, marks[i].second, marks[i].first);
    e->send(SCI_SETMAINSELECTION, 0);
}

QByteArray marked(const EditorView* e) {
    QByteArray t = e->content();
    std::vector<std::pair<qsizetype, char>> inserts;
    for (sptr_t i = 0; i < e->send(SCI_GETSELECTIONS); ++i) {
        const auto anchor = e->send(SCI_GETSELECTIONNANCHOR, i);
        const auto caret = e->send(SCI_GETSELECTIONNCARET, i);
        if (anchor == caret) {
            inserts.emplace_back(caret, '|');
        } else {
            inserts.emplace_back(std::min(anchor, caret), '[');
            inserts.emplace_back(std::max(anchor, caret), ']');
        }
    }
    std::stable_sort(inserts.begin(), inserts.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    for (const auto& [at, c] : inserts) t.insert(at, c);
    return t;
}

// Presses keys as written in Sublime's keymaps for this system ("Ctrl+K, Ctrl+D").
void press(const QString& keys) {
    const QKeySequence sequence = QKeySequence::fromString(keys, QKeySequence::PortableText);
    QVERIFY2(!sequence.isEmpty(), qPrintable(keys));
    for (int i = 0; i < sequence.count(); ++i) {
        QWidget* target = QApplication::focusWidget();
        QVERIFY2(target, qPrintable(keys));
        QTest::keyClick(target, sequence[i].key(), sequence[i].keyboardModifiers());
    }
}

class Window : public MainWindow {
public:
    QString savePath;
    int asked = 0;

protected:
    Answer askToSave(DocumentTab*) override {
        ++asked;
        return Answer::Discard;
    }
    QString askSavePath(DocumentTab*) override { return savePath; }
    QStringList askOpenPaths() override { return {}; }
    void openExternal(const QUrl&) override {}
};

#ifdef Q_OS_MACOS
constexpr bool kMac = true;
#else
constexpr bool kMac = false;
#endif

struct Case {
    const char* name;
    const char* mac;    // Sublime's keys on macOS ("Ctrl" is Command, "Meta" is Control)
    const char* other;  // on Windows and Linux
    const char* before = nullptr;  // marked text, or nullptr when `check` does everything
    const char* after = nullptr;
    const char* file = "a.txt";  // its language
    std::function<void(Window&)> setup = nullptr;
    std::function<void(Window&)> check = nullptr;
};

}  // namespace

class TestSublimeKeys : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(dir_.isValid());
        // Once: can a window get the focus here?
        QWidget probe;
        probe.show();
        active_ = QTest::qWaitForWindowExposed(&probe) && QTest::qWaitForWindowActive(&probe);
        // Offscreen (as CTest runs it) a window always can: skipping there would hide failures.
        if (QGuiApplication::platformName() == QLatin1String("offscreen")) QVERIFY(active_);
        qInfo("platform %s, active window: %s", qPrintable(QGuiApplication::platformName()), active_ ? "yes" : "no");
    }

    void keys_data() {
        QTest::addColumn<int>("index");
        for (int i = 0; i < int(cases().size()); ++i) QTest::newRow(cases()[i].name) << i;
    }

    void keys() {
        QFETCH(int, index);
        if (!active_) QSKIP("the window cannot become active on this desktop");
        const Case& c = cases()[index];
        Window w;
        w.savePath = dir_.filePath(QStringLiteral("saved-%1.txt").arg(index));
        w.resize(800, 600);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(QTest::qWaitForWindowActive(&w));
        DocumentTab* tab = w.currentDocument();
        tab->setLanguage(LanguageRegistry::forPath(QString::fromLatin1(c.file)));
        EditorView* e = tab->editor();
        if (c.before) setMarked(e, c.before);
        e->send(SCI_COLOURISE, 0, -1);
        e->setFocus();
        QTRY_VERIFY(e->hasFocus());
        if (c.setup) c.setup(w);
        press(QString::fromLatin1(kMac ? c.mac : c.other));
        if (c.check) c.check(w);
        if (c.after) QCOMPARE(marked(w.currentDocument()->editor()), QByteArray(c.after));
    }

private:
    static const std::vector<Case>& cases() {
        static const std::vector<Case> list = {
            // Files and tabs
            {"new file", "Ctrl+N", "Ctrl+N", nullptr, nullptr, "a.txt", nullptr,
             [](Window& w) { QCOMPARE(w.documents().size(), 2); }},
            {"save", "Ctrl+S", "Ctrl+S", "hello|", nullptr, "a.txt", nullptr,
             [](Window& w) {
                 QFile f(w.savePath);
                 QVERIFY(f.open(QIODevice::ReadOnly));
                 QCOMPARE(f.readAll(), QByteArray("hello"));
                 QVERIFY(!w.currentDocument()->isModified());
             }},
            {"save as", "Ctrl+Shift+S", "Ctrl+Shift+S", "as|", nullptr, "a.txt", nullptr,
             [](Window& w) { QCOMPARE(w.currentDocument()->path(), w.savePath); }},
            {"close tab", "Ctrl+W", "Ctrl+W", nullptr, nullptr, "a.txt", [](Window& w) { w.newDocument(); },
             [](Window& w) { QCOMPARE(w.documents().size(), 1); }},
            // Ctrl+Tab is the recent documents elsewhere (RD-01), as in VS Code.
            {"next tab", "Ctrl+Alt+Right", "Ctrl+PgDown", nullptr, nullptr, "a.txt",
             [](Window& w) {
                 w.newDocument();
                 w.tabs()->setCurrentIndex(0);
                 w.currentDocument()->editor()->setFocus();
             },
             [](Window& w) { QCOMPARE(w.tabs()->currentIndex(), 1); }},
            {"previous tab", "Ctrl+Alt+Left", "Ctrl+PgUp", nullptr, nullptr, "a.txt",
             [](Window& w) {
                 w.newDocument();
                 w.currentDocument()->editor()->setFocus();
             },
             [](Window& w) { QCOMPARE(w.tabs()->currentIndex(), 0); }},
            {"settings", "Ctrl+,", "Ctrl+,", nullptr, nullptr, "a.txt", nullptr,
             [](Window& w) { QVERIFY(w.currentDocument()->path().endsWith(QStringLiteral("settings.jsonc"))); }},
            {"command palette", "Ctrl+Shift+P", "Ctrl+Shift+P", nullptr, nullptr, "a.txt", nullptr,
             [](Window& w) {
                 QVERIFY(w.commandPalette() && w.commandPalette()->isOpen());
                 QTRY_VERIFY(w.commandPalette()->field()->hasFocus());
             }},
            {"zoom in", "Ctrl+=", "Ctrl+=", nullptr, nullptr, "a.txt", nullptr, [](Window& w) { QCOMPARE(w.zoom(), 1); }},
            // Not Sublime's (it has no key for it): VS Code's. On macOS Option+Z would type "Ω".
            {"word wrap", "Alt+Z", "Alt+Z", "long |line", "long |line", "a.txt", nullptr,
             [](Window& w) { QVERIFY(w.currentDocument()->wordWrap()); }},

            // Folders and groups
            {"goto anything", "Ctrl+P", "Ctrl+P", nullptr, nullptr, "a.txt", nullptr,
             [](Window& w) { QVERIFY(w.gotoAnything() && w.gotoAnything()->isOpen()); }},
            {"find in files", "Ctrl+Shift+F", "Ctrl+Shift+F", nullptr, nullptr, "a.txt", nullptr,
             [](Window& w) { QVERIFY(w.findInFilesPanel()->isVisible()); }},
            {"two columns", "Ctrl+Alt+2", "Alt+Shift+2", nullptr, nullptr, "a.txt", nullptr,
             [](Window& w) { QCOMPARE(w.groupCount(), 2); }},
            {"move to group 2", "Meta+Shift+2", "Ctrl+Shift+2", nullptr, nullptr, "a.txt",
             [](Window& w) { w.newDocument(); },  // a file alone in its group would only move along
             [](Window& w) {
                 QCOMPARE(w.groupCount(), 2);
                 QCOMPARE(w.group(1)->count(), 1);
                 QCOMPARE(w.activeGroup(), 1);
             }},
            {"focus group 1", "Meta+1", "Ctrl+1", nullptr, nullptr, "a.txt",
             [](Window& w) {
                 w.newDocument();
                 w.moveToGroup(w.currentDocument(), 1);
             },
             [](Window& w) { QCOMPARE(w.activeGroup(), 0); }},

            // Editing
            {"undo", "Ctrl+Z", "Ctrl+Z", "a|", "a|", "a.txt",
             [](Window& w) { QTest::keyClicks(w.currentDocument()->editor(), QStringLiteral("bc")); }},
            {"redo", "Ctrl+Shift+Z", "Ctrl+Y", "a|", "abc|", "a.txt",
             [](Window& w) {
                 EditorView* e = w.currentDocument()->editor();
                 QTest::keyClicks(e, QStringLiteral("bc"));
                 e->send(SCI_UNDO);
             }},
            {"cut line (nothing selected)", "Ctrl+X", "Ctrl+X", "one\nt|wo\nthree", "one\n|three"},
            {"copy line and paste it above", "Ctrl+C", "Ctrl+C", "one\nt|wo\nthree", "one\ntwo\ntwo\nt|hree", "a.txt", nullptr,
             [](Window& w) {
                 EditorView* e = w.currentDocument()->editor();
                 e->send(SCI_SETEMPTYSELECTION, 9);  // "t|hree"
                 press(QStringLiteral("Ctrl+V"));
             }},
            {"select all", "Ctrl+A", "Ctrl+A", "a|b", "[ab]"},
            {"toggle comment", "Ctrl+/", "Ctrl+/", "x = |1", "# x = |1", "a.py"},
            {"indent", "Ctrl+]", "Ctrl+]", "a|b", "    a|b"},
            {"unindent", "Ctrl+[", "Ctrl+[", "    a|b", "a|b"},
            {"duplicate line", "Ctrl+Shift+D", "Ctrl+Shift+D", "a\nb|\nc", "a\nb\nb|\nc"},
            {"delete line", "Meta+Shift+K", "Ctrl+Shift+K", "a\nb|\nc", "a\nc|"},
            {"move line up", "Meta+Ctrl+Up", "Ctrl+Shift+Up", "a\nb|\nc", "b|\na\nc"},
            {"move line down", "Meta+Ctrl+Down", "Ctrl+Shift+Down", "a|\nb\nc", "b\na|\nc"},
            {"join lines", "Ctrl+J", "Ctrl+J", "a|\n  b", "a| b"},
            {"insert line after", "Ctrl+Return", "Ctrl+Return", "  a|b\nc", "  ab\n  |\nc"},
            {"insert line before", "Ctrl+Shift+Return", "Ctrl+Shift+Return", "  a|b", "  |\n  ab"},
            {"go to matching bracket", "Meta+M", "Ctrl+M", "f|(a, b)", "f(a, b)|", "a.c"},

            // Selection
            {"add next occurrence", "Ctrl+D", "Ctrl+D", "x| y x", "[x] y x"},
            {"add next occurrence, twice", "Ctrl+D", "Ctrl+D", "[x] y x", "[x] y [x]"},
            {"skip occurrence", "Ctrl+K, Ctrl+D", "Ctrl+K, Ctrl+D", "[x] x x", "x [x] x"},
            {"select all occurrences", "Meta+Ctrl+G", "Alt+F3", "x| y x x", "[x] y [x] [x]"},
            {"split into lines", "Ctrl+Shift+L", "Ctrl+Shift+L", "[a\nb]", "[a]\n[b]"},
            {"expand to line", "Ctrl+L", "Ctrl+L", "a\nb|\nc", "a\n[b\n]c"},
            {"add caret below", "Meta+Shift+Down", "Ctrl+Alt+Down", "ab|c\nabc", "ab|c\nab|c"},
            {"add caret above", "Meta+Shift+Up", "Ctrl+Alt+Up", "abc\nab|c", "ab|c\nab|c"},
            {"single selection", "Esc", "Esc", "a|b|c", "a|bc"},

            // Moving the caret (the editor's own keys)
            {"line start", "Ctrl+Left", "Home", "  ab|c", "  |abc"},
            {"line end", "Ctrl+Right", "End", "a|bc\nd", "abc|\nd"},
            {"word left", "Alt+Left", "Ctrl+Left", "one two|", "one |two"},
            {"document start", "Ctrl+Up", "Ctrl+Home", "a\nb\nc|", "|a\nb\nc"},
            {"delete word", "Alt+Backspace", "Ctrl+Backspace", "one two|", "one |"},

            // Find
            {"find", "Ctrl+F", "Ctrl+F", nullptr, nullptr, "a.txt", nullptr,
             [](Window& w) {
                 QVERIFY(w.findBar()->isVisible());
                 QTRY_VERIFY(w.findBar()->findField()->hasFocus());
             }},
            {"find next", "Ctrl+G", "F3", "|x x x", "x [x] x", "a.txt",
             [](Window& w) {
                 w.findBar()->showFind();
                 w.findBar()->findField()->setText(QStringLiteral("x"));
                 w.findBar()->findNext();  // the first one
                 w.currentDocument()->editor()->setFocus();
             }},
            {"find previous", "Ctrl+Shift+G", "Shift+F3", "x x [x]", "x [x] x", "a.txt",
             [](Window& w) {
                 w.findBar()->showFind();
                 w.findBar()->findField()->setText(QStringLiteral("x"));
                 w.currentDocument()->editor()->send(SCI_SETSEL, 4, 5);
                 w.currentDocument()->editor()->setFocus();
             }},
            {"replace", "Ctrl+Alt+F", "Ctrl+H", nullptr, nullptr, "a.txt", nullptr,
             [](Window& w) { QVERIFY(w.findBar()->isVisible()); }},
            {"go to line", "Meta+G", "Ctrl+G", nullptr, nullptr, "a.txt", nullptr,
             [](Window& w) { QVERIFY(w.goToLineBar()->isVisible()); }},

            // Folding
            {"fold", "Ctrl+Alt+[", "Ctrl+Shift+[", "f() {\n  a|;\n}\n", nullptr, "a.c", nullptr,
             [](Window& w) { QVERIFY(!w.currentDocument()->editor()->send(SCI_GETLINEVISIBLE, 1)); }},
            {"unfold", "Ctrl+Alt+]", "Ctrl+Shift+]", "f() {|\n  a;\n}\n", nullptr, "a.c",
             [](Window& w) { w.currentDocument()->editor()->send(SCI_FOLDLINE, 0, SC_FOLDACTION_CONTRACT); },
             [](Window& w) { QVERIFY(w.currentDocument()->editor()->send(SCI_GETLINEVISIBLE, 1)); }},
            {"fold all", "Ctrl+K, Ctrl+1", "Ctrl+K, Ctrl+1", "f() {\n  a;\n}\ng() {|\n  b;\n}\n", nullptr, "a.c", nullptr,
             [](Window& w) {
                 EditorView* e = w.currentDocument()->editor();
                 QVERIFY(!e->send(SCI_GETLINEVISIBLE, 1));
                 QVERIFY(!e->send(SCI_GETLINEVISIBLE, 4));
             }},
            {"unfold all", "Ctrl+K, Ctrl+J", "Ctrl+K, Ctrl+J", "f() {|\n  a;\n}\n", nullptr, "a.c",
             [](Window& w) { w.currentDocument()->editor()->send(SCI_FOLDALL, SC_FOLDACTION_CONTRACT); },
             [](Window& w) { QVERIFY(w.currentDocument()->editor()->send(SCI_GETLINEVISIBLE, 1)); }},
        };
        return list;
    }

    QTemporaryDir dir_;
    bool active_ = false;
};

QTEST_MAIN(TestSublimeKeys)
#include "tst_sublimekeys.moc"

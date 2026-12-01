// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Sublime-style editing (phase 3, block 1): multiple selections (E-02), line commands (E-05),
// brackets (E-06) and folding (E-07).

#include <QAction>
#include <QMenuBar>
#include <QTest>

#include <Scintilla.h>

#include <algorithm>
#include <vector>

#include "core/LanguageRegistry.h"
#include "core/Settings.h"
#include "core/Theme.h"
#include "editor/EditorView.h"
#include "ui/DocumentTab.h"
#include "ui/MainWindow.h"

namespace {

// Sets the text with every selection marked: "|" is an empty caret, "[" … "]" a selection with
// its caret at "]", and "]" … "[" one with its caret at "]" too (anchor at "["). The first
// marked selection is the main one unless "*" follows a marker.
void setMarked(EditorView* e, const QByteArray& marked) {
    QByteArray text;
    struct Mark {
        qsizetype anchor;
        qsizetype caret;
    };
    std::vector<Mark> marks;
    qsizetype open = -1;
    bool openIsAnchor = true;
    size_t main = 0;
    for (const char c : marked) {
        if (c == '|') {
            marks.push_back({text.size(), text.size()});
        } else if (c == '[' || c == ']') {
            if (open < 0) {
                open = text.size();
                openIsAnchor = c == '[';
            } else {
                marks.push_back(openIsAnchor ? Mark{open, text.size()} : Mark{text.size(), open});
                open = -1;
            }
        } else if (c == '*') {
            main = marks.size() - 1;
        } else {
            text += c;
        }
    }
    e->setContent(text);
    e->send(SCI_SETSELECTION, marks[0].caret, marks[0].anchor);
    for (size_t i = 1; i < marks.size(); ++i) e->send(SCI_ADDSELECTION, marks[i].caret, marks[i].anchor);
    e->send(SCI_SETMAINSELECTION, main);
}

// The text with every selection marked as setMarked() takes it (without the main-selection mark;
// mainSelection() tells that one).
QByteArray marked(const EditorView* e) {
    QByteArray t = e->content();
    struct Insert {
        qsizetype at;
        char c;
    };
    std::vector<Insert> inserts;
    const auto count = e->send(SCI_GETSELECTIONS);
    for (sptr_t i = 0; i < count; ++i) {
        const auto anchor = e->send(SCI_GETSELECTIONNANCHOR, i);
        const auto caret = e->send(SCI_GETSELECTIONNCARET, i);
        if (anchor == caret) {
            inserts.push_back({caret, '|'});
        } else {
            inserts.push_back({std::min(anchor, caret), anchor < caret ? '[' : ']'});
            inserts.push_back({std::max(anchor, caret), anchor < caret ? ']' : '['});
        }
    }
    std::stable_sort(inserts.begin(), inserts.end(), [](const Insert& a, const Insert& b) { return a.at > b.at; });
    for (const Insert& i : inserts) t.insert(i.at, i.c);
    return t;
}

void undo(EditorView* e) {
    e->send(SCI_UNDO);
}

void type(EditorView* e, const char* s) {
    QTest::keyClicks(e, QString::fromUtf8(s));
}

QAction* menuAction(QMainWindow* w, const QString& path) {
    const QStringList parts = path.split(u'/');
    QList<QAction*> actions = w->menuBar()->actions();
    QAction* found = nullptr;
    for (const QString& part : parts) {
        found = nullptr;
        for (QAction* a : actions)
            if (a->text().remove(u'&') == part) found = a;
        if (!found) return nullptr;
        if (found->menu()) actions = found->menu()->actions();
    }
    return found;
}

Language language(const char* file) {
    return LanguageRegistry::forPath(QString::fromLatin1(file));
}

}  // namespace

class TestSublimeEdit : public QObject {
    Q_OBJECT

private slots:
    // E-02: Cmd/Ctrl+D
    void addNextOccurrenceStartsWithTheWord() {
        EditorView e;
        setMarked(&e, "fo|o foobar foo\nfoo");
        e.addNextOccurrence();
        QCOMPARE(marked(&e), QByteArray("[foo] foobar foo\nfoo"));
        // Then whole words only: "foobar" is skipped.
        e.addNextOccurrence();
        QCOMPARE(marked(&e), QByteArray("[foo] foobar [foo]\nfoo"));
        QCOMPARE(e.send(SCI_GETMAINSELECTION), 1);
        e.addNextOccurrence();
        e.addNextOccurrence();  // nothing left
        QCOMPARE(marked(&e), QByteArray("[foo] foobar [foo]\n[foo]"));
        // Typing replaces all of them.
        type(&e, "x");
        QCOMPARE(marked(&e), QByteArray("x| foobar x|\nx|"));
    }

    void addNextOccurrenceOfASelectionMatchesInsideWords() {
        EditorView e;
        setMarked(&e, "[foo] foobar Foo foo");
        e.addNextOccurrence();
        QCOMPARE(marked(&e), QByteArray("[foo] [foo]bar Foo foo"));
        e.addNextOccurrence();  // case-sensitive
        QCOMPARE(marked(&e), QByteArray("[foo] [foo]bar Foo [foo]"));
    }

    void addNextOccurrenceWrapsAround() {
        EditorView e;
        setMarked(&e, "ab ab [ab] ab");
        e.addNextOccurrence();
        e.addNextOccurrence();
        QCOMPARE(marked(&e), QByteArray("[ab] ab [ab] [ab]"));
        e.addNextOccurrence();
        e.addNextOccurrence();
        QCOMPARE(marked(&e), QByteArray("[ab] [ab] [ab] [ab]"));
    }

    void addNextOccurrenceOnBlankDoesNothing() {
        EditorView e;
        setMarked(&e, "a  |  b");
        e.addNextOccurrence();
        QCOMPARE(marked(&e), QByteArray("a  |  b"));
    }

    // Cmd/Ctrl+K Cmd/Ctrl+D
    void skipOccurrence() {
        EditorView e;
        setMarked(&e, "|x x x x");
        e.addNextOccurrence();
        e.addNextOccurrence();
        QCOMPARE(marked(&e), QByteArray("[x] [x] x x"));
        e.skipOccurrence();
        QCOMPARE(marked(&e), QByteArray("[x] x [x] x"));
        e.addNextOccurrence();
        QCOMPARE(marked(&e), QByteArray("[x] x [x] [x]"));
        // With one selection, it moves.
        setMarked(&e, "[y] y");
        e.skipOccurrence();
        QCOMPARE(marked(&e), QByteArray("y [y]"));
    }

    void selectAllOccurrences() {
        EditorView e;
        setMarked(&e, "let a = b;\nlet ab = a|;\n");
        e.selectAllOccurrences();
        QCOMPARE(marked(&e), QByteArray("let [a] = b;\nlet ab = [a];\n"));
        QCOMPARE(e.send(SCI_GETMAINSELECTION), 1);  // where the caret was
        setMarked(&e, "[ab] cab ab");
        e.selectAllOccurrences();
        QCOMPARE(marked(&e), QByteArray("[ab] c[ab] [ab]"));
    }

    // Cmd/Ctrl+Shift+L
    void splitIntoLines() {
        EditorView e;
        setMarked(&e, "o[ne\ntwo\nthr]ee\nfour");
        e.splitSelectionIntoLines();
        QCOMPARE(marked(&e), QByteArray("o[ne]\n[two]\n[thr]ee\nfour"));
        // A selection of whole lines does not get a caret on the line after them.
        setMarked(&e, "[a\nb\n]c");
        e.splitSelectionIntoLines();
        QCOMPARE(marked(&e), QByteArray("[a]\n[b]\nc"));
        // Then typing at the end of each line.
        e.send(SCI_LINEEND);
        type(&e, ";");
        QCOMPARE(marked(&e), QByteArray("a;|\nb;|\nc"));
    }

    void addCaretAboveAndBelow() {
        EditorView e;
        setMarked(&e, "abcd\nab\nab|cd\nabcd");
        e.addCaret(-1);
        QCOMPARE(marked(&e), QByteArray("abcd\nab|\nab|cd\nabcd"));
        e.addCaret(-1);
        QCOMPARE(marked(&e), QByteArray("ab|cd\nab|\nab|cd\nabcd"));
        e.addCaret(-1);  // first line: nothing
        e.addCaret(1);
        QCOMPARE(marked(&e), QByteArray("ab|cd\nab|\nab|cd\nab|cd"));
        // Esc goes back to one caret: the main one, the last added.
        QTest::keyClick(&e, Qt::Key_Escape);
        QCOMPARE(marked(&e), QByteArray("abcd\nab\nabcd\nab|cd"));
    }

    // Cmd/Ctrl+L
    void expandToLine() {
        EditorView e;
        setMarked(&e, "one\nt|wo\nthree");
        e.expandSelectionToLine();
        QCOMPARE(marked(&e), QByteArray("one\n[two\n]three"));
        e.expandSelectionToLine();
        QCOMPARE(marked(&e), QByteArray("one\n[two\nthree]"));
    }

    // E-05
    void duplicateLine() {
        EditorView e;
        setMarked(&e, "a\nb|c\nd");
        e.duplicateLines();
        QCOMPARE(marked(&e), QByteArray("a\nbc\nb|c\nd"));
        undo(&e);
        QCOMPARE(e.content(), QByteArray("a\nbc\nd"));
        // A selection: its text.
        setMarked(&e, "x[yz]");
        e.duplicateLines();
        QCOMPARE(marked(&e), QByteArray("xyz[yz]"));
        // Several carets, the last line without a line break.
        setMarked(&e, "a|\nb\nc|");
        e.duplicateLines();
        QCOMPARE(marked(&e), QByteArray("a\na|\nb\nc\nc|"));
    }

    void deleteLine() {
        EditorView e;
        setMarked(&e, "one\ntw|o\nthree\n");
        e.deleteLines();
        QCOMPARE(marked(&e), QByteArray("one\nth|ree\n"));
        undo(&e);
        QCOMPARE(e.content(), QByteArray("one\ntwo\nthree\n"));
        // The last line, without a line break.
        setMarked(&e, "one\ntw|o");
        e.deleteLines();
        QCOMPARE(marked(&e), QByteArray("on|e"));
        // A selection over several lines, and another caret.
        setMarked(&e, "a\n[b\nc]\nd\ne|\nf");
        e.deleteLines();
        QCOMPARE(marked(&e), QByteArray("a\nd|\nf|"));  // at the same column
        // Everything.
        setMarked(&e, "[a\nb]");
        e.deleteLines();
        QCOMPARE(marked(&e), QByteArray("|"));
    }

    void moveLines() {
        EditorView e;
        setMarked(&e, "one\ntwo\nth|ree");
        e.moveLines(-1);
        QCOMPARE(marked(&e), QByteArray("one\nth|ree\ntwo"));
        e.moveLines(-1);
        QCOMPARE(marked(&e), QByteArray("th|ree\none\ntwo"));
        e.moveLines(-1);  // already first
        QCOMPARE(marked(&e), QByteArray("th|ree\none\ntwo"));
        undo(&e);
        QCOMPARE(e.content(), QByteArray("one\nthree\ntwo"));
        // Down, a block of two lines (the line after a whole-line selection is not part of it).
        setMarked(&e, "[a\nb\n]c\nd");
        e.moveLines(1);
        QCOMPARE(marked(&e), QByteArray("c\n[a\nb\n]d"));
        e.moveLines(1);
        QCOMPARE(marked(&e), QByteArray("c\nd\n[a\nb]"));  // the line break goes with "d"
        // Two carets far apart.
        setMarked(&e, "a|\nb\nc|\nd");
        e.moveLines(1);
        QCOMPARE(marked(&e), QByteArray("b\na|\nd\nc|"));
    }

    void joinLines() {
        EditorView e;
        setMarked(&e, "foo|\n    bar\nbaz");
        e.joinLines();
        QCOMPARE(marked(&e), QByteArray("foo| bar\nbaz"));
        setMarked(&e, "[a\nb\n  c]\nd");
        e.joinLines();
        QCOMPARE(marked(&e), QByteArray("[a b c]\nd"));
        // An empty line joins without a space.
        setMarked(&e, "a|\n\nb");
        e.joinLines();
        QCOMPARE(e.content(), QByteArray("a\nb"));
        // The last line: nothing to join.
        setMarked(&e, "a\nb|");
        e.joinLines();
        QCOMPARE(e.content(), QByteArray("a\nb"));
    }

    void insertLine() {
        EditorView e;
        setMarked(&e, "    fo|o\nbar");
        e.insertLine(false);
        QCOMPARE(marked(&e), QByteArray("    foo\n    |\nbar"));
        setMarked(&e, "    fo|o\nbar");
        e.insertLine(true);
        QCOMPARE(marked(&e), QByteArray("    |\n    foo\nbar"));
        // After an opening bracket, one level more; several carets.
        setMarked(&e, "if (x) {|\na|");
        e.insertLine(false);
        QCOMPARE(marked(&e), QByteArray("if (x) {\n    |\na\n|"));
        undo(&e);
        QCOMPARE(e.content(), QByteArray("if (x) {\na"));
    }

    void indentAndOutdent() {
        EditorView e;
        e.setIndentation(false, 2);
        setMarked(&e, "a|b\n[c\nd]");
        e.indentLines();
        QCOMPARE(e.content(), QByteArray("  ab\n  c\n  d"));
        e.outdentLines();
        QCOMPARE(e.content(), QByteArray("ab\nc\nd"));
    }

    // E-06
    void bracketsCloseThemselves() {
        EditorView e;
        setMarked(&e, "|");
        type(&e, "f(");
        QCOMPARE(marked(&e), QByteArray("f(|)"));
        type(&e, "a[");
        QCOMPARE(marked(&e), QByteArray("f(a[|])"));
        // Typing the closing bracket steps over it.
        type(&e, "1]");
        QCOMPARE(marked(&e), QByteArray("f(a[1]|)"));
        type(&e, ")");
        QCOMPARE(marked(&e), QByteArray("f(a[1])|"));
        // Not before a word.
        setMarked(&e, "|x");
        type(&e, "(");
        QCOMPARE(marked(&e), QByteArray("(|x"));
    }

    void quotesCloseThemselvesButNotApostrophes() {
        EditorView e;
        setMarked(&e, "s = |");
        type(&e, "\"");
        QCOMPARE(marked(&e), QByteArray("s = \"|\""));
        type(&e, "hi\"");
        QCOMPARE(marked(&e), QByteArray("s = \"hi\"|"));
        setMarked(&e, "don|");
        type(&e, "'t");
        QCOMPARE(marked(&e), QByteArray("don't|"));
    }

    void bracketsWrapTheSelection() {
        EditorView e;
        setMarked(&e, "a [bc] d [e]");
        type(&e, "(");
        QCOMPARE(marked(&e), QByteArray("a ([bc]) d ([e])"));
        undo(&e);
        QCOMPARE(e.content(), QByteArray("a bc d e"));
    }

    void backspaceDeletesAnEmptyPair() {
        EditorView e;
        setMarked(&e, "f(|) g{|}");
        QTest::keyClick(&e, Qt::Key_Backspace);
        QCOMPARE(marked(&e), QByteArray("f| g|"));
        // Not a pair: an ordinary Backspace.
        setMarked(&e, "f(|x)");
        QTest::keyClick(&e, Qt::Key_Backspace);
        QCOMPARE(marked(&e), QByteArray("f|x)"));
    }

    void autoCloseCanBeTurnedOff() {
        EditorView e;
        e.setAutoCloseBrackets(false);
        setMarked(&e, "|");
        type(&e, "(\"");
        QCOMPARE(marked(&e), QByteArray("(\"|"));
    }

    void enterBetweenBracketsStillIndents() {
        EditorView e;
        e.setLanguage(language("a.c"));
        setMarked(&e, "int f() |");
        type(&e, "{");
        QTest::keyClick(&e, Qt::Key_Return);
        QCOMPARE(marked(&e), QByteArray("int f() {\n    |\n}"));
    }

    void matchingBracket() {
        EditorView e;
        e.setLanguage(language("a.c"));
        setMarked(&e, "|f(a{1}, b) + c");
        QVERIFY(!e.goToMatchingBracket());
        setMarked(&e, "f|(a{1}, b) + c");
        QVERIFY(e.goToMatchingBracket());
        QCOMPARE(marked(&e), QByteArray("f(a{1}, b)| + c"));
        QVERIFY(e.goToMatchingBracket());
        QCOMPARE(marked(&e), QByteArray("f|(a{1}, b) + c"));
    }

    // E-07
    void folding() {
        EditorView e;
        e.setLanguage(language("a.c"));
        setMarked(&e, "int f() {\n    if (x) {\n        y();|\n    }\n}\nint g;\n");
        e.send(SCI_COLOURISE, 0, -1);
        QVERIFY(e.send(SCI_GETMARGINWIDTHN, 2) > 0);
        // The block around the caret.
        e.fold();
        QVERIFY(!e.send(SCI_GETFOLDEXPANDED, 1));
        QVERIFY(!e.send(SCI_GETLINEVISIBLE, 2));
        QVERIFY(e.send(SCI_GETLINEVISIBLE, 4));
        QCOMPARE(e.caretLine(), 2);  // the caret goes to the folded line
        e.fold();  // again: the block around that one
        QVERIFY(!e.send(SCI_GETFOLDEXPANDED, 0));
        QVERIFY(!e.send(SCI_GETLINEVISIBLE, 4));
        e.unfold();
        QVERIFY(e.send(SCI_GETFOLDEXPANDED, 0));
        e.unfoldAll();
        QVERIFY(e.send(SCI_GETLINEVISIBLE, 2));
        e.foldAll();
        QVERIFY(!e.send(SCI_GETFOLDEXPANDED, 0));
        QVERIFY(e.send(SCI_GETLINEVISIBLE, 5));
        e.unfoldAll();
        QVERIFY(e.send(SCI_GETLINEVISIBLE, 3));
    }

    // E-07: plain text (and languages without a lexer) folds by indentation; blank lines inside
    // a block do not end it (the one closing it folds with it, as in Python).
    void plainTextFoldsByIndentation() {
        EditorView e;
        e.setLanguage(LanguageRegistry::plainText());
        QVERIFY(e.send(SCI_GETMARGINWIDTHN, 2) > 0);
        setMarked(&e, "Shopping|\n  milk\n\n  eggs\n    brown\n\nWork\n\tcall\n");
        e.send(SCI_COLOURISE, 0, -1);
        QVERIFY(e.send(SCI_GETFOLDLEVEL, 0) & SC_FOLDLEVELHEADERFLAG);
        QVERIFY(e.send(SCI_GETFOLDLEVEL, 3) & SC_FOLDLEVELHEADERFLAG);  // eggs, over brown
        QVERIFY(!(e.send(SCI_GETFOLDLEVEL, 1) & SC_FOLDLEVELHEADERFLAG));
        e.fold();
        for (int line : {1, 2, 3, 4, 5}) QVERIFY2(!e.send(SCI_GETLINEVISIBLE, line), qPrintable(QString::number(line)));
        QVERIFY(e.send(SCI_GETLINEVISIBLE, 6));  // "Work"
        e.unfoldAll();
        e.foldAll();
        QVERIFY(!e.send(SCI_GETLINEVISIBLE, 7));  // the tab-indented line under "Work"
        e.unfoldAll();
        // Typing changes the folds: "milk" no longer indented ends the block at it.
        e.send(SCI_SETSEL, e.send(SCI_POSITIONFROMLINE, 1), e.send(SCI_POSITIONFROMLINE, 1) + 2);
        e.send(SCI_REPLACESEL, 0, reinterpret_cast<sptr_t>(""));
        e.send(SCI_COLOURISE, 0, -1);
        QVERIFY(!(e.send(SCI_GETFOLDLEVEL, 0) & SC_FOLDLEVELHEADERFLAG));
        QVERIFY(e.send(SCI_GETFOLDLEVEL, 1) & SC_FOLDLEVELHEADERFLAG);
    }

    void pythonFoldsByIndentation() {
        EditorView e;
        e.setLanguage(language("a.py"));
        setMarked(&e, "def f():\n    x = 1|\n    return x\n\ny = 2\n");
        e.send(SCI_COLOURISE, 0, -1);
        e.fold();
        QVERIFY(!e.send(SCI_GETLINEVISIBLE, 1));
        QVERIFY(!e.send(SCI_GETLINEVISIBLE, 2));
        QVERIFY(e.send(SCI_GETLINEVISIBLE, 4));
    }

    // The menus, their keys, and the setting.
    void menusAndKeys() {
        MainWindow w;
        struct Item {
            const char* path;
            QKeySequence keys;
        };
#ifdef Q_OS_MACOS
        const Qt::KeyboardModifiers control = Qt::MetaModifier;  // the Control key
#else
        const Qt::KeyboardModifiers control = Qt::ControlModifier;
#endif
        Q_UNUSED(control);
        const Item items[] = {
            {"Selection/Add Next Occurrence", QKeySequence(Qt::CTRL | Qt::Key_D)},
            {"Selection/Skip Occurrence", QKeySequence(Qt::CTRL | Qt::Key_K, Qt::CTRL | Qt::Key_D)},
            {"Selection/Split into Lines", QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_L)},
            {"Selection/Expand to Line", QKeySequence(Qt::CTRL | Qt::Key_L)},
            {"Edit/Line/Duplicate Line", QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_D)},
            {"Edit/Line/Join Lines", QKeySequence(Qt::CTRL | Qt::Key_J)},
            {"Edit/Line/Insert Line After", QKeySequence(Qt::CTRL | Qt::Key_Return)},
            {"Edit/Line/Indent", QKeySequence(Qt::CTRL | Qt::Key_BracketRight)},
            {"Edit/Code Folding/Unfold All", QKeySequence(Qt::CTRL | Qt::Key_K, Qt::CTRL | Qt::Key_J)},
        };
        for (const Item& item : items) {
            QAction* action = menuAction(&w, QString::fromLatin1(item.path));
            QVERIFY2(action, item.path);
            QCOMPARE(action->shortcut(), item.keys);
        }
        for (const char* path : {"Selection/Select All Occurrences", "Selection/Add Caret Above", "Selection/Add Caret Below",
                                 "Edit/Line/Delete Line", "Edit/Line/Move Line Up", "Edit/Line/Move Line Down",
                                 "Edit/Line/Unindent", "Edit/Line/Insert Line Before", "Edit/Code Folding/Fold",
                                 "Edit/Code Folding/Unfold", "Edit/Code Folding/Fold All", "Edit/Go to Matching Bracket"}) {
            QAction* action = menuAction(&w, QString::fromLatin1(path));
            QVERIFY2(action, path);
            QVERIFY2(!action->shortcut().isEmpty(), path);
        }
        // The keys reach the editor: Ctrl/Cmd+D, and not Scintilla's own "duplicate".
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        // Window shortcuts need an active window (the tests run offscreen, where it always is).
        if (!QTest::qWaitForWindowActive(&w)) QSKIP("the window cannot become active on this desktop");
        EditorView* e = w.currentDocument()->editor();
        e->setFocus();
        setMarked(e, "a| a");
        QTest::keyClick(e, Qt::Key_D, Qt::ControlModifier);
        QCOMPARE(marked(e), QByteArray("[a] a"));
        QTest::keyClick(e, Qt::Key_D, Qt::ControlModifier);
        QCOMPARE(marked(e), QByteArray("[a] [a]"));
        // A two-key shortcut.
        setMarked(e, "x\ny|");
        QTest::keyClick(e, Qt::Key_K, Qt::ControlModifier);
        QTest::keyClick(e, Qt::Key_J, Qt::ControlModifier);
        QCOMPARE(marked(e), QByteArray("x\ny|"));  // unfold all: nothing to unfold, nothing typed
        // Through the menu.
        setMarked(e, "one|\ntwo");
        menuAction(&w, QStringLiteral("Edit/Line/Move Line Down"))->trigger();
        QCOMPARE(marked(e), QByteArray("two\none|"));
    }

    void autoCloseSetting() {
        DocumentTab tab;
        QVERIFY(tab.editor()->autoCloseBrackets());
        QStringList problems;
        const auto settings = plumacode::Settings::fromJsonc(R"({"autoCloseBrackets": false})", plumacode::Settings::defaults(), &problems);
        QVERIFY(settings && problems.isEmpty());
        tab.applySettings(*settings, plumacode::Theme::builtin(false), 0);
        QVERIFY(!tab.editor()->autoCloseBrackets());
    }
};

QTEST_MAIN(TestSublimeEdit)
#include "tst_sublimeedit.moc"

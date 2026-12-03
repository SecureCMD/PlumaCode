// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Editing and searching (phase 2, block 3): undo (E-01), indentation (E-03), comments (E-04),
// find and replace (B-01), go to line (B-02) and highlighting of the L-01 languages.

#include <QAction>
#include <QElapsedTimer>
#include <QSignalSpy>
#include <QDir>
#include <QFile>
#include <QLineEdit>
#include <QMenuBar>
#include <QTemporaryDir>
#include <QTest>

#include <Scintilla.h>

#include "editor/EditorView.h"
#include "ui/DocumentTab.h"
#include "ui/FindBar.h"
#include "ui/GoToLineBar.h"
#include "ui/MainWindow.h"

namespace {

QByteArray text(const EditorView* e) {
    return e->content();
}

// Sets the text; "|" marks the caret, or "[" and "]" a selection (anchor at "[").
void setText(EditorView* e, QByteArray marked) {
    const qsizetype caret = marked.indexOf('|');
    qsizetype anchor = marked.indexOf('[');
    qsizetype end = -1;
    if (caret >= 0) {
        marked.remove(caret, 1);
    } else if (anchor >= 0) {
        marked.remove(anchor, 1);
        end = marked.indexOf(']');
        marked.remove(end, 1);
    }
    e->setContent(marked);
    if (caret >= 0) e->send(SCI_SETEMPTYSELECTION, caret);
    else if (anchor >= 0) e->send(SCI_SETSEL, anchor, end);
}

// The text with the main selection marked as setText() takes it.
QByteArray marked(const EditorView* e) {
    QByteArray t = text(e);
    const auto anchor = e->send(SCI_GETANCHOR);
    const auto caret = e->send(SCI_GETCURRENTPOS);
    if (anchor == caret) return t.insert(caret, '|');
    const auto start = std::min(anchor, caret);
    const auto end = std::max(anchor, caret);
    return t.insert(end, ']').insert(start, '[');
}

void key(EditorView* e, Qt::Key k, Qt::KeyboardModifiers mods = Qt::NoModifier) {
    QTest::keyClick(e, k, mods);
}

void type(EditorView* e, const char* s) {
    QTest::keyClicks(e, QString::fromUtf8(s));
}

Language language(const char* file) {
    return LanguageRegistry::forPath(QString::fromLatin1(file));
}

QAction* menuAction(QMainWindow* w, const QString& menu, const QString& action) {
    for (QAction* m : w->menuBar()->actions()) {
        if (m->text().remove(u'&') != menu || !m->menu()) continue;
        for (QAction* a : m->menu()->actions())
            if (a->text().remove(u'&') == action) return a;
    }
    return nullptr;
}

bool writeFile(const QString& path, const QByteArray& bytes) {
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
}

}  // namespace

class TestEditCommands : public QObject {
    Q_OBJECT

private slots:
    // E-01
    void undoIsUnlimited() {
        EditorView e;
        e.setContent({});
        for (int i = 0; i < 3000; ++i) {
            e.send(SCI_INSERTTEXT, e.send(SCI_GETLENGTH), reinterpret_cast<sptr_t>("x"));
            e.send(SCI_GOTOPOS, 0);  // so that the insertions are separate steps
        }
        QCOMPARE(e.send(SCI_GETLENGTH), 3000);
        int undos = 0;
        while (e.send(SCI_CANUNDO)) {
            e.send(SCI_UNDO);
            ++undos;
        }
        QCOMPARE(e.send(SCI_GETLENGTH), 0);
        QVERIFY(undos >= 1);
        while (e.send(SCI_CANREDO)) e.send(SCI_REDO);
        QCOMPARE(e.send(SCI_GETLENGTH), 3000);
    }

    void undoGoesBackPastASave() {
        QTemporaryDir dir;
        DocumentTab tab;
        const QString path = dir.filePath(QStringLiteral("a.txt"));
        QVERIFY(writeFile(path, "one\n"));
        QCOMPARE(tab.load(path), DocumentTab::LoadResult::Ok);
        EditorView* e = tab.editor();
        e->send(SCI_DOCUMENTEND);
        e->send(SCI_REPLACESEL, 0, reinterpret_cast<sptr_t>("two\n"));
        QCOMPARE(tab.save(path), DocumentTab::SaveResult::Ok);
        QVERIFY(!tab.isModified());
        e->send(SCI_UNDO);
        QCOMPARE(text(e), QByteArray("one\n"));
        QVERIFY(tab.isModified());
        e->send(SCI_REDO);
        QVERIFY(!tab.isModified());  // back at the save point
    }

    // E-31: brackets coloured by depth, a pair in one colour; those in strings and comments
    // are not counted, one without a pair is red; far down a long file the depth is still right.
    void bracketPairColours() {
        constexpr int kIndicator = INDICATOR_CONTAINER + 4;
        EditorView e;
        e.resize(600, 400);
        e.setLanguage(language("a.cpp"));
        plumacode::Theme theme = plumacode::Theme::builtin(true);
        theme.editor.brackets = {0x111111, 0x222222, 0x333333};
        theme.editor.unmatchedBracket = 0xFF0000;
        e.setAppearance(theme, QString(), 13);
        const QByteArray text = "f(a[{b}], \"(\") // )\n}\n";
        e.setContent(text);
        e.show();
        QVERIFY(QTest::qWaitForWindowExposed(&e));
        auto colourAt = [&e](qsizetype at) -> int {
            if (!e.send(SCI_INDICATORVALUEAT, kIndicator, at) || !e.send(SCI_INDICATORALLONFOR, at)) return -1;
            const int bgr = int(e.send(SCI_INDICATORVALUEAT, kIndicator, at) & 0xFFFFFF);
            return ((bgr & 0xFF) << 16) | (bgr & 0xFF00) | ((bgr >> 16) & 0xFF);
        };
        QTRY_COMPARE(colourAt(text.indexOf('(')), 0x111111);
        QCOMPARE(colourAt(text.indexOf('[')), 0x222222);
        QCOMPARE(colourAt(text.indexOf('{')), 0x333333);
        QCOMPARE(colourAt(text.indexOf('}')), 0x333333);
        QCOMPARE(colourAt(text.indexOf(']')), 0x222222);
        QCOMPARE(colourAt(text.indexOf(')')), 0x111111);
        QCOMPARE(colourAt(text.indexOf("\"(") + 1), -1);  // in a string
        QCOMPARE(colourAt(text.indexOf("// )") + 3), -1);   // in a comment
        QCOMPARE(colourAt(text.lastIndexOf('}')), 0xFF0000);  // no pair

        // Far down: the depth from the lines above, which are not on screen.
        QByteArray longText = "{\n";
        for (int i = 0; i < 2000; ++i) longText += "  call(x);\n";
        longText += "  last(y);\n}\n";
        e.setContent(longText);
        e.send(SCI_GOTOLINE, 2001);
        e.send(SCI_SCROLLCARET);
        const qsizetype last = longText.indexOf("last(") + 4;
        QTRY_COMPARE(colourAt(last), 0x222222);
        QCOMPARE(colourAt(longText.lastIndexOf('}')), 0x111111);
        // An edit above changes it: one bracket more opened at the start.
        e.send(SCI_INSERTTEXT, 0, reinterpret_cast<sptr_t>("("));
        QTRY_COMPARE(colourAt(last + 1), 0x333333);

        // Off: no colours.
        e.setBracketPairColours(false);
        QCOMPARE(colourAt(last + 1), -1);
    }

    // E-03
    void enterKeepsTheIndentation() {
        EditorView e;
        e.setLanguage(language("a.cpp"));
        setText(&e, "    foo();|");
        key(&e, Qt::Key_Return);
        QCOMPARE(marked(&e), QByteArray("    foo();\n    |"));
        // One undo takes back the new line and its indentation.
        e.send(SCI_UNDO);
        QCOMPARE(marked(&e), QByteArray("    foo();|"));
    }

    void enterAfterAnOpeningBracketIndents() {
        EditorView e;
        e.setLanguage(language("a.cpp"));
        setText(&e, "  if (x) {|");
        key(&e, Qt::Key_Return);
        QCOMPARE(marked(&e), QByteArray("  if (x) {\n      |"));  // 4 spaces per level by default

        setText(&e, "f(|)");
        key(&e, Qt::Key_Return);
        QCOMPARE(marked(&e), QByteArray("f(\n    |\n)"));

        setText(&e, "a = {|}");
        key(&e, Qt::Key_Return);
        QCOMPARE(marked(&e), QByteArray("a = {\n    |\n}"));
    }

    void enterAfterAColonInPython() {
        EditorView e;
        e.setLanguage(language("a.py"));
        e.setIndentation(false, 4);
        setText(&e, "def f():|");
        key(&e, Qt::Key_Return);
        QCOMPARE(marked(&e), QByteArray("def f():\n    |"));
        setText(&e, "# note:|");
        key(&e, Qt::Key_Return);
        QCOMPARE(marked(&e), QByteArray("# note:\n|"));
        // Not in other languages.
        e.setLanguage(language("a.yaml"));
        setText(&e, "key:|");
        key(&e, Qt::Key_Return);
        QCOMPARE(marked(&e), QByteArray("key:\n|"));
    }

    void enterUsesTabsInATabFile() {
        EditorView e;
        e.setIndentation(true, 4);
        setText(&e, "\tif {|");
        key(&e, Qt::Key_Return);
        QCOMPARE(marked(&e), QByteArray("\tif {\n\t\t|"));
    }

    void enterIndentsEveryCaret() {
        EditorView e;
        e.setContent("  a\n    b\n");
        e.send(SCI_SETEMPTYSELECTION, 3);    // end of "  a"
        e.send(SCI_ADDSELECTION, 9, 9);      // end of "    b"
        QCOMPARE(e.send(SCI_GETSELECTIONS), 2);
        key(&e, Qt::Key_Return);
        QCOMPARE(text(&e), QByteArray("  a\n  \n    b\n    \n"));
        QCOMPARE(e.send(SCI_GETSELECTIONS), 2);
        QCOMPARE(e.send(SCI_GETSELECTIONNCARET, 0), 6);
        QCOMPARE(e.send(SCI_GETSELECTIONNCARET, 1), 17);
    }

    void closingBracketOutdents() {
        EditorView e;
        e.setLanguage(language("a.cpp"));
        setText(&e, "  if (x) {\n      y;\n      |");
        type(&e, "}");
        QCOMPARE(marked(&e), QByteArray("  if (x) {\n      y;\n  }|"));
        e.send(SCI_UNDO);
        QCOMPARE(marked(&e), QByteArray("  if (x) {\n      y;\n      |"));
        // Not when there is text before it on the line.
        setText(&e, "{\n    f(|");
        type(&e, ")");
        QCOMPARE(marked(&e), QByteArray("{\n    f()|"));
    }

    void backspaceRemovesALevel() {
        EditorView e;
        setText(&e, "        |");
        key(&e, Qt::Key_Backspace);
        QCOMPARE(marked(&e), QByteArray("    |"));
    }

    void indentationIsDetectedOnOpen() {
        QTemporaryDir dir;
        const QString tabs = dir.filePath(QStringLiteral("tabs.c"));
        const QString two = dir.filePath(QStringLiteral("two.js"));
        const QString flat = dir.filePath(QStringLiteral("flat.txt"));
        QVERIFY(writeFile(tabs, "int f() {\n\treturn 0;\n}\n"));
        QVERIFY(writeFile(two, "function f() {\n  if (a) {\n    b();\n  }\n}\n"));
        QVERIFY(writeFile(flat, "a\nb\n"));
        DocumentTab tab;
        QCOMPARE(tab.load(tabs), DocumentTab::LoadResult::Ok);
        QVERIFY(tab.editor()->usesTabs());
        QCOMPARE(tab.load(two), DocumentTab::LoadResult::Ok);
        QVERIFY(!tab.editor()->usesTabs());
        QCOMPARE(tab.editor()->indentWidth(), 2);
        // A reload keeps what the user chose.
        tab.editor()->setIndentation(false, 8);
        QCOMPARE(tab.reload(), DocumentTab::LoadResult::Ok);
        QCOMPARE(tab.editor()->indentWidth(), 8);
        // A file that does not tell keeps the defaults of a new tab.
        DocumentTab fresh;
        QCOMPARE(fresh.load(flat), DocumentTab::LoadResult::Ok);
        QVERIFY(!fresh.editor()->usesTabs());
        QCOMPARE(fresh.editor()->indentWidth(), 4);
    }

    void indentationIsDetectedInTheBackground() {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("big.go"));
        QByteArray content = "package main\n";
        while (content.size() < 300000) content += "func f() {\n\tx := 1\n}\n";
        QVERIFY(writeFile(path, content));
        const qint64 threshold = DocumentTab::backgroundLoadThreshold();
        DocumentTab::setBackgroundLoadThreshold(1000);
        DocumentTab tab;
        QSignalSpy finished(&tab, &DocumentTab::loadFinished);
        QCOMPARE(tab.load(path), DocumentTab::LoadResult::Loading);
        QVERIFY(finished.wait(10000));
        DocumentTab::setBackgroundLoadThreshold(threshold);
        QVERIFY(tab.editor()->usesTabs());
    }

    void shebangSetsTheLanguage() {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("deploy"));
        QVERIFY(writeFile(path, "#!/usr/bin/env bash\necho hi\n"));
        DocumentTab tab;
        QCOMPARE(tab.load(path), DocumentTab::LoadResult::Ok);
        QCOMPARE(tab.language().name, QStringLiteral("Shell"));
    }

    // E-04
    void toggleLineComment_data() {
        QTest::addColumn<QString>("file");
        QTest::addColumn<QByteArray>("before");
        QTest::addColumn<QByteArray>("after");
        QTest::newRow("caret") << "a.cpp" << QByteArray("  int |a;\n") << QByteArray("  // int |a;\n");
        QTest::newRow("uncomment") << "a.cpp" << QByteArray("  // int |a;\n") << QByteArray("  int |a;\n");
        QTest::newRow("uncomment without space") << "a.cpp" << QByteArray("//x|\n") << QByteArray("x|\n");
        QTest::newRow("caret at line start") << "a.cpp" << QByteArray("|x\n") << QByteArray("// |x\n");
        // Markers line up at the smallest indentation; blank lines stay as they are.
        QTest::newRow("block of lines") << "a.cpp" << QByteArray("[  a\n\n    b\n]c\n")
                                        << QByteArray("[  // a\n\n  //   b\n]c\n");
        QTest::newRow("uncomment block") << "a.cpp" << QByteArray("[  // a\n\n  //   b\n]c\n")
                                         << QByteArray("[  a\n\n    b\n]c\n");
        // Some lines commented, some not: everything gets commented.
        QTest::newRow("mixed") << "a.cpp" << QByteArray("[// a\nb]\n") << QByteArray("[// // a\n// b]\n");
        QTest::newRow("python") << "a.py" << QByteArray("x = |1\n") << QByteArray("# x = |1\n");
        QTest::newRow("sql") << "a.sql" << QByteArray("select |1;") << QByteArray("-- select |1;");
        QTest::newRow("empty line") << "a.sh" << QByteArray("|") << QByteArray("# |");
        QTest::newRow("tabs") << "a.go" << QByteArray("\t[a\n\t\tb]") << QByteArray("\t[// a\n\t// \tb]");
    }

    void toggleLineComment() {
        QFETCH(QString, file);
        QFETCH(QByteArray, before);
        QFETCH(QByteArray, after);
        EditorView e;
        e.setLanguage(LanguageRegistry::forPath(file));
        setText(&e, before);
        QVERIFY(e.toggleComment());
        QCOMPARE(marked(&e), after);
        // One undo step.
        e.send(SCI_UNDO);
        QByteArray plain = before;
        plain.replace("|", "").replace("[", "").replace("]", "");
        QCOMPARE(text(&e), plain);
    }

    void toggleBlockComment_data() {
        QTest::addColumn<QString>("file");
        QTest::addColumn<QByteArray>("before");
        QTest::addColumn<QByteArray>("after");
        QTest::newRow("html line") << "a.html" << QByteArray("  <p>|hi</p>\n") << QByteArray("  <!-- <p>|hi</p> -->\n");
        QTest::newRow("html uncomment") << "a.html" << QByteArray("  <!-- <p>|hi</p> -->\n") << QByteArray("  <p>|hi</p>\n");
        QTest::newRow("css selection") << "a.css" << QByteArray("a { [color: red;] }") << QByteArray("a { [/* color: red; */] }");
        QTest::newRow("css unselect") << "a.css" << QByteArray("a { [/* color: red; */] }") << QByteArray("a { [color: red;] }");
        QTest::newRow("markdown") << "a.md" << QByteArray("|Draft") << QByteArray("<!-- |Draft -->");
        QTest::newRow("xml tight") << "a.xml" << QByteArray("[<!--x-->]") << QByteArray("[x]");
    }

    void toggleBlockComment() {
        QFETCH(QString, file);
        QFETCH(QByteArray, before);
        QFETCH(QByteArray, after);
        EditorView e;
        e.setLanguage(LanguageRegistry::forPath(file));
        setText(&e, before);
        QVERIFY(e.toggleComment());
        QCOMPARE(marked(&e), after);
    }

    void plainTextHasNoComments() {
        EditorView e;
        setText(&e, "a|");
        QVERIFY(!e.toggleComment());
        QCOMPARE(marked(&e), QByteArray("a|"));
    }

    void commentEveryCaret() {
        EditorView e;
        e.setLanguage(language("a.rs"));
        e.setContent("a\nb\nc\n");
        e.send(SCI_SETEMPTYSELECTION, 0);
        e.send(SCI_ADDSELECTION, 4, 4);  // "c"
        QVERIFY(e.toggleComment());
        QCOMPARE(text(&e), QByteArray("// a\nb\n// c\n"));
        QCOMPARE(e.send(SCI_GETSELECTIONS), 2);
    }

    void toggleCommentShortcut() {
        MainWindow w;
        QAction* action = menuAction(&w, QStringLiteral("Edit"), QStringLiteral("Toggle Comment"));
        QVERIFY(action);
        QCOMPARE(action->shortcut(), QKeySequence(Qt::CTRL | Qt::Key_Slash));
        EditorView* e = w.currentDocument()->editor();
        w.currentDocument()->setLanguage(language("a.py"));
        setText(e, "x|");
        action->trigger();
        QCOMPARE(text(e), QByteArray("# x"));
        // Scintilla's own Ctrl+/ (word part left) is gone.
        setText(e, "ab_cd|");
        key(e, Qt::Key_Slash, Qt::ControlModifier);
        QCOMPARE(marked(e), QByteArray("ab_cd|"));
    }

    // B-02
    void goToLine() {
        EditorView e;
        e.setContent("one\n\ttwo\nthree\n");
        e.goToLine(2);
        QCOMPARE(e.caretLine(), 2);
        QCOMPARE(e.caretColumn(), 1);
        e.goToLine(3, 3);
        QCOMPARE(e.send(SCI_GETCURRENTPOS), 11);  // "th|ree"
        e.goToLine(2, 5);
        QCOMPARE(marked(&e), QByteArray("one\n\t|two\nthree\n"));  // a tab is 4 columns wide
        e.goToLine(100);
        QCOMPARE(e.caretLine(), 4);
        e.goToLine(0);
        QCOMPARE(e.caretLine(), 1);
    }

    void goToLineBarParses() {
        using P = std::pair<qsizetype, qsizetype>;
        QCOMPARE(GoToLineBar::parse(QStringLiteral("12")), P(12, 1));
        QCOMPARE(GoToLineBar::parse(QStringLiteral("12:7")), P(12, 7));
        QCOMPARE(GoToLineBar::parse(QStringLiteral(":12")), P(12, 1));
        QCOMPARE(GoToLineBar::parse(QStringLiteral("12:")), P(12, 1));
        QCOMPARE(GoToLineBar::parse(QStringLiteral("")), P(0, 0));
        QCOMPARE(GoToLineBar::parse(QStringLiteral("0")), P(0, 0));
        QCOMPARE(GoToLineBar::parse(QStringLiteral("a")), P(0, 0));
    }

    void goToLineBarPreviewsAndCancels() {
        MainWindow w;
        w.show();
        EditorView* e = w.currentDocument()->editor();
        QByteArray content;
        for (int i = 1; i <= 500; ++i) content += "line " + QByteArray::number(i) + "\n";
        e->setContent(content);
        e->goToLine(10, 3);
        QAction* action = menuAction(&w, QStringLiteral("Find"), QStringLiteral("Go to Line…"));
        QVERIFY(action);
#ifdef Q_OS_MACOS
        QCOMPARE(action->shortcut(), QKeySequence(Qt::META | Qt::Key_G));
#else
        QCOMPARE(action->shortcut(), QKeySequence(Qt::CTRL | Qt::Key_G));
#endif
        action->trigger();
        GoToLineBar* bar = w.goToLineBar();
        QVERIFY(bar->isVisible());
        QTest::keyClicks(bar->field(), QStringLiteral("300"));
        QCOMPARE(e->caretLine(), 300);  // the editor follows
        QVERIFY(e->send(SCI_GETFIRSTVISIBLELINE) > 200);
        QTest::keyClick(bar->field(), Qt::Key_Escape);
        QVERIFY(!bar->isVisible());
        QCOMPARE(e->caretLine(), 10);
        QCOMPARE(e->caretColumn(), 3);

        action->trigger();
        QTest::keyClicks(bar->field(), QStringLiteral("42:4"));
        QTest::keyClick(bar->field(), Qt::Key_Return);
        QVERIFY(!bar->isVisible());
        QCOMPARE(e->caretLine(), 42);
        QCOMPARE(e->caretColumn(), 4);
    }

    // B-01
    void findAsYouType() {
        MainWindow w;
        w.show();
        EditorView* e = w.currentDocument()->editor();
        setText(e, "alpha beta\nbeta |gamma beta\n");
        FindBar* bar = w.findBar();
        bar->showFind();
        QVERIFY(bar->isVisible());
        QVERIFY(!bar->isReplaceShown());
        QTest::keyClicks(bar->findField(), QStringLiteral("beta"));
        // From the caret on.
        QCOMPARE(marked(e), QByteArray("alpha beta\nbeta gamma [beta]\n"));
        QCOMPARE(bar->status(), QStringLiteral("3 of 3"));
        QTest::keyClick(bar->findField(), Qt::Key_Return);  // wraps around
        QCOMPARE(marked(e), QByteArray("alpha [beta]\nbeta gamma beta\n"));
        QCOMPARE(bar->status(), QStringLiteral("1 of 3"));
        QTest::keyClick(bar->findField(), Qt::Key_Return, Qt::ShiftModifier);
        QCOMPARE(bar->status(), QStringLiteral("3 of 3"));
        QTest::keyClicks(bar->findField(), QStringLiteral("x"));
        QCOMPARE(bar->status(), QStringLiteral("No results"));
        QTest::keyClick(bar->findField(), Qt::Key_Escape);
        QVERIFY(!bar->isVisible());
    }

    void findSeedsFromTheSelection() {
        MainWindow w;
        w.show();
        EditorView* e = w.currentDocument()->editor();
        setText(e, "a [needle] b needle");
        QAction* find = menuAction(&w, QStringLiteral("Find"), QStringLiteral("Find…"));
        QVERIFY(find);
        QCOMPARE(find->shortcut(), QKeySequence(QKeySequence::Find));
        find->trigger();
        QCOMPARE(w.findBar()->findField()->text(), QStringLiteral("needle"));
        QCOMPARE(w.findBar()->status(), QStringLiteral("1 of 2"));
        // Find Next works with the bar closed.
        w.findBar()->close();
        menuAction(&w, QStringLiteral("Find"), QStringLiteral("Find Next"))->trigger();
        QCOMPARE(marked(e), QByteArray("a needle b [needle]"));
        // A selection over several lines is not used.
        setText(e, "[a\nb]");
        find->trigger();
        QCOMPARE(w.findBar()->findField()->text(), QStringLiteral("needle"));
    }

    void findOptions() {
        MainWindow w;
        w.show();
        EditorView* e = w.currentDocument()->editor();
        setText(e, "|Cat cat category x12 y345");
        FindBar* bar = w.findBar();
        bar->showFind();
        QTest::keyClicks(bar->findField(), QStringLiteral("cat"));
        QCOMPARE(bar->status(), QStringLiteral("1 of 3"));
        bar->setOptions({false, true, false});
        QCOMPARE(bar->status(), QStringLiteral("1 of 2"));
        QCOMPARE(marked(e), QByteArray("Cat [cat] category x12 y345"));
        bar->setOptions({false, true, true});
        QCOMPARE(bar->status(), QStringLiteral("1 of 1"));
        bar->findField()->clear();
        bar->setOptions({true, false, false});
        QTest::keyClicks(bar->findField(), QStringLiteral("\\d+"));
        QCOMPARE(bar->status(), QStringLiteral("1 of 2"));
        QTest::keyClicks(bar->findField(), QStringLiteral("("));
        QVERIFY2(bar->status().startsWith(QStringLiteral("Invalid")), qPrintable(bar->status()));
        QCOMPARE(bar->findField()->property("state").toByteArray(), QByteArray("error"));
    }

    void findMarksMatchesOnScreen() {
        MainWindow w;
        w.show();
        EditorView* e = w.currentDocument()->editor();
        setText(e, "|x a x b x");
        FindBar* bar = w.findBar();
        bar->showFind();
        QTest::keyClicks(bar->findField(), QStringLiteral("x"));
        auto marks = [e] {
            QList<sptr_t> starts;
            for (sptr_t pos = 0; pos < e->send(SCI_GETLENGTH); ++pos)
                if (e->send(SCI_INDICATORVALUEAT, INDICATOR_CONTAINER, pos) && (pos == 0 || !e->send(SCI_INDICATORVALUEAT, INDICATOR_CONTAINER, pos - 1)))
                    starts.append(pos);
            return starts;
        };
        QCOMPARE(marks(), (QList<sptr_t>{0, 4, 8}));
        bar->close();
        QVERIFY(marks().isEmpty());
    }

    // E-09: #RRGGBB codes on their colour, with black or white text; updated as they are typed.
    void colourCodes() {
        MainWindow w;
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        EditorView* e = w.currentDocument()->editor();
        setText(e, "a { color: #FF0000; border: #00ff00 #12345; background: #000080; fill: #fff; stroke: #0000FF00; } /* #123 */|");
        QApplication::processEvents();
        const int back = INDICATOR_CONTAINER + 2;
        const int fore = INDICATOR_CONTAINER + 3;
        const QByteArray t = text(e);
        const sptr_t red = t.indexOf("#FF0000");
        const sptr_t green = t.indexOf("#00ff00");
        QCOMPARE(e->send(SCI_INDICATORVALUEAT, back, red), SC_INDICVALUEBIT | 0x0000FF);  // Scintilla's BGR
        QCOMPARE(e->send(SCI_INDICATORSTART, back, red + 3), red);
        QCOMPARE(e->send(SCI_INDICATOREND, back, red), red + 7);
        QCOMPARE(e->send(SCI_INDICATORVALUEAT, fore, red), SC_INDICVALUEBIT | 0x000000);  // black on red
        QCOMPARE(e->send(SCI_INDICATORVALUEAT, fore, t.indexOf("#000080")), SC_INDICVALUEBIT | 0xFFFFFF);  // white on navy
        QCOMPARE(e->send(SCI_INDICATORVALUEAT, back, green), SC_INDICVALUEBIT | 0x00FF00);
        QCOMPARE(e->send(SCI_INDICATORVALUEAT, fore, green), SC_INDICVALUEBIT | 0x000000);  // black on green
        QCOMPARE(e->send(SCI_INDICATORVALUEAT, back, t.indexOf("#12345")), 0);
        QCOMPARE(e->send(SCI_INDICATORVALUEAT, back, t.indexOf("#fff")), SC_INDICVALUEBIT | 0xFFFFFF);
        QCOMPARE(e->send(SCI_INDICATOREND, back, t.indexOf("#fff")), t.indexOf("#fff") + 4);
        QCOMPARE(e->send(SCI_INDICATORVALUEAT, back, t.indexOf("#123")), 0);  // an issue, not a colour
        // Fully transparent: the editor's background shows.
        const sptr_t bgBgr = e->send(SCI_STYLEGETBACK, STYLE_DEFAULT);
        QCOMPARE(e->send(SCI_INDICATORVALUEAT, back, t.indexOf("#0000FF00")), SC_INDICVALUEBIT | bgBgr);
        // Typing changes them: one more digit makes a code of the short one; a letter in the red one, none.
        e->send(SCI_GOTOPOS, t.indexOf("#12345") + 6);
        type(e, "6");
        QApplication::processEvents();
        QCOMPARE(e->send(SCI_INDICATORVALUEAT, back, t.indexOf("#12345")), SC_INDICVALUEBIT | 0x563412);
        e->send(SCI_GOTOPOS, red + 3);
        type(e, "x");
        QApplication::processEvents();
        QCOMPARE(e->send(SCI_INDICATORVALUEAT, back, red), 0);
    }

    void replace() {
        MainWindow w;
        w.show();
        EditorView* e = w.currentDocument()->editor();
        setText(e, "|one two one two one");
        QAction* action = menuAction(&w, QStringLiteral("Find"), QStringLiteral("Replace…"));
        QVERIFY(action);
        action->trigger();
        FindBar* bar = w.findBar();
        QVERIFY(bar->isReplaceShown());
        QTest::keyClicks(bar->findField(), QStringLiteral("one"));
        QTest::keyClicks(bar->replaceField(), QStringLiteral("1"));
        QTest::keyClick(bar->replaceField(), Qt::Key_Return);  // replaces the selected match
        QCOMPARE(marked(e), QByteArray("1 two [one] two one"));
        QVERIFY(bar->replaceNext());
        QCOMPARE(marked(e), QByteArray("1 two 1 two [one]"));
        // Replace All is one undo step.
        bar->findField()->setText(QStringLiteral("two"));
        bar->replaceField()->setText(QStringLiteral("2"));
        QCOMPARE(bar->replaceAll(), 2);
        QCOMPARE(text(e), QByteArray("1 2 1 2 one"));
        e->send(SCI_UNDO);
        QCOMPARE(text(e), QByteArray("1 two 1 two one"));
    }

    void replaceWithGroups() {
        MainWindow w;
        w.show();
        EditorView* e = w.currentDocument()->editor();
        setText(e, "|f(a, b)\nf(cc, dd)\n");
        FindBar* bar = w.findBar();
        bar->showReplace();
        bar->setOptions({true, true, false});
        bar->findField()->setText(QStringLiteral("f\\((\\w+), (\\w+)\\)"));
        bar->replaceField()->setText(QStringLiteral("g($2, \\1)"));
        QCOMPARE(bar->replaceAll(), 2);
        QCOMPARE(text(e), QByteArray("g(b, a)\ng(dd, cc)\n"));
    }

    void findAllSelectsEveryMatch() {
        MainWindow w;
        w.show();
        EditorView* e = w.currentDocument()->editor();
        setText(e, "|ab xx ab yy ab");
        FindBar* bar = w.findBar();
        bar->showFind();
        QTest::keyClicks(bar->findField(), QStringLiteral("ab"));
        QTest::keyClick(bar->findField(), Qt::Key_Return, Qt::AltModifier);
        QVERIFY(!bar->isVisible());
        QCOMPARE(e->send(SCI_GETSELECTIONS), 3);
        type(e, "Z");  // typing goes to every selection
        QCOMPARE(text(e), QByteArray("Z xx Z yy Z"));
    }

    void findFollowsTheCurrentTab() {
        MainWindow w;
        w.show();
        EditorView* first = w.currentDocument()->editor();
        setText(first, "|apple apple");
        FindBar* bar = w.findBar();
        bar->showFind();
        QTest::keyClicks(bar->findField(), QStringLiteral("apple"));
        QCOMPARE(bar->status(), QStringLiteral("1 of 2"));
        DocumentTab* second = w.newDocument();
        QCOMPARE(bar->target(), static_cast<TextTarget*>(second->editor()));
        setText(second->editor(), "|apple");
        QVERIFY(bar->findNext());
        QCOMPARE(bar->status(), QStringLiteral("1 of 1"));
        // The other editor lost its marks.
        QCOMPARE(first->send(SCI_INDICATOREND, INDICATOR_CONTAINER, 0), 0);
    }

    void findInALargeDocumentDoesNotBlock() {
        MainWindow w;
        w.show();
        EditorView* e = w.currentDocument()->editor();
        QByteArray content;
        content.reserve(40 << 20);
        while (content.size() < (40 << 20)) content += "some text in a long document, line after line\n";
        content += "needle\n";
        e->setContent(content);
        FindBar* bar = w.findBar();
        bar->showFind();
        bar->setOptions({true, false, false});
        QElapsedTimer timer;
        timer.start();
        QTest::keyClicks(bar->findField(), QStringLiteral("ne+dle"));
        const qint64 perKey = timer.elapsed() / 6;
        qInfo("search as you type in 40 MB: %lld ms per key", perKey);
        QVERIFY2(perKey < 250, qPrintable(QStringLiteral("%1 ms per key").arg(perKey)));
        // Enter searches the whole document.
        timer.restart();
        QVERIFY(bar->findNext());
        qInfo("find next across 40 MB: %lld ms", timer.elapsed());
        QCOMPARE(e->caretLine(), int(e->lineCount() - 1));
    }

    // L-01: every listed language opens with highlighting.
    void languagesAreHighlighted_data() {
        QTest::addColumn<QString>("file");
        QTest::addColumn<QByteArray>("code");
        QTest::newRow("Markdown") << "a.md" << QByteArray("# Title\n\nSome *em* and `code`.\n");
        QTest::newRow("JSON") << "a.json" << QByteArray("{\"a\": [1, true, \"s\"]}\n");
        QTest::newRow("YAML") << "a.yaml" << QByteArray("# c\nkey: value\nn: 3\n");
        QTest::newRow("TOML") << "a.toml" << QByteArray("[section]\nkey = \"v\"\nn = 1\nok = true\n");
        QTest::newRow("HTML") << "a.html" << QByteArray("<p class=\"x\">hi<!-- c --></p>\n");
        QTest::newRow("CSS") << "a.css" << QByteArray("a { color: red; } /* c */\n");
        QTest::newRow("JavaScript") << "a.js" << QByteArray("const a = \"s\"; // c\n");
        QTest::newRow("TypeScript") << "a.ts" << QByteArray("let a: number = 1; // c\n");
        QTest::newRow("Python") << "a.py" << QByteArray("def f():\n    return 'x'  # c\n");
        QTest::newRow("Rust") << "a.rs" << QByteArray("fn main() { let s = \"x\"; } // c\n");
        QTest::newRow("Go") << "a.go" << QByteArray("func main() { s := \"x\" } // c\n");
        QTest::newRow("C") << "a.c" << QByteArray("int main(void) { return 0; } /* c */\n");
        QTest::newRow("C++") << "a.cpp" << QByteArray("#include <x>\nauto s = \"x\"; // c\n");
        QTest::newRow("Java") << "a.java" << QByteArray("class A { String s = \"x\"; } // c\n");
        QTest::newRow("Shell") << "a.sh" << QByteArray("if [ -f x ]; then echo \"y\"; fi # c\n");
        QTest::newRow("SQL") << "a.sql" << QByteArray("select 'x' from t; -- c\n");
        QTest::newRow("XML") << "a.xml" << QByteArray("<?xml version=\"1.0\"?><a b=\"c\"><!-- c --></a>\n");
    }

    void languagesAreHighlighted() {
        QFETCH(QString, file);
        QFETCH(QByteArray, code);
        QTemporaryDir dir;
        const QString path = dir.filePath(file);
        QVERIFY(writeFile(path, code));
        // Markdown opens in the live preview; its highlighting in the code editor is what the
        // source of large files (and other views) shows.
        const qint64 limit = DocumentTab::markdownSizeLimit();
        DocumentTab::setMarkdownSizeLimit(0);
        DocumentTab tab;
        QCOMPARE(tab.load(path), DocumentTab::LoadResult::Ok);
        DocumentTab::setMarkdownSizeLimit(limit);
        QVERIFY2(tab.language().lexer != nullptr, qPrintable(tab.language().name));
        EditorView* e = tab.editor();
        QVERIFY(e->send(SCI_GETLEXERLANGUAGE) >= 0);
        e->send(SCI_COLOURISE, 0, -1);
        QSet<int> styles;
        QSet<sptr_t> colours;
        for (sptr_t pos = 0; pos < e->send(SCI_GETLENGTH); ++pos) {
            const int style = int(e->send(SCI_GETSTYLEAT, pos));
            styles.insert(style);
            colours.insert(e->send(SCI_STYLEGETFORE, style));
        }
        QVERIFY2(styles.size() >= 3, qPrintable(QStringLiteral("%1 styles").arg(styles.size())));
        QVERIFY2(colours.size() >= 3, qPrintable(QStringLiteral("%1 colours").arg(colours.size())));
    }
};

QTEST_MAIN(TestEditCommands)
#include "tst_editcommands.moc"

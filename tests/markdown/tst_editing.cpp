// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Markdown editing commands driven by real key presses: bold/italic, Enter in lists, quotes and
// code, Tab/Shift+Tab. States are written as text with "‸" for the cursor and "‹…›" for the
// selection.

#include <QTest>
#include <QTextBlock>

#include "TestSupport.h"
#include "markdown/MdLayout.h"

using namespace testsupport;
using plumamd::MarkdownView;

namespace {

void setState(MarkdownView& view, QString state) {
    const int caret = int(state.indexOf(u'‸'));
    const int selFrom = int(state.indexOf(u'‹'));
    state.remove(u'‸');
    const int selTo = int(state.indexOf(u'›')) - 1;  // after removing '‹'
    state.remove(u'‹').remove(u'›');
    view.setPlainText(state);
    QTextCursor c(view.document());
    if (selFrom >= 0) {
        c.setPosition(selFrom);
        c.setPosition(selTo, QTextCursor::KeepAnchor);
    } else {
        c.setPosition(std::max(0, caret));
    }
    view.setTextCursor(c);
    QApplication::processEvents();
}

QString state(const MarkdownView& view) {
    QString text = view.text();
    const QTextCursor c = view.textCursor();
    if (c.hasSelection()) {
        text.insert(c.selectionEnd(), u'›');
        text.insert(c.selectionStart(), u'‹');
    } else {
        text.insert(c.position(), u'‸');
    }
    return text;
}

}  // namespace

class TestEditing : public QObject {
    Q_OBJECT

private slots:
    void init();
    void cleanup();

    void emphasis_data();
    void emphasis();
    void enter_data();
    void enter();
    void tab_data();
    void tab();
    void eachCommandIsOneUndoStep_data();
    void eachCommandIsOneUndoStep();
    void shiftEnterNeverInsertsLineSeparators();

private:
    void press(const QString& keys);
    MarkdownView* view_ = nullptr;
};

void TestEditing::init() {
    view_ = new MarkdownView;
    prepare(*view_);
}

void TestEditing::cleanup() {
    QString why;
    QVERIFY2(view_->mdLayout()->verifyConsistency(&why) == 0, qPrintable(why));
    delete view_;
}

// "bold", "italic", "enter", "shift+enter", "tab", "shift+tab", separated by spaces.
void TestEditing::press(const QString& keys) {
    for (const QString& key : keys.split(u' ', Qt::SkipEmptyParts)) {
        if (key == u"bold") QTest::keyClick(view_, Qt::Key_B, Qt::ControlModifier);
        else if (key == u"italic") QTest::keyClick(view_, Qt::Key_I, Qt::ControlModifier);
        else if (key == u"enter") QTest::keyClick(view_, Qt::Key_Return);
        else if (key == u"shift+enter") QTest::keyClick(view_, Qt::Key_Return, Qt::ShiftModifier);
        else if (key == u"tab") QTest::keyClick(view_, Qt::Key_Tab);
        else if (key == u"shift+tab") QTest::keyClick(view_, Qt::Key_Backtab, Qt::ShiftModifier);
        else QFAIL(qPrintable(QStringLiteral("unknown key ") + key));
        QApplication::processEvents();
    }
}

void TestEditing::emphasis_data() {
    QTest::addColumn<QString>("before");
    QTest::addColumn<QString>("keys");
    QTest::addColumn<QString>("after");
    QTest::newRow("bold selection") << "a ‹word› b" << "bold" << "a **‹word›** b";
    QTest::newRow("unbold (markers outside)") << "a **‹word›** b" << "bold" << "a ‹word› b";
    QTest::newRow("unbold (markers inside)") << "a ‹**word**› b" << "bold" << "a ‹word› b";
    QTest::newRow("spaces stay outside") << "a‹ word ›b" << "bold" << "a **‹word›** b";
    QTest::newRow("italic selection") << "‹word›" << "italic" << "*‹word›*";
    QTest::newRow("unitalic") << "*‹word›*" << "italic" << "‹word›";
    QTest::newRow("italic on bold adds") << "**‹word›**" << "italic" << "***‹word›***";
    QTest::newRow("bold on italic adds") << "*‹word›*" << "bold" << "***‹word›***";
    QTest::newRow("unbold keeps italic") << "***‹word›***" << "bold" << "*‹word›*";
    QTest::newRow("unitalic keeps bold") << "***‹word›***" << "italic" << "**‹word›**";
    QTest::newRow("no selection inserts a pair") << "a ‸b" << "bold" << "a **‸**b";
    QTest::newRow("empty pair is removed") << "a **‸**b" << "bold" << "a ‸b";
    QTest::newRow("bold twice is a no-op") << "‹word›" << "bold bold" << "‹word›";
    QTest::newRow("multi-line selection") << "‹one\n\ntwo›" << "bold" << "‹**one**\n\n**two**›";
}

void TestEditing::emphasis() {
    QFETCH(QString, before);
    QFETCH(QString, keys);
    QFETCH(QString, after);
    setState(*view_, before);
    press(keys);
    QCOMPARE(state(*view_), after);
}

void TestEditing::enter_data() {
    QTest::addColumn<QString>("before");
    QTest::addColumn<QString>("keys");
    QTest::addColumn<QString>("after");
    QTest::newRow("bullet") << "- one‸" << "enter" << "- one\n- ‸";
    QTest::newRow("other bullet and spacing") << "*   one‸" << "enter" << "*   one\n*   ‸";
    QTest::newRow("split an item") << "- on‸e" << "enter" << "- on\n- ‸e";
    QTest::newRow("nested bullet") << "- a\n  - b‸" << "enter" << "- a\n  - b\n  - ‸";
    QTest::newRow("ordered") << "1. one‸" << "enter" << "1. one\n2. ‸";
    QTest::newRow("ordered paren") << "9) nine‸" << "enter" << "9) nine\n10) ‸";
    QTest::newRow("ordered renumbers the rest") << "1. a‸\n2. b\n3. c" << "enter" << "1. a\n2. ‸\n3. b\n4. c";
    QTest::newRow("task is unchecked") << "- [x] done‸" << "enter" << "- [x] done\n- [ ] ‸";
    QTest::newRow("empty item ends the list") << "- a\n- ‸" << "enter" << "- a\n‸";
    QTest::newRow("empty task ends the list") << "- [ ] a\n- [ ] ‸" << "enter" << "- [ ] a\n‸";
    QTest::newRow("empty nested item goes up") << "- a\n  - ‸" << "enter" << "- a\n- ‸";
    QTest::newRow("quote") << "> text‸" << "enter" << "> text\n> ‸";
    QTest::newRow("empty quote line ends it") << "> text\n> ‸" << "enter" << "> text\n‸";
    QTest::newRow("list in quote") << "> - a‸" << "enter" << "> - a\n> - ‸";
    QTest::newRow("code keeps indentation") << "```\n    x = 1‸\n```" << "enter" << "```\n    x = 1\n    ‸\n```";
    QTest::newRow("paragraph is plain") << "text‸" << "enter" << "text\n‸";
    QTest::newRow("shift+enter continues the item") << "- one‸" << "shift+enter" << "- one\n  ‸";
    QTest::newRow("selection is replaced") << "- o‹ne›" << "enter" << "- o\n- ‸";
}

void TestEditing::enter() {
    QFETCH(QString, before);
    QFETCH(QString, keys);
    QFETCH(QString, after);
    setState(*view_, before);
    press(keys);
    QCOMPARE(state(*view_), after);
}

void TestEditing::tab_data() {
    QTest::addColumn<QString>("before");
    QTest::addColumn<QString>("keys");
    QTest::addColumn<QString>("after");
    QTest::newRow("indent bullet") << "- a\n- b‸" << "tab" << "- a\n  - b‸";
    QTest::newRow("outdent bullet") << "- a\n  - b‸" << "shift+tab" << "- a\n- b‸";
    QTest::newRow("indent ordered by its width") << "1. a\n2. b‸" << "tab" << "1. a\n   2. b‸";
    QTest::newRow("indent task") << "- [ ] a\n- [ ] b‸" << "tab" << "- [ ] a\n  - [ ] b‸";
    QTest::newRow("several items") << "- a\n‹- b\n- c›" << "tab" << "- a\n‹  - b\n  - c›";
    QTest::newRow("outdent at top level is a no-op") << "- a‸" << "shift+tab" << "- a‸";
    QTest::newRow("tab outside a list") << "text‸" << "tab" << "text\t‸";
    QTest::newRow("indent paragraph lines") << "‹one\ntwo›" << "tab" << "‹    one\n    two›";
    QTest::newRow("outdent code lines") << "‹    one\n\ttwo›" << "shift+tab" << "‹one\ntwo›";
    QTest::newRow("item in a quote") << "> - a\n> - b‸" << "tab" << "> - a\n>   - b‸";
}

void TestEditing::tab() {
    QFETCH(QString, before);
    QFETCH(QString, keys);
    QFETCH(QString, after);
    setState(*view_, before);
    press(keys);
    QCOMPARE(state(*view_), after);
}

void TestEditing::eachCommandIsOneUndoStep_data() {
    QTest::addColumn<QString>("before");
    QTest::addColumn<QString>("keys");
    QTest::newRow("bold") << "a ‹word› b" << "bold";
    QTest::newRow("unbold") << "a **‹word›** b" << "bold";
    QTest::newRow("multi-line bold") << "‹one\ntwo›" << "bold";
    QTest::newRow("enter with renumbering") << "1. a‸\n2. b\n3. c" << "enter";
    QTest::newRow("enter replacing a selection") << "- o‹ne›" << "enter";
    QTest::newRow("indent several items") << "- a\n‹- b\n- c›" << "tab";
}

void TestEditing::eachCommandIsOneUndoStep() {
    QFETCH(QString, before);
    QFETCH(QString, keys);
    setState(*view_, before);
    const QString original = view_->text();
    press(keys);
    QVERIFY(view_->text() != original);
    view_->document()->undo();
    QCOMPARE(view_->text(), original);
}

void TestEditing::shiftEnterNeverInsertsLineSeparators() {
    for (const QString& before : {QStringLiteral("text‸"), QStringLiteral("- item‸"), QStringLiteral("> q‸")}) {
        setState(*view_, before);
        press(QStringLiteral("shift+enter"));
        QVERIFY(!view_->text().contains(QChar::LineSeparator));
        QCOMPARE(view_->document()->blockCount(), 2);
    }
}

QTEST_MAIN(TestEditing)
#include "tst_editing.moc"

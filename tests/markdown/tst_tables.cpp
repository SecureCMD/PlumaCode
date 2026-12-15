// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Tables edited in their cells: the text functions (MdTable), the grid layout (caret, clicks,
// wrapping, widths, the options line), the keys and the table menu. States are written as text
// with "‸" for the caret and "‹…›" for the selection.

#include <QAction>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QScrollBar>
#include <QSignalSpy>
#include <QClipboard>
#include <QGuiApplication>
#include <QTest>
#include <QTextBlock>

#include "TestSupport.h"
#include "markdown/MdLayout.h"
#include "markdown/MdTable.h"

using namespace testsupport;
using plumamd::Align;
using plumamd::MarkdownView;
using plumamd::MdLayout;
namespace table = plumamd::table;

namespace {

void setState(MarkdownView& view, QString state) {
    const int caret = int(state.indexOf(u'‸'));
    const int selFrom = int(state.indexOf(u'‹'));
    state.remove(u'‸');
    const int selTo = int(state.indexOf(u'›')) - 1;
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

void press(MarkdownView& view, const QString& key) {
    static const QHash<QString, std::pair<Qt::Key, Qt::KeyboardModifiers>> keys = {
        {QStringLiteral("Tab"), {Qt::Key_Tab, Qt::NoModifier}},
        {QStringLiteral("Backtab"), {Qt::Key_Backtab, Qt::ShiftModifier}},
        {QStringLiteral("Enter"), {Qt::Key_Return, Qt::NoModifier}},
        {QStringLiteral("S-Enter"), {Qt::Key_Return, Qt::ShiftModifier}},
        {QStringLiteral("Up"), {Qt::Key_Up, Qt::NoModifier}},
        {QStringLiteral("Down"), {Qt::Key_Down, Qt::NoModifier}},
        {QStringLiteral("Left"), {Qt::Key_Left, Qt::NoModifier}},
        {QStringLiteral("Right"), {Qt::Key_Right, Qt::NoModifier}},
        {QStringLiteral("S-Right"), {Qt::Key_Right, Qt::ShiftModifier}},
        {QStringLiteral("Backspace"), {Qt::Key_Backspace, Qt::NoModifier}},
        {QStringLiteral("Delete"), {Qt::Key_Delete, Qt::NoModifier}},
    };
    if (key.startsWith(QLatin1String("t:"))) {
        QTest::keyClicks(&view, key.mid(2));
    } else {
        const auto it = keys.constFind(key);
        QVERIFY2(it != keys.cend(), qPrintable(QStringLiteral("unknown key ") + key));
        QTest::keyClick(&view, it->first, it->second);
    }
    QApplication::processEvents();
}

const QString kTable = QStringLiteral("| a | bc |\n| --- | --- |\n| d | e |\n");

}  // namespace

class TestTables : public QObject {
    Q_OBJECT

private slots:
    void init();
    void cleanup();

    // Text functions
    void optionsLine();
    void rowRoundTrip_data();
    void rowRoundTrip();
    void lineEdits();
    void tidy();
    void cellText();

    // Layout
    void gridWhileEditing();
    void optionsLineHidden();
    void wrapGrowsRows();
    void wrapByDefault();
    void widthsFromOptions();
    void caretRoundTrip();
    void longTextEndsInEllipsis();

    // Editing
    void keys_data();
    void keys();
    void pasteIntoCell();
    void menuCommands();
    void resizeByDragging();
    void selectRowsAndColumns();
    void sortRows();
    void insertTable();
    void consistentAfterEdits();

private:
    MarkdownView* view_ = nullptr;
};

void TestTables::init() {
    view_ = new MarkdownView;
    prepare(*view_);
}

void TestTables::cleanup() {
    delete view_;
    view_ = nullptr;
}

void TestTables::optionsLine() {
    QCOMPARE(table::parseOptions(QStringLiteral("text")), std::nullopt);
    QCOMPARE(table::parseOptions(QStringLiteral("<!-- other -->")), std::nullopt);
    QCOMPARE(table::parseOptions(QStringLiteral("<!-- plumacode:table -->")), table::Options{});
    const auto both = table::parseOptions(QStringLiteral("> <!--  plumacode:table wrap widths=20,50.5,29.5  -->  "));
    QVERIFY(both.has_value());
    QVERIFY(both->wrap);
    QCOMPARE(both->widths, (QList<double>{20, 50.5, 29.5}));
    // Widths that make no sense are dropped, the rest is kept.
    const auto bad = table::parseOptions(QStringLiteral("<!-- plumacode:table wrap widths=20,x -->"));
    QVERIFY(bad->wrap);
    QVERIFY(bad->widths.isEmpty());

    table::Options options;
    options.wrap = true;
    options.widths = {33.33, 66.7};
    const QString line = table::optionsLine(options, QStringLiteral("> "));
    QCOMPARE(line, QStringLiteral("> <!-- plumacode:table wrap widths=33.3,66.7 -->"));
    QCOMPARE(table::parseOptions(line)->widths, (QList<double>{33.3, 66.7}));
}

void TestTables::rowRoundTrip_data() {
    QTest::addColumn<QString>("line");
    QTest::newRow("pipes at both ends") << QStringLiteral("| a | b |");
    QTest::newRow("no outer pipes") << QStringLiteral("a | b");
    QTest::newRow("escaped pipe") << QStringLiteral("| a \\| b | c |");
    QTest::newRow("spaces after") << QStringLiteral("| a | b |   ");
    QTest::newRow("quote") << QStringLiteral(">  | a | b |");
    QTest::newRow("empty cells") << QStringLiteral("|||");
    QTest::newRow("delimiter row") << QStringLiteral("|:--|--:|");
}

// Splitting a line and joining it again gives back every byte (MD-04).
void TestTables::rowRoundTrip() {
    QFETCH(QString, line);
    QCOMPARE(table::Row::parse(line).text(), line);
}

void TestTables::lineEdits() {
    QCOMPARE(table::insertColumn(QStringLiteral("| a | b |"), 1, false), QStringLiteral("| a |  | b |"));
    QCOMPARE(table::insertColumn(QStringLiteral("| a | b |"), 2, false), QStringLiteral("| a | b |  |"));
    QCOMPARE(table::insertColumn(QStringLiteral("|---|---|"), 0, true), QStringLiteral("| --- |---|---|"));
    QCOMPARE(table::insertColumn(QStringLiteral("a | b"), 2, false), QStringLiteral("a | b|  |"));
    QCOMPARE(table::removeColumn(QStringLiteral("| a | b | c |"), 1), QStringLiteral("| a | c |"));
    QCOMPARE(table::removeColumn(QStringLiteral("a | b"), 0), QStringLiteral(" b|"));
    QCOMPARE(table::removeColumn(QStringLiteral("| a |"), 0), QStringLiteral("| a |"));  // the last column stays
    QCOMPARE(table::setAlignment(QStringLiteral("| --- | ---- |"), 1, Align::Center), QStringLiteral("| --- | :----: |"));
    QCOMPARE(table::setAlignment(QStringLiteral("|:---|---:|"), 0, Align::None), QStringLiteral("|---|---:|"));
    QCOMPARE(table::setAlignment(QStringLiteral("|:---|---:|"), 1, Align::Left), QStringLiteral("|:---|:---|"));
    QCOMPARE(table::padRow(QStringLiteral("| a |"), 3), QStringLiteral("| a |  |  |"));
    QCOMPARE(table::emptyRow(QStringLiteral("> a | b"), 2), QStringLiteral("> |  |  |"));
}

void TestTables::tidy() {
    const QStringList lines{QStringLiteral("| a | long text |"), QStringLiteral("|:-|-:|"),
                            QStringLiteral("|bbbb|c|")};
    QCOMPARE(table::tidy(lines), (QStringList{QStringLiteral("| a    | long text |"),
                                              QStringLiteral("| :--- | --------: |"),
                                              QStringLiteral("| bbbb |         c |")}));
}

void TestTables::cellText() {
    QCOMPARE(table::cellText(QStringLiteral("a|b")), QStringLiteral("a\\|b"));
    QCOMPARE(table::cellText(QStringLiteral("a\\|b")), QStringLiteral("a\\|b"));  // already escaped
    QCOMPARE(table::cellText(QStringLiteral("one\ntwo\r\nthree")), QStringLiteral("one two three"));
}

// The caret in a cell keeps the grid; "Edit Tables as Markdown" and the delimiter row show the
// Markdown.
void TestTables::gridWhileEditing() {
    MdLayout* layout = view_->mdLayout();
    setState(*view_, QStringLiteral("| a‸ | bc |\n| --- | --- |\n| d | e |\n"));
    QVERIFY(layout->tableShowsGrid(0));
    const MdLayout::Cell cell = layout->tableCellAt(view_->textCursor().position());
    QCOMPARE(cell.row, 0);
    QCOMPARE(cell.column, 0);
    QCOMPARE(view_->document()->findBlockByNumber(1).layout()->lineCount(), 0);  // the delimiter row

    view_->setTablesAsSource(true);
    QApplication::processEvents();
    QVERIFY(!layout->tableShowsGrid(0));
    QVERIFY(layout->blockBoundingRect(view_->document()->findBlockByNumber(1)).height() > 0);
    view_->setTablesAsSource(false);

    placeCursor(*view_, view_->document()->findBlockByNumber(1).position() + 2);
    QVERIFY(!layout->tableShowsGrid(0));
    placeCursor(*view_, view_->document()->findBlockByNumber(2).position() + 2);
    QVERIFY(layout->tableShowsGrid(0));
    QString why;
    QVERIFY2(layout->verifyConsistency(&why) == 0, qPrintable(why));
}

void TestTables::optionsLineHidden() {
    setState(*view_, QStringLiteral("Text‸\n\n<!-- plumacode:table wrap -->\n") + kTable);
    MdLayout* layout = view_->mdLayout();
    const QTextBlock options = view_->document()->findBlockByNumber(2);
    QCOMPARE(layout->tableOptionsBlock(3), 2);
    QVERIFY(layout->tableOptions(3).wrap);
    QCOMPARE(layout->blockBoundingRect(options).height(), 0.0);
    placeCursor(*view_, options.position() + 3);  // the caret on it shows it
    QVERIFY(layout->blockBoundingRect(options).height() > 0);
    placeCursor(*view_, 0);
    view_->setSourceMode(true);
    QVERIFY(layout->blockBoundingRect(options).height() > 0);
}

void TestTables::wrapGrowsRows() {
    const QString longText = QStringLiteral("word ").repeated(80).trimmed();
    const QString base = QStringLiteral("| a | b |\n| --- | --- |\n| x | ") + longText + QStringLiteral(" |\n");
    setState(*view_, QStringLiteral("‸\n") + base);
    MdLayout* layout = view_->mdLayout();
    const qreal oneLine = layout->blockBoundingRect(view_->document()->findBlockByNumber(3)).height();
    setState(*view_, QStringLiteral("‸\n<!-- plumacode:table wrap -->\n") + base);
    const qreal wrapped = layout->blockBoundingRect(view_->document()->findBlockByNumber(4)).height();
    QVERIFY2(wrapped > oneLine * 3, qPrintable(QStringLiteral("%1 vs %2").arg(wrapped).arg(oneLine)));
    // Every line of the long cell stays inside its column.
    const QList<qreal> widths = layout->tableColumnWidths(2);
    QCOMPARE(widths.size(), 2);
    const QTextLayout* tl = view_->document()->findBlockByNumber(4).layout();
    for (int l = 0; l < tl->lineCount(); ++l) {
        const QTextLine line = tl->lineAt(l);
        if (line.naturalTextWidth() < 1) continue;
        QVERIFY(line.x() + line.naturalTextWidth() <= widths[0] + widths[1] + 1);
    }
}

// TB-09: every table wraps when the settings say so; "nowrap" keeps one from it, and the menu
// writes only what differs from the default.
void TestTables::wrapByDefault() {
    QCOMPARE(table::parseOptions(QStringLiteral("<!-- plumacode:table nowrap -->"))->noWrap, true);
    table::Options noWrap;
    noWrap.noWrap = true;
    QCOMPARE(table::optionsLine(noWrap, QString()), QStringLiteral("<!-- plumacode:table nowrap -->"));
    QVERIFY(!noWrap.isDefault());
    QVERIFY(!noWrap.wraps(true));
    QVERIFY(table::Options{}.wraps(true));
    QVERIFY(!table::Options{}.wraps(false));

    const QString longText = QStringLiteral("word ").repeated(80).trimmed();
    const QString base = QStringLiteral("| a | b |\n| --- | --- |\n| x | ") + longText + QStringLiteral(" |\n");
    MdLayout* layout = view_->mdLayout();
    setState(*view_, QStringLiteral("‸\n") + base);
    const qreal oneLine = layout->blockBoundingRect(view_->document()->findBlockByNumber(3)).height();
    view_->setTablesWrapByDefault(true);
    QVERIFY(layout->blockBoundingRect(view_->document()->findBlockByNumber(3)).height() > oneLine * 3);

    // The menu: checked, and turning it off writes "nowrap"; on again removes the line.
    QMenu* menu = view_->createTableMenu(1, 0, 0, view_);
    QAction* wrap = menu->findChild<QAction*>(QStringLiteral("tableWrap"));
    QAction* all = menu->findChild<QAction*>(QStringLiteral("tableWrapAll"));
    QVERIFY(wrap->isChecked());
    QVERIFY(all->isChecked());
    wrap->trigger();
    delete menu;
    QCOMPARE(view_->text(), QStringLiteral("\n<!-- plumacode:table nowrap -->\n") + base);
    QApplication::processEvents();
    QCOMPARE(layout->blockBoundingRect(view_->document()->findBlockByNumber(4)).height(), oneLine);
    menu = view_->createTableMenu(2, 0, 0, view_);
    QVERIFY(!menu->findChild<QAction*>(QStringLiteral("tableWrap"))->isChecked());
    menu->findChild<QAction*>(QStringLiteral("tableWrap"))->trigger();
    delete menu;
    QCOMPARE(view_->text(), QStringLiteral("\n") + base);

    // "Wrap Text in All Tables" asks for the setting; the view waits for it.
    menu = view_->createTableMenu(1, 0, 0, view_);
    QSignalSpy asked(view_, &MarkdownView::tablesWrapByDefaultRequested);
    menu->findChild<QAction*>(QStringLiteral("tableWrapAll"))->trigger();
    delete menu;
    QCOMPARE(asked.size(), 1);
    QCOMPARE(asked.at(0).at(0).toBool(), false);
    view_->setTablesWrapByDefault(false);
    QCOMPARE(layout->blockBoundingRect(view_->document()->findBlockByNumber(3)).height(), oneLine);
}

void TestTables::widthsFromOptions() {
    setState(*view_, QStringLiteral("‸\n<!-- plumacode:table widths=25,50 -->\n") + kTable);
    MdLayout* layout = view_->mdLayout();
    const QList<qreal> widths = layout->tableColumnWidths(2);
    QCOMPARE(widths.size(), 2);
    QVERIFY(qAbs(widths[0] - layout->contentWidth() * 0.25) < 1);
    QVERIFY(qAbs(widths[1] - layout->contentWidth() * 0.5) < 1);
    QVERIFY(qAbs(layout->tableRect(2).width() - layout->contentWidth() * 0.75) < 1);
}

// The caret rectangle of every position of every cell maps back to the same position.
void TestTables::caretRoundTrip() {
    const QString longText = QStringLiteral("some words ").repeated(30).trimmed();
    setState(*view_, QStringLiteral("‸\n<!-- plumacode:table wrap -->\n| a | **bold** b | ccc |\n|:-|:-:|-:|\n| `x` |  | ") +
                         longText + QStringLiteral(" |\n| 1 | 22 | 333 |\n"));
    MdLayout* layout = view_->mdLayout();
    const int first = 2;
    for (int row = 0; row < layout->tableRowCount(first); ++row) {
        for (int column = 0; column < layout->tableColumnCount(first); ++column) {
            const MdLayout::Cell cell = layout->tableCell(first, row, column);
            QVERIFY(cell.valid());
            for (int position : {cell.begin, std::min(cell.begin + 1, cell.end), cell.end}) {
                placeCursor(*view_, position);
                view_->ensureCursorVisible();
                QApplication::processEvents();
                QVERIFY(layout->tableShowsGrid(first));
                const QRect r = view_->cursorRect();
                const QPointF point = QPointF(r.center()) + QPointF(view_->horizontalScrollBar()->value(),
                                                                   view_->verticalScrollBar()->value());
                const int hit = layout->hitTest(point, Qt::FuzzyHit);
                QVERIFY2(hit == position, qPrintable(QStringLiteral("row %1 column %2: %3 hit %4").arg(row).arg(column).arg(position).arg(hit)));
            }
        }
    }
}

void TestTables::longTextEndsInEllipsis() {
    const QString longText = QStringLiteral("word ").repeated(80).trimmed();
    setState(*view_, QStringLiteral("‸\n| a | b |\n| --- | --- |\n| x | ") + longText + QStringLiteral(" |\n"));
    MdLayout* layout = view_->mdLayout();
    const QRectF grid = layout->tableRect(1);
    QVERIFY(grid.width() <= layout->contentWidth() + 1);
    const QRectF lastRow = layout->blockBoundingRect(view_->document()->findBlockByNumber(3));
    const QPointF inLongCell(grid.right() - 20, lastRow.top() + 10);
    QCOMPARE(layout->clippedCellText(inLongCell), longText);
    const QPointF inShortCell(grid.left() + 10, lastRow.top() + 10);
    QCOMPARE(layout->clippedCellText(inShortCell), QString());
    // A column as wide as its text shows all of it: the hidden pipes and spaces take no room.
    setState(*view_, QStringLiteral("‸\n| Name | Notes and more |\n| --- | --- |\n| d | e |\n"));
    const QRectF header = layout->tableRect(1);
    QCOMPARE(layout->clippedCellText(header.topLeft() + QPointF(10, 10)), QString());
    QCOMPARE(layout->clippedCellText(header.topRight() + QPointF(-10, 10)), QString());
    paintNow(*view_);
}

void TestTables::keys_data() {
    QTest::addColumn<QString>("before");
    QTest::addColumn<QStringList>("keys");
    QTest::addColumn<QString>("after");
    const QString sep = QStringLiteral("| --- | --- |\n");
    QTest::newRow("Tab selects the next cell") << QStringLiteral("| a‸ | bc |\n") + sep + QStringLiteral("| d | e |\n")
                                               << QStringList{QStringLiteral("Tab")}
                                               << QStringLiteral("| a | ‹bc› |\n") + sep + QStringLiteral("| d | e |\n");
    QTest::newRow("Tab goes to the next row") << QStringLiteral("| a | bc‸ |\n") + sep + QStringLiteral("| d | e |\n")
                                              << QStringList{QStringLiteral("Tab")}
                                              << QStringLiteral("| a | bc |\n") + sep + QStringLiteral("| ‹d› | e |\n");
    QTest::newRow("Tab in the last cell adds a row")
        << QStringLiteral("| a | bc |\n") + sep + QStringLiteral("| d | e‸ |\n") << QStringList{QStringLiteral("Tab"), QStringLiteral("t:x")}
        << QStringLiteral("| a | bc |\n") + sep + QStringLiteral("| d | e |\n| x‸ |  |\n");
    QTest::newRow("Shift+Tab goes back") << QStringLiteral("| a | bc |\n") + sep + QStringLiteral("| ‸d | e |\n")
                                         << QStringList{QStringLiteral("Backtab")}
                                         << QStringLiteral("| a | ‹bc› |\n") + sep + QStringLiteral("| d | e |\n");
    QTest::newRow("Enter goes down") << QStringLiteral("| a‸ | bc |\n") + sep + QStringLiteral("| d | e |\n")
                                     << QStringList{QStringLiteral("Enter")}
                                     << QStringLiteral("| a | bc |\n") + sep + QStringLiteral("| d‸ | e |\n");
    QTest::newRow("Shift+Enter goes up") << QStringLiteral("| a | bc |\n") + sep + QStringLiteral("| d | e‸ |\n")
                                         << QStringList{QStringLiteral("S-Enter")}
                                         << QStringLiteral("| a | bc‸ |\n") + sep + QStringLiteral("| d | e |\n");
    QTest::newRow("Enter in the last row adds one")
        << QStringLiteral("| a | bc |\n") + sep + QStringLiteral("| d | e‸ |\n") << QStringList{QStringLiteral("Enter")}
        << QStringLiteral("| a | bc |\n") + sep + QStringLiteral("| d | e |\n|  |  ‸|\n");
    QTest::newRow("Right at the end goes to the next cell")
        << QStringLiteral("| a‸ | bc |\n") + sep << QStringList{QStringLiteral("Right")} << QStringLiteral("| a | ‸bc |\n") + sep;
    QTest::newRow("Left at the start goes to the previous cell")
        << QStringLiteral("| a | ‸bc |\n") + sep << QStringList{QStringLiteral("Left")} << QStringLiteral("| a‸ | bc |\n") + sep;
    QTest::newRow("Right inside the text") << QStringLiteral("| a | ‸bc |\n") + sep << QStringList{QStringLiteral("Right")}
                                           << QStringLiteral("| a | b‸c |\n") + sep;
    QTest::newRow("Down to the cell below") << QStringLiteral("| a | bc‸ |\n") + sep + QStringLiteral("| d | e |\n")
                                            << QStringList{QStringLiteral("Down")}
                                            << QStringLiteral("| a | bc |\n") + sep + QStringLiteral("| d | e‸ |\n");
    QTest::newRow("Up out of the table") << QStringLiteral("Text\n| a‸ | bc |\n") + sep
                                         << QStringList{QStringLiteral("Up")} << QStringLiteral("Text‸\n| a | bc |\n") + sep;
    QTest::newRow("Down out of the table") << QStringLiteral("| a | bc |\n") + sep + QStringLiteral("| d‸ | e |\n\nText")
                                           << QStringList{QStringLiteral("Down")}
                                           << QStringLiteral("| a | bc |\n") + sep + QStringLiteral("| d | e |\n‸\nText");
    QTest::newRow("Down out of the last table line adds one")
        << QStringLiteral("| a | bc |\n") + sep + QStringLiteral("| d‸ | e |") << QStringList{QStringLiteral("Down")}
        << QStringLiteral("| a | bc |\n") + sep + QStringLiteral("| d | e |\n‸");
    QTest::newRow("Backspace keeps the pipe") << QStringLiteral("| a | ‸bc |\n") + sep << QStringList{QStringLiteral("Backspace")}
                                              << QStringLiteral("| a | ‸bc |\n") + sep;
    QTest::newRow("Delete keeps the pipe") << QStringLiteral("| a‸ | bc |\n") + sep << QStringList{QStringLiteral("Delete")}
                                           << QStringLiteral("| a‸ | bc |\n") + sep;
    QTest::newRow("Backspace inside the text") << QStringLiteral("| a | b‸c |\n") + sep << QStringList{QStringLiteral("Backspace")}
                                               << QStringLiteral("| a | ‸c |\n") + sep;
    QTest::newRow("a pipe is escaped") << QStringLiteral("| a‸ | bc |\n") + sep << QStringList{QStringLiteral("t:|")}
                                       << QStringLiteral("| a\\|‸ | bc |\n") + sep;
    QTest::newRow("typing in an empty cell") << QStringLiteral("| a |   ‸|\n") + sep << QStringList{QStringLiteral("t:xy")}
                                             << QStringLiteral("| a | xy‸ |\n") + sep;
    QTest::newRow("a space between words") << QStringLiteral("| a‸ | bc |\n") + sep << QStringList{QStringLiteral("t: b c")}
                                           << QStringLiteral("| a b c‸ | bc |\n") + sep;
    QTest::newRow("a space in an empty cell") << QStringLiteral("| a |   ‸|\n") + sep << QStringList{QStringLiteral("t:x y")}
                                              << QStringLiteral("| a | x y‸ |\n") + sep;
    QTest::newRow("Backspace after a space deletes it") << QStringLiteral("| a‸ | bc |\n") + sep
                                                       << QStringList{QStringLiteral("t: "), QStringLiteral("Backspace")}
                                                       << QStringLiteral("| a‸ | bc |\n") + sep;
    QTest::newRow("Right after a space goes to the next cell") << QStringLiteral("| a‸ | bc |\n") + sep
                                                               << QStringList{QStringLiteral("t: "), QStringLiteral("Right")}
                                                               << QStringLiteral("| a  | ‸bc |\n") + sep;
    QTest::newRow("a space in a row without the last pipe") << QStringLiteral("| a | bc |\n") + sep + QStringLiteral("| d | e‸")
                                                            << QStringList{QStringLiteral("t: f")}
                                                            << QStringLiteral("| a | bc |\n") + sep + QStringLiteral("| d | e f‸");
    QTest::newRow("typing in a cell the row lacks")
        << QStringLiteral("| a | bc |\n") + sep + QStringLiteral("| d‸ |") << QStringList{QStringLiteral("Right"), QStringLiteral("t:z")}
        << QStringLiteral("| a | bc |\n") + sep + QStringLiteral("| d | z‸ |");
    QTest::newRow("deleting several cells keeps the pipes")
        << QStringLiteral("| ‹a | bc› |\n") + sep << QStringList{QStringLiteral("Delete")} << QStringLiteral("|  ‸|  |\n") + sep;
    QTest::newRow("typing over several cells") << QStringLiteral("| a‹a | bc› |\n") + sep << QStringList{QStringLiteral("t:z")}
                                               << QStringLiteral("| az‸ |  |\n") + sep;
    QTest::newRow("Shift+Right selects into the next cell")
        << QStringLiteral("| a‸ | bc |\n") + sep << QStringList{QStringLiteral("S-Right"), QStringLiteral("S-Right")}
        << QStringLiteral("| a‹ | b›c |\n") + sep;
}

void TestTables::keys() {
    QFETCH(QString, before);
    QFETCH(QStringList, keys);
    QFETCH(QString, after);
    setState(*view_, before);
    for (const QString& key : keys) press(*view_, key);
    QCOMPARE(state(*view_), after);
    QString why;
    QVERIFY2(view_->mdLayout()->verifyConsistency(&why) == 0, qPrintable(why));
}

void TestTables::pasteIntoCell() {
    // Pastes without the system clipboard.
    struct View : MarkdownView {
        using MarkdownView::insertFromMimeData;
    } view;
    prepare(view);
    setState(view, QStringLiteral("| a‸ | bc |\n| --- | --- |\n"));
    QMimeData data;
    data.setText(QStringLiteral("one|two\nthree"));
    view.insertFromMimeData(&data);
    QCOMPARE(state(view), QStringLiteral("| aone\\|two three‸ | bc |\n| --- | --- |\n"));
}

// Each command of the table menu changes the table and is undone in one step.
void TestTables::menuCommands() {
    struct Case {
        const char* action;
        int row;
        int column;
        QString result;
    };
    const QString start = QStringLiteral("x\n") + kTable;
    const Case cases[] = {
        {"tableRowAbove", 1, 0, QStringLiteral("x\n| a | bc |\n| --- | --- |\n|  |  |\n| d | e |\n")},
        {"tableRowBelow", 0, 0, QStringLiteral("x\n| a | bc |\n| --- | --- |\n|  |  |\n| d | e |\n")},
        {"tableRowBelow", 1, 0, QStringLiteral("x\n| a | bc |\n| --- | --- |\n| d | e |\n|  |  |\n")},
        {"tableColumnLeft", 0, 1, QStringLiteral("x\n| a |  | bc |\n| --- | --- | --- |\n| d |  | e |\n")},
        {"tableColumnRight", 0, 1, QStringLiteral("x\n| a | bc |  |\n| --- | --- | --- |\n| d | e |  |\n")},
        {"tableDeleteRow", 1, 0, QStringLiteral("x\n| a | bc |\n| --- | --- |\n")},
        {"tableDeleteColumn", 0, 0, QStringLiteral("x\n| bc |\n| --- |\n| e |\n")},
        {"tableDelete", 0, 0, QStringLiteral("x\n")},
        {"tableWrap", 0, 0, QStringLiteral("x\n<!-- plumacode:table wrap -->\n") + kTable},
        {"tableTidy", 0, 0, QStringLiteral("x\n| a   | bc  |\n| --- | --- |\n| d   | e   |\n")},
        {"tableFullWidth", 0, 0, QString()},
    };
    for (const Case& c : cases) {
        setState(*view_, QStringLiteral("‸") + start);
        QMenu* menu = view_->createTableMenu(1, c.row, c.column, view_);
        QAction* action = menu->findChild<QAction*>(QLatin1StringView(c.action));
        QVERIFY2(action, c.action);
        QVERIFY2(action->isEnabled(), c.action);
        action->trigger();
        delete menu;
        QApplication::processEvents();
        if (c.result.isEmpty()) {
            QVERIFY2(view_->text().startsWith(QStringLiteral("x\n<!-- plumacode:table widths=")), qPrintable(view_->text()));
        } else {
            QCOMPARE(view_->text(), c.result);
        }
        QString why;
        QVERIFY2(view_->mdLayout()->verifyConsistency(&why) == 0, qPrintable(QLatin1String(c.action) + QStringLiteral(": ") + why));
        view_->document()->undo();
        QCOMPARE(view_->text(), start);
    }

    // Alignment, from the submenu.
    setState(*view_, QStringLiteral("‸") + start);
    QMenu* menu = view_->createTableMenu(1, 0, 1, view_);
    const QList<QAction*> aligns = menu->findChildren<QAction*>(QStringLiteral("tableAlign"));
    QCOMPARE(aligns.size(), 4);
    QVERIFY(aligns.at(0)->isChecked());
    aligns.at(3)->trigger();  // Right
    delete menu;
    QCOMPARE(view_->text(), QStringLiteral("x\n| a | bc |\n| --- | ---: |\n| d | e |\n"));

    // The header cannot be deleted or have a row above it; one column cannot be deleted.
    setState(*view_, QStringLiteral("‸x\n| a |\n| --- |\n"));
    menu = view_->createTableMenu(1, 0, 0, view_);
    QVERIFY(!menu->findChild<QAction*>(QStringLiteral("tableRowAbove"))->isEnabled());
    QVERIFY(!menu->findChild<QAction*>(QStringLiteral("tableDeleteRow"))->isEnabled());
    QVERIFY(!menu->findChild<QAction*>(QStringLiteral("tableDeleteColumn"))->isEnabled());
    delete menu;
}

// TB-10: whole rows (at the left of a row) and columns (at the top of the header) with the
// mouse, Shift+click and dragging extending; copied as tab-separated text, emptied by Delete,
// deleted together from the menu.
void TestTables::selectRowsAndColumns() {
    const QString table = QStringLiteral("| a | b | c |\n| --- | --- | --- |\n| 1 | 2 | 3 |\n| 4 | x\\|y | 6 |\n");
    setState(*view_, QStringLiteral("‸x\n") + table);
    MdLayout* layout = view_->mdLayout();
    const QRectF grid = layout->tableRect(1);
    const QList<qreal> widths = layout->tableColumnWidths(1);
    const QPointF scroll(view_->horizontalScrollBar()->value(), view_->verticalScrollBar()->value());
    QWidget* viewport = view_->viewport();
    auto send = [&](QEvent::Type type, QPointF docAt, Qt::MouseButtons buttons, Qt::KeyboardModifiers mods = Qt::NoModifier) {
        const QPointF at = docAt - scroll;
        QMouseEvent event(type, at, viewport->mapToGlobal(at), Qt::LeftButton, buttons, mods);
        QApplication::sendEvent(viewport, &event);
    };
    auto rowY = [&](int row) {  // the middle of a row of the grid
        const qreal h = grid.height() / 3;
        return grid.top() + h * (row + 0.5);
    };
    // At the left of the second body row: that row.
    const QPointF rowEdge(grid.left() - 6, rowY(2));
    QVERIFY(layout->tableAt(rowEdge).rowEdge);
    send(QEvent::MouseButtonPress, rowEdge, Qt::LeftButton);
    send(QEvent::MouseButtonRelease, rowEdge, Qt::NoButton);
    QCOMPARE(view_->tableCellSelection(), (table::CellRange{1, 2, 2, 0, 2}));
    view_->copyText();
    QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("4\tx|y\t6"));
    // Shift+click at the first body row: both.
    send(QEvent::MouseButtonPress, QPointF(grid.left() - 6, rowY(1)), Qt::LeftButton, Qt::ShiftModifier);
    send(QEvent::MouseButtonRelease, QPointF(grid.left() - 6, rowY(1)), Qt::NoButton);
    QCOMPARE(view_->tableCellSelection(), (table::CellRange{1, 1, 2, 0, 2}));
    // The menu deletes both rows, in one step.
    QMenu* menu = view_->createTableMenu(1, 1, 0, view_);
    QAction* deleteRows = menu->findChild<QAction*>(QStringLiteral("tableDeleteRow"));
    QCOMPARE(deleteRows->text(), QStringLiteral("Delete Rows"));
    deleteRows->trigger();
    delete menu;
    QCOMPARE(view_->text(), QStringLiteral("x\n| a | b | c |\n| --- | --- | --- |\n"));
    QVERIFY(!view_->tableCellSelection().valid());
    view_->document()->undo();
    QCOMPARE(view_->text(), QStringLiteral("x\n") + table);

    // At the top of the header, dragging from the second column to the third: those columns.
    const QPointF top(grid.left() + widths[0] + widths[1] / 2, grid.top() + 1);
    QVERIFY(layout->tableAt(top).columnEdge);
    send(QEvent::MouseButtonPress, top, Qt::LeftButton);
    send(QEvent::MouseMove, QPointF(grid.left() + widths[0] + widths[1] + widths[2] / 2, rowY(2)), Qt::LeftButton);
    send(QEvent::MouseButtonRelease, QPointF(grid.left() + widths[0] + widths[1] + widths[2] / 2, rowY(2)), Qt::NoButton);
    QCOMPARE(view_->tableCellSelection(), (table::CellRange{1, 0, 2, 1, 2}));
    view_->copyText();
    QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("b\tc\n2\t3\nx|y\t6"));
    // Delete empties their cells, the pipes and the other column kept; one undo step.
    QTest::keyClick(view_, Qt::Key_Delete);
    QCOMPARE(view_->text(), QStringLiteral("x\n| a |  |  |\n| --- | --- | --- |\n| 1 |  |  |\n| 4 |  |  |\n"));
    view_->document()->undo();
    QCOMPARE(view_->text(), QStringLiteral("x\n") + table);
    // Cut: copied, then emptied.
    view_->selectTableColumns(1, 0, 0);
    view_->cutText();
    QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("a\n1\n4"));
    QCOMPARE(view_->text(), QStringLiteral("x\n|  | b | c |\n| --- | --- | --- |\n|  | 2 | 3 |\n|  | x\\|y | 6 |\n"));
    view_->document()->undo();
    // A key that moves the caret ends it.
    view_->selectTableRows(1, 1, 1);
    QVERIFY(view_->tableCellSelection().valid());
    QTest::keyClick(view_, Qt::Key_Right);
    QVERIFY(!view_->tableCellSelection().valid());
    QString why;
    QVERIFY2(layout->verifyConsistency(&why) == 0, qPrintable(why));
}

// TB-10: the body rows ordered by a column: numbers by value, without case, empty cells last.
void TestTables::sortRows() {
    QVERIFY(table::naturalCompare(QStringLiteral("9"), QStringLiteral("10")) < 0);
    QVERIFY(table::naturalCompare(QStringLiteral("item 9"), QStringLiteral("item 10")) < 0);
    QVERIFY(table::naturalCompare(QStringLiteral("-2.5"), QStringLiteral("1")) < 0);
    QVERIFY(table::naturalCompare(QStringLiteral("alpha"), QStringLiteral("Beta")) < 0);
    QVERIFY(table::naturalCompare(QStringLiteral("007"), QStringLiteral("7")) == 0);
    const QString table = QStringLiteral("| name | n |\n| --- | --- |\n| beta | 10 |\n|  | 2 |\n| Alpha | 9 |\n| gamma |  |\n");
    setState(*view_, QStringLiteral("‸x\n") + table);
    view_->sortTableRows(1, 0, false);
    QCOMPARE(view_->text(), QStringLiteral("x\n| name | n |\n| --- | --- |\n| Alpha | 9 |\n| beta | 10 |\n| gamma |  |\n|  | 2 |\n"));
    view_->document()->undo();
    QCOMPARE(view_->text(), QStringLiteral("x\n") + table);
    // From the menu, by numbers, the largest first.
    QMenu* menu = view_->createTableMenu(1, 1, 1, view_);
    menu->findChild<QAction*>(QStringLiteral("tableSortDescending"))->trigger();
    delete menu;
    QCOMPARE(view_->text(), QStringLiteral("x\n| name | n |\n| --- | --- |\n| beta | 10 |\n| Alpha | 9 |\n|  | 2 |\n| gamma |  |\n"));
    view_->document()->undo();
    QCOMPARE(view_->text(), QStringLiteral("x\n") + table);
}

// Dragging the right border of a column resizes it and keeps the widths in the options line;
// double-clicking it lets the text decide again.
void TestTables::resizeByDragging() {
    setState(*view_, QStringLiteral("‸x\n") + kTable);
    MdLayout* layout = view_->mdLayout();
    const QList<qreal> before = layout->tableColumnWidths(1);
    const QRectF grid = layout->tableRect(1);
    const QPointF scroll(view_->horizontalScrollBar()->value(), view_->verticalScrollBar()->value());
    const QPointF border = QPointF(grid.left() + before[0], grid.center().y()) - scroll;
    QWidget* viewport = view_->viewport();
    auto send = [&](QEvent::Type type, QPointF at, Qt::MouseButtons buttons) {
        QMouseEvent event(type, at, viewport->mapToGlobal(at), Qt::LeftButton, buttons, Qt::NoModifier);
        QApplication::sendEvent(viewport, &event);
    };
    QCOMPARE(layout->tableAt(border + scroll).border, 0);
    send(QEvent::MouseButtonPress, border, Qt::LeftButton);
    send(QEvent::MouseMove, border + QPointF(30, 0), Qt::LeftButton);
    send(QEvent::MouseMove, border + QPointF(60, 0), Qt::LeftButton);
    QVERIFY(qAbs(layout->tableColumnWidths(1)[0] - (before[0] + 60)) < 1);  // shown while dragging
    QCOMPARE(view_->text(), QStringLiteral("x\n") + kTable);                 // written on release
    send(QEvent::MouseButtonRelease, border + QPointF(60, 0), Qt::NoButton);
    QApplication::processEvents();
    QVERIFY2(view_->text().startsWith(QStringLiteral("x\n<!-- plumacode:table widths=")), qPrintable(view_->text()));
    const QList<qreal> after = layout->tableColumnWidths(2);
    QVERIFY2(qAbs(after[0] - (before[0] + 60)) < 2, qPrintable(QStringLiteral("%1 -> %2").arg(before[0]).arg(after[0])));
    QVERIFY(qAbs(after[1] - before[1]) < 2);  // a narrow table grows

    // Double click on the border: back to the widths of the text.
    const QRectF moved = layout->tableRect(2);
    const QPointF newBorder = QPointF(moved.left() + after[0], moved.center().y()) - scroll;
    QMouseEvent doubleClick(QEvent::MouseButtonDblClick, newBorder, viewport->mapToGlobal(newBorder), Qt::LeftButton,
                            Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(viewport, &doubleClick);
    QCOMPARE(view_->text(), QStringLiteral("x\n") + kTable);
}

void TestTables::insertTable() {
    setState(*view_, QStringLiteral("Text‸\nMore"));
    view_->insertTable(2, 1);
    QCOMPARE(state(*view_), QStringLiteral("Text\n\n| ‹Column 1› | Column 2 |\n| --- | --- |\n|  |  |\n\nMore"));
    QVERIFY(view_->mdLayout()->tableShowsGrid(2));
    view_->document()->undo();
    QCOMPARE(view_->text(), QStringLiteral("Text\nMore"));
}

// Many edits in and around a table, with the caret going through it: the cached layout always
// matches a fresh parse.
void TestTables::consistentAfterEdits() {
    setState(*view_, QStringLiteral("Intro\n\n<!-- plumacode:table wrap -->\n| a | b |\n| --- | --- |\n| c‸ | d |\n\nEnd"));
    const QStringList keys{QStringLiteral("t:hello"), QStringLiteral("Tab"), QStringLiteral("t:x|y"), QStringLiteral("Enter"),
                           QStringLiteral("t:new"), QStringLiteral("Up"), QStringLiteral("Up"), QStringLiteral("Up"),
                           QStringLiteral("Down"), QStringLiteral("Tab"), QStringLiteral("Tab"), QStringLiteral("Tab"),
                           QStringLiteral("Delete"), QStringLiteral("Backspace"), QStringLiteral("t:z")};
    for (const QString& key : keys) {
        press(*view_, key);
        paintNow(*view_);
        QString why;
        QVERIFY2(view_->mdLayout()->verifyConsistency(&why) == 0, qPrintable(key + QStringLiteral(": ") + why));
    }
    while (view_->document()->isUndoAvailable()) view_->document()->undo();
    QCOMPARE(view_->text(), QStringLiteral("Intro\n\n<!-- plumacode:table wrap -->\n| a | b |\n| --- | --- |\n| c | d |\n\nEnd"));
}

QTEST_MAIN(TestTables)
#include "tst_tables.moc"

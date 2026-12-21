// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QTextEdit>

#include "core/MathExpression.h"
#include "core/TextFile.h"
#include "core/Theme.h"
#include "markdown/MdTable.h"

class QMenu;
class QToolButton;

namespace plumamd {

class MdLayout;

// Markdown live-preview editor: a QTextEdit whose document holds the raw Markdown text and
// whose layout is MdLayout.
class MarkdownView : public QTextEdit {
    Q_OBJECT

public:
    explicit MarkdownView(QWidget* parent = nullptr);

    // The first time a font face is used (a fallback font for CJK or emoji, the monospace font
    // of source mode…) the platform loads it, which can take tens of milliseconds. Call this
    // early (e.g. when a Markdown file is about to be opened) to do that work on a background
    // thread. Returns immediately.
    static void prepareFontsInBackground();
    // Waits for that work. The application does it on aboutToQuit; tests, which do not quit
    // that way, before they end.
    static void waitForBackgroundWork();

    // Opens and saves files byte-exactly: encoding, BOM and line endings are kept (MD-04, F-03).
    bool openFile(const QString& path, QString* error = nullptr);
    // Shows `text` ('\n' line endings) as a new document: empty undo history, unmodified.
    // Relative images are looked up in `baseDirectory`. (For editors that read files
    // themselves.)
    void setMarkdown(const QString& text, const QString& baseDirectory);
    void setBaseDirectory(const QString& directory);

    // Views created so far in this process, and whether fonts were prepared (MD-NF-1: an
    // editor that opens no Markdown file creates none).
    static int instancesCreated();
    static bool fontsPrepared();

    // The link at a document position (MD-08), or "".
    QString linkAt(int position) const;
    bool saveFile(const QString& path, QString* error = nullptr);
    const plumacode::TextFormat& textFormat() const { return format_; }
    QString filePath() const { return filePath_; }

    // MD-10: pasted images are saved in this folder, relative to the document (default
    // "attachments"), and linked from the text.
    void setAttachmentsFolder(const QString& folder) { attachmentsFolder_ = folder; }
    // TB-09: tables wrap the text in their cells unless their options say otherwise.
    void setTablesWrapByDefault(bool on);
    // MA-02: "?" typed after "=", or Enter after "=", writes the result of the expression before
    // it (Notepad3's "=?").
    void setMath(bool on, plumacode::math::Decimal decimal) { math_ = on; mathDecimal_ = decimal; }
    QString attachmentsFolder() const { return attachmentsFolder_; }

    // The document text exactly as it will be saved ('\n' line endings). Unlike
    // QTextDocument::toPlainText(), non-breaking spaces are kept.
    QString text() const;

    void setSourceMode(bool on);
    bool sourceMode() const;
    MdLayout* mdLayout() const { return layout_; }
    void toggleTask(int blockNumber);

    // Theme (MD-05, U-03). By default the view follows the system's light/dark setting with
    // the built-in themes; setTheme() picks one explicitly.
    void setTheme(const plumacode::Theme& theme);
    void followSystemTheme();
    static bool systemIsDark();
    // MD-18: whether the colours shown are dark, and the round button at the top right that
    // asks for the other appearance (appearanceToggleRequested: the window decides).
    bool isDark() const { return dark_; }
    void setAppearanceButtonVisible(bool on);
    QToolButton* appearanceButton() const { return appearanceButton_; }

    // Markdown editing commands (also bound to keys, see keyPressEvent). Each one is a single
    // undo step.
    void toggleBold() { toggleWrap(QStringLiteral("**")); }   // Ctrl/Cmd+B
    void toggleItalic() { toggleWrap(QStringLiteral("*")); }  // Ctrl/Cmd+I
    void newLine(bool continueItem);                         // Enter / Shift+Enter
    void indentLines(bool indent);                           // Tab / Shift+Tab

    // MD-07: loads this document's remote images (the user asked).
    void loadRemoteImages();

    // Tables, edited in their cells (Tab, Enter and the arrows go from cell to cell) or, with
    // setTablesAsSource(true), as Markdown. `first` is the block of the header row; row 0 is the
    // header. Each command is one undo step.
    void insertTable(int columns = 3, int rows = 2);
    void insertTableRow(int first, int row, bool below);
    void removeTableRow(int first, int row);
    void insertTableColumn(int first, int column, bool right);
    void removeTableColumn(int first, int column);
    void setTableColumnAlignment(int first, int column, Align align);
    void setTableOptions(int first, const table::Options& options);
    void tidyTable(int first);
    void removeTable(int first);
    void setTablesAsSource(bool on);
    bool tablesAsSource() const;
    // The table menu (the context menu of a table and its options button) for a cell.
    QMenu* createTableMenu(int first, int row, int column, QWidget* parent);
    // Moves the caret to a cell; `select` selects its text.
    void goToTableCell(int first, int row, int column, bool select);
    // TB-10: whole rows or columns selected (also with the mouse: at the left of a row, at the
    // top of a column). Copy gives their cells as tab-separated text; Delete, Backspace and Cut
    // empty them. Anything else that moves the caret ends the selection.
    void selectTableRows(int first, int from, int to);
    void selectTableColumns(int first, int from, int to);
    table::CellRange tableCellSelection() const;
    // TB-10: the body rows ordered by the text of `column` (numbers by value, letters without
    // case); empty cells last.
    void sortTableRows(int first, int column, bool descending);
    // Cut and Copy as the Edit menu does them: selected cells by themselves, the pipes kept.
    void cutText();
    void copyText();

signals:
    // Cmd/Ctrl+click on a link (MD-08). `url` is as written in the document.
    void linkActivated(const QString& url);
    // TB-09: the table menu's "Wrap Text in All Tables" (a setting, for the window to write).
    void tablesWrapByDefaultRequested(bool on);
    // MD-07: the user chose to load remote images always, not only in this document.
    void remoteImagesAlwaysRequested();
    // MD-18: the appearance button was clicked.
    void appearanceToggleRequested();

protected:
    void keyPressEvent(QKeyEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    bool viewportEvent(QEvent* event) override;
    bool canInsertFromMimeData(const QMimeData* source) const override;
    void insertFromMimeData(const QMimeData* source) override;
    QMimeData* createMimeDataFromSelection() const override;
    void changeEvent(QEvent* event) override;

private:
    bool writeMathResult();
    bool math_ = true;
    plumacode::math::Decimal mathDecimal_ = plumacode::math::Decimal::Point;
    void updateActiveRange();
    void applyTheme(const plumacode::Theme& theme);
    void toggleWrap(const QString& marker);
    void renumberAfter(int blockNumber);
    // Saves or copies an image into the attachments folder; returns its link path ("" on error).
    QString storeAttachment(const QImage& image);
    QString copyAttachment(const QString& file);
    QString attachmentPath(const QString& fileName) const;
    // Tables
    bool tableKey(QKeyEvent* event);
    void insertIntoCell(const QString& text);
    bool clearTableSelection();
    void leaveTable(int first, bool down, bool keepAnchor);
    void replaceLine(QTextCursor& cursor, int blockNumber, const QString& text);
    void showTableButton(int first);
    void selectTableCells(int first, int row0, int row1, int column0, int column1);
    void endCellSelection();
    bool emptySelectedCells();
    QPointF documentPosition(const QPointF& viewportPosition) const;

    MdLayout* layout_ = nullptr;
    plumacode::TextFormat format_;
    bool followSystemTheme_ = true;
    QString filePath_;
    QString attachmentsFolder_ = QStringLiteral("attachments");
    // TB-10: whole rows or columns selected, and from where (Shift+click and dragging extend).
    table::CellRange cells_;
    bool cellRows_ = false;  // rows (else columns)
    int cellAnchor_ = -1;
    bool cellDrag_ = false;
    bool settingCells_ = false;
    // Resizing a column by dragging its right border.
    int dragTable_ = -1;
    int dragBorder_ = -1;
    qreal dragStartX_ = 0;
    QList<qreal> dragWidths_;
    // The options button beside the table under the mouse.
    QToolButton* tableButton_ = nullptr;
    // MD-18.
    QToolButton* appearanceButton_ = nullptr;
    bool dark_ = false;
    void updateAppearanceButton(const plumacode::Theme& theme);
    void placeAppearanceButton();
    int buttonTable_ = -1;
    int hoverRow_ = 0;
    int hoverColumn_ = 0;
};

}  // namespace plumamd

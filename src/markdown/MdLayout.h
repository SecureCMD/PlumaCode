// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Live-preview layout for Markdown (design decision 002).
//
// The QTextDocument holds the raw Markdown text, one QTextBlock per line. This layout decides
// how each block is drawn: per-span fonts, syntax markers hidden outside the active block,
// variable line heights, and replaced content (images, tables, checkboxes).
//
// Incremental model:
//  - The text is parsed (MdParser) in chunks: runs of lines that end where every Markdown block
//    is closed. An edit re-parses from the start of the chunk it touches until the new chunks
//    line up again with an old chunk boundary.
//  - Each block caches its description (LineInfo: kind and per-character roles), computed
//    lazily from its chunk, and its laid-out height.
//  - Blocks are laid out lazily, when they are drawn, hit-tested or asked for their rectangle.
//    Until then they use an estimated height derived from their length.
//  - Vertical positions are prefix sums of block heights, recomputed lazily from the first
//    block whose height changed.

#pragma once

#include <QAbstractTextDocumentLayout>
#include <QColor>
#include <QFont>
#include <QHash>
#include <QImage>
#include <QTextLayout>

#include <memory>
#include <vector>

#include "core/Theme.h"
#include "markdown/MdImages.h"
#include "markdown/MdLines.h"
#include "markdown/MdParser.h"
#include "markdown/MdTable.h"

class QPalette;

namespace plumamd {

class MdLayout : public QAbstractTextDocumentLayout {
    Q_OBJECT

public:
    explicit MdLayout(QTextDocument* document);

    // QAbstractTextDocumentLayout
    void draw(QPainter* painter, const PaintContext& context) override;
    int hitTest(const QPointF& point, Qt::HitTestAccuracy accuracy) const override;
    int pageCount() const override { return 1; }
    QSizeF documentSize() const override;
    QRectF frameBoundingRect(QTextFrame* frame) const override;
    QRectF blockBoundingRect(const QTextBlock& block) const override;

    void setViewportWidth(qreal width);
    // Character range touched by the cursor/selection; markers are shown in these blocks.
    // `caret`, `selectionFrom` and `selectionTo` (positions) say which table cells are active.
    void setActiveRange(int from, int to, int caret = -1, int selectionFrom = -1, int selectionTo = -1);
    void setSourceMode(bool on);
    bool sourceMode() const { return source_; }
    void setBaseDirectory(const QString& dir) { images_->setBaseDirectory(dir); }
    ImageStore* imageStore() const { return images_; }
    // MD-07: the placeholder of a blocked remote image at `point`; clicking it allows them.
    bool remoteImageAt(const QPointF& point) const;
    void setRemoteImagesAllowed(bool allowed) { images_->setRemoteAllowed(allowed); }
    // TB-09: tables wrap their cells unless their options say "nowrap".
    void setTablesWrapByDefault(bool on);
    bool tablesWrapByDefault() const { return tablesWrap_; }
    // Fonts, colours, line spacing and content width (MD-05).
    void setTheme(const plumacode::Theme& theme);
    const plumacode::Theme& theme() const { return theme_; }
    const QFont& textFont() const { return text_; }

    // Block number of the task checkbox at `point` (document coordinates), or -1.
    int taskBlockAt(const QPointF& point) const;
    // YAML front matter (MD-09): drawn as a foldable "Properties" box outside editing.
    bool frontMatterHeaderAt(const QPointF& point) const;
    void toggleFrontMatter();
    bool frontMatterFolded() const { return frontMatterFolded_; }
    // Classification of a block (parsed on demand).
    const LineInfo* lineInfo(int blockNumber) const;
    qreal contentWidth() const;

    // Tables. Outside source mode a table is drawn as a grid, also while the caret is in it: its
    // text is edited in the cells. The options line above it (MdTable.h) wraps long cells and
    // sets the column widths. With setTablesAsSource(true) the table under the caret shows its
    // Markdown instead, as does a table whose delimiter row holds the caret.
    void setTablesAsSource(bool on);
    bool tablesAsSource() const { return tablesAsSource_; }
    // The header block of the table that holds `blockNumber`, or -1; its last block.
    int tableFirst(int blockNumber) const;
    int tableLast(int first) const;
    int tableRowCount(int first) const;     // header included
    int tableColumnCount(int first) const;
    // Whether the table that holds `blockNumber` is drawn as a grid now.
    bool tableShowsGrid(int blockNumber) const;
    table::Options tableOptions(int first) const;
    int tableOptionsBlock(int first) const;  // the block of its options line, or -1
    // A cell of a table drawn as a grid: document positions of its text. `missing` cells (a row
    // with fewer cells than the header) are at the end of their line.
    struct Cell {
        int first = -1;   // header block of the table
        int row = -1;     // 0 = header, then the body rows
        int column = -1;
        int begin = -1;
        int end = -1;
        bool missing = false;
        bool valid() const { return first >= 0; }
    };
    Cell tableCell(int first, int row, int column) const;
    // The cell that holds `position` (a position between two cells belongs to the left one).
    Cell tableCellAt(int position) const;
    // Up and Down in a grid: the position on the line above or below in the same cell, else in
    // the cell above or below, at the same x. -1 when the move leaves the table.
    int tableVerticalMove(int position, bool down) const;
    // What is under `point` (document coordinates) in a table drawn as a grid.
    struct TableHit {
        int first = -1;
        int row = -1;
        int column = -1;
        int border = -1;  // the column whose right border is under the point (to resize it), or -1
        // TB-10: the point is at the left of the row (to select rows), or at the top of the
        // header (to select columns).
        bool rowEdge = false;
        bool columnEdge = false;
        bool valid() const { return first >= 0; }
    };
    // TB-10: whole rows or columns selected, a rectangle of cells drawn as selected.
    using CellRange = table::CellRange;
    void setCellSelection(const CellRange& range, const QColor& background);
    CellRange cellSelection() const { return cellSelection_; }
    TableHit tableAt(const QPointF& point) const;
    QRectF tableRect(int first) const;  // the grid, in document coordinates
    QList<qreal> tableColumnWidths(int first) const;
    // Draws the table with these column widths until called with an empty list (resizing).
    void previewTableWidths(int first, const QList<qreal>& widths);
    // The text of the cell under `point` when it does not fit in its column, or "".
    QString clippedCellText(const QPointF& point) const;

    // Statistics for benchmarks and tests.
    struct Stats {
        qint64 lastChangeMicros = 0;  // time spent in the last documentChanged()
        int blocksLaidOut = 0;        // blocks laid out since the last resetStats()
        int blocksParsed = 0;         // blocks classified since the last resetStats()
    };
    const Stats& stats() const { return stats_; }
    void resetStats() { stats_ = {}; }

    // Test helper: compares every cached block (length, hash, description, layout formats) with
    // a fresh parse of the whole document. Returns the number of mismatching blocks.
    // `report` receives a description of the first mismatch.
    int verifyConsistency(QString* report = nullptr) const;

protected:
    void documentChanged(int from, int charsRemoved, int charsAdded) override;

private:
    // A table drawn as a grid. Each row is laid out in its own block's QTextLayout: the pipes
    // are made too wide to share a line with anything (so every cell starts its own lines) and
    // the lines are then placed in the cells. The caret, selection, clicks and input methods
    // work as on any other line.
    struct TableGeometry {  // shared by the rows of one table
        QList<qreal> columns;  // widths
        QList<Align> aligns;
        bool wrap = false;
    };
    struct TableCellLines {
        int begin = 0;  // text of the cell, in the line
        int end = 0;
        int firstLine = -1;  // its lines in the block layout (none when empty)
        int lastLine = -1;
        QRectF rect;         // relative to the block
        bool clipped = false;
    };
    struct TableRowLayout {
        std::shared_ptr<const TableGeometry> table;
        QList<TableCellLines> cells;  // one per column
        QList<int> lineCells;         // the cell of each line of the block layout
        qreal gridTop = 0;            // relative to the block
        qreal height = 0;
        bool header = false;
    };
    struct Block {
        // What the parse says about the line, once it is parsed (or stale, see `parsed`). Held
        // apart (MD-NF-5): most lines of a large document are never parsed, and a LineInfo in
        // every block cost ~200 bytes per line. Unparsed lines read an empty LineInfo.
        std::shared_ptr<const LineInfo> infoData;
        const LineInfo& info() const {
            static const LineInfo empty;
            return infoData ? *infoData : empty;
        }
        std::shared_ptr<const Chunk> chunk;  // parse result covering this line
        int localLine = 0;         // line number inside `chunk`
        bool mono = false;         // code or raw HTML line (for height estimates)
        size_t hash = 0;           // qHash of the line text when parsed
        int chars = 0;             // length of the line, without the paragraph separator
        bool parsed = false;       // `info` is valid
        bool exact = false;        // laid out with the current width, mode and active state
        bool hidden = false;       // body row of a rendered table, folded front matter line
        bool foldHeader = false;   // first line of the front matter, drawn as the "Properties" header
        qreal textHeight = 0;      // exact or estimated
        qreal imageHeight = 0;
        qreal imageWidth = 0;
        ImageStore::State imageState = ImageStore::State::Loading;
        QRectF checkbox;           // relative to the block's top-left corner
        QRectF listMarker;         // gutter box of a drawn bullet or number (relative), or null
        std::shared_ptr<const TableRowLayout> tableRow;       // a row of a table drawn as a grid
        std::shared_ptr<const TableGeometry> tableGeometry;   // header row: cached column widths
        qreal height() const { return textHeight + imageHeight; }
    };
    struct TableRange {
        int first = -1;
        int last = -1;
        bool valid() const { return first >= 0; }
    };

    // Structure maintenance
    void rebuildAll();
    void spliceBlocks(int first, int lastOld, int lastNew);
    void reparse(int first, int lastNew, bool definitionsRemoved);
    const References& references() const;
    void invalidate(int blockNumber);
    void invalidateWithTable(int blockNumber);
    void invalidateAll();
    void heightChanged(int blockNumber);

    // Per-block work
    void ensureParsed(int blockNumber) const;
    bool inSync() const;
    void ensureLaidOut(int blockNumber) const;
    void layoutBlock(int blockNumber);
    qreal estimateHeight(int chars, bool mono) const;
    TableRange tableRange(int blockNumber) const;
    TableRange frontMatterRange(int blockNumber) const;
    bool isActive(const QTextBlock& block) const;
    bool rangeActive(int firstBlock, int lastBlock) const;
    // Whether the block shows its markers: tables and the front matter activate as a whole.
    bool lineActive(int blockNumber, const QTextBlock& block) const;
    bool tableShownAsSource(const TableRange& table) const;
    bool isOptionsLine(int blockNumber) const;

    // Geometry
    qreal blockTop(int blockNumber) const;
    int blockAtY(qreal y) const;
    qreal contentLeft() const;

    // Formatting and painting
    QList<QTextLayout::FormatRange> formatsFor(const LineInfo& info, bool active, bool inTable) const;
    QTextCharFormat charFormat(const LineInfo& info, quint8 role, quint8 syntax, bool active, bool inTable) const;
    void drawListMarker(QPainter* painter, const QRectF& box, const LineInfo& info, const QTextBlock& block) const;
    QList<QTextLayout::FormatRange> tableRowFormats(const LineInfo& info, const QString& text, int position,
                                                    bool header) const;
    QList<qreal> measureCells(const LineInfo& info, const QString& text, int position, bool header) const;
    // Where a cell's text ends as shown: after the spaces just typed when the caret is past them.
    int shownCellEnd(const LineInfo::Cell& cell, const QString& text, int position) const;
    std::shared_ptr<const TableGeometry> tableGeometry(const TableRange& table);
    qreal layoutTableRow(int blockNumber, const QTextBlock& block, const TableRange& table);
    void drawTableRow(QPainter* painter, const Block& blk, const QTextBlock& block, qreal top,
                      const QList<QTextLayout::FormatRange>& selections) const;
    void drawCheckbox(QPainter* painter, const QRectF& rect, bool checked) const;
    void imageChanged(const QString& url);
    void drawImagePlaceholder(QPainter* painter, const QRectF& rect, const QString& text) const;

    void notifyChanged();
    void scheduleSizeNotification() const;

    // Lazy state is mutated from const query functions (hitTest, blockBoundingRect…).
    mutable std::vector<Block> blocks_;
    mutable std::vector<qreal> tops_;  // tops_[i] = y of block i; tops_[n] = end of content
    mutable size_t topsValid_ = 1;     // tops_[0, topsValid_) are up to date
    mutable bool sizeNotificationPending_ = false;
    ImageStore* images_ = nullptr;
    mutable Stats stats_;
    mutable References refs_;
    mutable bool refsDirty_ = true;
    ParseOptions options_;

    qreal viewportWidth_ = 800;

    bool tablesWrap_ = false;  // TB-09
    CellRange cellSelection_;  // TB-10
    QColor cellSelectionBg_;
    int activeFrom_ = -1;
    int activeTo_ = -1;
    int caret_ = -1;
    int selectionFrom_ = -1;
    int selectionTo_ = -1;
    bool tablesAsSource_ = false;
    int previewTable_ = -1;
    QList<qreal> previewWidths_;
    // Natural widths of the cells of table rows, by row text, header or not and active cells:
    // moving the caret in a large table measures only the rows whose look changed.
    mutable QHash<size_t, QList<qreal>> naturalWidths_;
    bool source_ = false;
    bool frontMatterFolded_ = false;
    QFont text_;
    QFont mono_;
    qreal hiddenAdvance_ = 0;
    qreal textLineHeight_ = 18;
    qreal textCharWidth_ = 8;
    qreal monoLineHeight_ = 16;
    qreal monoCharWidth_ = 8;
    plumacode::Theme theme_;
    qreal lineHeight_ = 1.45;      // multiples of the font height
    qreal codeLineHeight_ = 1.25;
    qreal maxWidth_ = 760;
    QColor fg_, faint_, codeBg_, quoteBar_, accent_, background_, heading_, quoteText_, tableBorder_,
        tableHeaderBg_, checkbox_;
};

}  // namespace plumamd

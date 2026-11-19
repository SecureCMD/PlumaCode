// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD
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
    void setActiveRange(int from, int to);
    void setSourceMode(bool on);
    bool sourceMode() const { return source_; }
    void setBaseDirectory(const QString& dir) { images_->setBaseDirectory(dir); }
    ImageStore* imageStore() const { return images_; }
    // MD-07: the placeholder of a blocked remote image at `point`; clicking it allows them.
    bool remoteImageAt(const QPointF& point) const;
    void setRemoteImagesAllowed(bool allowed) { images_->setRemoteAllowed(allowed); }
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
    // A rendered table cell: its text laid out on one line with its inline formats.
    struct TableCell {
        std::shared_ptr<QTextLayout> layout;
        Align align = Align::None;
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
        // Rendered table metrics (header block only)
        QList<QList<TableCell>> tableRows;
        QList<qreal> columnWidths;
        qreal rowHeight = 0;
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
    bool blockShowsMarkers(int blockNumber, const QTextBlock& block) const;

    // Geometry
    qreal blockTop(int blockNumber) const;
    int blockAtY(qreal y) const;
    qreal contentLeft() const;
    qreal contentWidth() const;

    // Formatting and painting
    QList<QTextLayout::FormatRange> formatsFor(const LineInfo& info, bool active, bool inTable) const;
    QTextCharFormat charFormat(const LineInfo& info, quint8 role, quint8 syntax, bool active, bool inTable) const;
    void drawListMarker(QPainter* painter, const QRectF& box, const LineInfo& info, const QTextBlock& block) const;
    void measureTable(Block& header, const TableRange& range);
    void drawTable(QPainter* painter, const Block& header, qreal y) const;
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
    int activeFrom_ = -1;
    int activeTo_ = -1;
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

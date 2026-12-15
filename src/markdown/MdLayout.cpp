// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "markdown/MdLayout.h"

#include "core/ColourCodes.h"
#include "core/SyntaxHighlighter.h"
#include "markdown/MdTable.h"
#include "markdown/MdText.h"

#include <QApplication>
#include <QFontDatabase>
#include <QDir>
#include <QElapsedTimer>
#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QRegularExpression>
#include <QTextBlock>
#include <QTextDocument>

#include <algorithm>
#include <array>
#include <numeric>

namespace plumamd {
namespace {

constexpr qreal kSidePadding = 32;
constexpr qreal kTopPadding = 24;
constexpr qreal kBottomPadding = 120;
constexpr qreal kQuoteIndent = 16;
constexpr qreal kCodeIndent = 12;
constexpr qreal kListIndent = 24;  // per list level; the gutter holds the bullet or checkbox
constexpr qreal kCheckboxSize = 14;
constexpr qreal kCellPaddingH = 10;
constexpr qreal kCellPaddingV = 6;
constexpr qreal kTableMargin = 8;
constexpr qreal kCellLineFactor = 1.2;  // line spacing inside table cells
constexpr qreal kMinColumn = 2 * kCellPaddingH + 16;

// E-09: the colour codes of `text` between `from` and `to` on their colour (blended with
// `background` when it has alpha), with black or white text, over the `ranges` already there;
// not those with hidden parts (a link's address).
void addColourCodes(QList<QTextLayout::FormatRange>& ranges, const QString& text, int from, int to, const QColor& background) {
    if (to - from < 4 || !QStringView(text).sliced(from, to - from).contains(u'#')) return;
    const qsizetype before = ranges.size();
    for (const plumacode::colours::ColourCode& code : plumacode::colours::find(QStringView(text).sliced(from, to - from))) {
        const int start = from + int(code.start);
        const int end = start + int(code.length);
        bool hidden = false;
        for (qsizetype k = 0; k < before && !hidden; ++k) {
            const QTextLayout::FormatRange& r = ranges.at(k);
            hidden = r.start < end && r.start + r.length > start && r.format.foreground().color().alpha() == 0 &&
                     r.format.foreground().style() != Qt::NoBrush;
        }
        if (hidden) continue;
        QTextCharFormat f;
        const auto rgb = [](quint32 v) { return QColor::fromRgb(QRgb(0xFF000000u | v)); };
        const quint32 shown = plumacode::colours::over(code, background.rgb() & 0xFFFFFF);
        f.setBackground(rgb(shown));
        f.setForeground(rgb(plumacode::colours::textOn(shown)));
        ranges.append({start, int(code.length), f});
    }
}
// A pipe of a table drawn as a grid is this wide, so that no cell text fits on a line with it;
// cell text that does not wrap is laid out on lines narrower than that.
constexpr qreal kWall = 300000;
constexpr qreal kNoWrapWidth = 100000;


// Minimum chunk size: re-parsing ~64 lines costs microseconds, and fewer chunks means less
// bookkeeping memory.
constexpr int kMinChunkLines = 64;

bool isCodeKind(LineKind kind) {
    return kind == LineKind::Code || kind == LineKind::FenceMarker || kind == LineKind::Html ||
           kind == LineKind::FrontMatter;
}

// Reads document lines in order without a lookup per line.
class DocumentLines {
public:
    explicit DocumentLines(QTextDocument* doc, bool bulk) : doc_(doc) {
        if (bulk) lines_ = doc->toRawText().split(QChar::ParagraphSeparator);
    }
    QString operator()(int i) {
        if (!lines_.isEmpty()) return lines_.value(i);
        if (!(block_.isValid() && number_ == i)) {
            block_ = (block_.isValid() && number_ + 1 == i) ? block_.next() : doc_->findBlockByNumber(i);
            number_ = i;
        }
        return block_.text();
    }

private:
    QTextDocument* doc_;
    QStringList lines_;
    QTextBlock block_;
    int number_ = -1;
};

bool isTableKind(LineKind kind) {
    return kind == LineKind::TableRow || kind == LineKind::TableSeparator;
}

}  // namespace

MdLayout::MdLayout(QTextDocument* document) : QAbstractTextDocumentLayout(document) {
    options_.frontMatter = true;
    images_ = new ImageStore(this);
    connect(images_, &ImageStore::changed, this, &MdLayout::imageChanged);
    rebuildAll();
}

// ---------------------------------------------------------------------------------------------
// Configuration

void MdLayout::setTheme(const plumacode::Theme& theme) {
    theme_ = theme;
    images_->setDark(plumacode::markdownIsDark(theme));  // MD-19
    const plumacode::Theme::Markdown& m = theme.markdown;
    QFont text = QApplication::font();
    if (!m.fontFamily.isEmpty()) text.setFamilies(m.fontFamily.split(u',', Qt::SkipEmptyParts));
    text.setPointSizeF(m.fontSize);
    QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    if (!m.monoFontFamily.isEmpty()) mono.setFamilies(m.monoFontFamily.split(u',', Qt::SkipEmptyParts));
    mono.setPointSizeF(m.monoFontSize);
    text_ = text;
    mono_ = mono;
    QFont hidden = mono_;
    hidden.setPixelSize(1);
    hiddenAdvance_ = QFontMetricsF(hidden).horizontalAdvance(QLatin1Char('x'));
    const QFontMetricsF tm(text_);
    const QFontMetricsF mm(mono_);
    textLineHeight_ = tm.height();
    textCharWidth_ = tm.averageCharWidth();
    monoLineHeight_ = mm.height();
    monoCharWidth_ = mm.averageCharWidth();
    lineHeight_ = m.lineHeight;
    codeLineHeight_ = m.codeLineHeight;
    maxWidth_ = m.maxWidth;

    auto color = [](plumacode::Rgb rgb) { return QColor::fromRgb(QRgb(rgb)); };
    const plumacode::Theme::Markdown::Colors& c = m.colors;
    background_ = color(c.background);
    fg_ = color(c.text);
    heading_ = color(c.heading);
    faint_ = color(c.marker);
    accent_ = color(c.link);
    codeBg_ = color(c.codeBackground);
    quoteBar_ = color(c.quoteBar);
    quoteText_ = color(c.quoteText);
    tableBorder_ = color(c.tableBorder);
    tableHeaderBg_ = color(c.tableHeaderBackground);
    checkbox_ = color(c.checkbox);

    naturalWidths_.clear();
    invalidateAll();  // fonts, colours and spacing are baked into the block layouts
    notifyChanged();
}

void MdLayout::setViewportWidth(qreal width) {
    if (qFuzzyCompare(width, viewportWidth_)) return;
    viewportWidth_ = width;
    invalidateAll();
    notifyChanged();
}

void MdLayout::setCellSelection(const CellRange& range, const QColor& background) {
    cellSelection_ = range.valid() ? range : CellRange{};
    cellSelectionBg_ = background;
}

void MdLayout::setTablesWrapByDefault(bool on) {
    if (on == tablesWrap_) return;
    tablesWrap_ = on;
    invalidateAll();
    notifyChanged();
}

void MdLayout::setSourceMode(bool on) {
    if (on == source_) return;
    source_ = on;
    invalidateAll();
    notifyChanged();
}

void MdLayout::setActiveRange(int from, int to, int caret, int selectionFrom, int selectionTo) {
    const bool blocksChanged = from != activeFrom_ || to != activeTo_;
    if (!blocksChanged && caret == caret_ && selectionFrom == selectionFrom_ && selectionTo == selectionTo_) return;
    QTextDocument* doc = document();
    const int maxPos = doc->characterCount() - 1;
    auto invalidatePositions = [&](int f, int t) {
        if (f < 0) return;
        const int a = doc->findBlock(std::clamp(f, 0, maxPos)).blockNumber();
        const int z = doc->findBlock(std::clamp(t, 0, maxPos)).blockNumber();
        for (int k = a; k <= z; ++k) invalidateWithTable(k);
    };
    // Tables drawn as grids show the markers of the cells under the caret or the selection.
    auto invalidateTablesAt = [&](std::initializer_list<int> positions) {
        if (blocks_.empty()) return;
        for (int p : positions)
            if (p >= 0) invalidateWithTable(doc->findBlock(std::clamp(p, 0, maxPos)).blockNumber());
    };
    if (blocksChanged) invalidatePositions(activeFrom_, activeTo_);
    invalidateTablesAt({caret_, selectionFrom_, selectionTo_});
    activeFrom_ = from;
    activeTo_ = to;
    caret_ = caret;
    selectionFrom_ = selectionFrom;
    selectionTo_ = selectionTo;
    if (blocksChanged) invalidatePositions(activeFrom_, activeTo_);
    invalidateTablesAt({caret_, selectionFrom_, selectionTo_});
    emit update();
}

void MdLayout::setTablesAsSource(bool on) {
    if (on == tablesAsSource_) return;
    tablesAsSource_ = on;
    invalidateAll();
    notifyChanged();
}

// ---------------------------------------------------------------------------------------------
// Structure maintenance

void MdLayout::rebuildAll() {
    const int n = document()->blockCount();
    blocks_.assign(n, Block{});
    tops_.assign(n + 1, 0);
    tops_[0] = kTopPadding;
    topsValid_ = 1;
    refsDirty_ = true;
    reparse(0, n - 1, false);
}

void MdLayout::documentChanged(int from, int /*charsRemoved*/, int charsAdded) {
    QElapsedTimer timer;
    timer.start();

    QTextDocument* doc = document();
    const int newCount = doc->blockCount();
    const int oldCount = static_cast<int>(blocks_.size());
    const int maxPos = doc->characterCount() - 1;

    int first = doc->findBlock(std::clamp(from, 0, maxPos)).blockNumber();
    int lastNew = doc->findBlock(std::clamp(from + charsAdded, 0, maxPos)).blockNumber();
    int lastOld = lastNew - (newCount - oldCount);

    if (oldCount == 0 || first < 0 || lastNew < first || lastOld < first - 1 || lastOld >= oldCount) {
        rebuildAll();
    } else {
        // Qt reports generous ranges (the first edit after setPlainText() covers half the
        // document; typing accumulates the whole edit block). Trim blocks whose content did not
        // change from both ends so that only the really edited blocks are rebuilt. Block
        // revisions cannot be used for this: undo/redo restores old revision numbers.
        auto unchanged = [](const QTextBlock& b, const Block& cached) {
            return b.length() - 1 == cached.chars && qHash(b.text()) == cached.hash;
        };
        QTextBlock head = doc->findBlockByNumber(first);
        while (first <= lastNew && first <= lastOld && unchanged(head, blocks_[first])) {
            ++first;
            head = head.next();
        }
        // Trimmed tail blocks are matched by content, not by QTextBlock identity. Qt 6.8 keeps
        // the identity of the block that retains the text (verified by a test), but laying
        // them out again is cheap and keeps the cache independent of that detail.
        QTextBlock tail = doc->findBlockByNumber(lastNew);
        while (lastNew >= first && lastOld >= first && unchanged(tail, blocks_[lastOld])) {
            blocks_[lastOld].exact = false;
            --lastNew;
            --lastOld;
            tail = tail.previous();
        }
        if (lastNew >= first || lastOld >= first) spliceBlocks(first, lastOld, lastNew);
    }

    stats_.lastChangeMicros = timer.nsecsElapsed() / 1000;
    notifyChanged();
}

void MdLayout::spliceBlocks(int first, int lastOld, int lastNew) {
    // Definitions inside removed lines may disappear from the reference map.
    bool definitionsRemoved = false;
    for (int i = first; i <= lastOld; ++i) {
        const Block& blk = blocks_[i];
        if (blk.chunk && !blk.chunk->definitions.empty()) definitionsRemoved = true;
    }
    if (lastOld >= first) blocks_.erase(blocks_.begin() + first, blocks_.begin() + lastOld + 1);
    if (lastNew >= first) {
        blocks_.insert(blocks_.begin() + first, static_cast<size_t>(lastNew - first + 1), Block{});
    }
    tops_.resize(blocks_.size() + 1);
    topsValid_ = std::min(topsValid_, static_cast<size_t>(first) + 1);

    reparse(first, lastNew, definitionsRemoved);

    // Table membership around the edit may have changed (a separator typed or deleted). Inner
    // blocks are new and not laid out yet; only runs of table lines crossing the edges matter.
    for (int k : {first - 1, first, lastNew, lastNew + 1}) invalidateWithTable(k);
}

// Blocks [first, lastNew] are new (no chunk); the others keep the chunks of the previous
// parse. Parses again from the start of the chunk that contained the line before the edit, and
// stops at the first boundary after the edit where an old chunk starts: from there on, the old
// parse is still valid because both parses start from the same state (only the document open).
void MdLayout::reparse(int first, int lastNew, bool definitionsRemoved) {
    const int n = static_cast<int>(blocks_.size());
    if (n == 0) return;
    int start = std::clamp(first, 0, n);
    if (start > 0) {
        const Block& prev = blocks_[start - 1];
        // The edit starts a fresh chunk only if the previous chunk really ended at a cut there
        // (a chunk that reached the end of the document may have blocks still open).
        if (prev.chunk && (prev.localLine + 1 < prev.chunk->lineCount() || !prev.chunk->endsAtCut))
            start = start - 1 - prev.localLine;
    }
    auto oldChunkStart = [this, lastNew](int i) {
        return i > lastNew && blocks_[i].chunk && blocks_[i].localLine == 0;
    };

    DocumentLines lines(document(), lastNew - start > 1000);
    const LineProvider provider = [&lines](int i) { return lines(i); };
    bool definitionsChanged = definitionsRemoved;
    int line = start;
    while (line < n) {
        const int chunkStart = line;
        const CutPredicate cut = [&](int next) { return oldChunkStart(next) || next - chunkStart >= kMinChunkLines; };
        auto chunk = std::make_shared<const Chunk>(parseChunk(provider, line, n, cut, options_));
        if (!chunk->definitions.empty()) definitionsChanged = true;
        const int end = line + chunk->lineCount();
        const Chunk* previous = nullptr;
        for (int i = line; i < end; ++i) {
            Block& blk = blocks_[i];
            if (blk.chunk && blk.chunk.get() != previous) {
                previous = blk.chunk.get();
                if (!previous->definitions.empty()) definitionsChanged = true;
            }
            const int local = i - line;
            const LineMeta& meta = chunk->lines[size_t(local)];
            const NodeType type = chunk->tree[meta.node].type;
            const QStringView text = chunk->line(local);
            blk.chunk = chunk;
            blk.localLine = local;
            blk.mono = type == NodeType::CodeBlock || type == NodeType::HtmlBlock;
            // The chunk holds the sanitized text (lone surrogates replaced, same length); the
            // cache key is the document's own text.
            blk.hash = qHash(lines(i));
            blk.chars = static_cast<int>(text.size());
            blk.parsed = false;
            blk.tableGeometry.reset();
            blk.exact = false;
            blk.imageHeight = 0;
            blk.textHeight = estimateHeight(blk.chars, blk.mono);
            heightChanged(i);
        }
        line = end;
        if (line > lastNew && (line >= n || oldChunkStart(line))) break;
    }

    if (definitionsChanged) {
        // Link references resolve across the whole document: every description may change.
        refsDirty_ = true;
        naturalWidths_.clear();
        for (Block& blk : blocks_) {
            blk.parsed = false;
            blk.tableGeometry.reset();
            blk.exact = false;
        }
    }
}

const References& MdLayout::references() const {
    if (refsDirty_) {
        refs_.clear();
        for (const Block& blk : blocks_)
            if (blk.chunk && blk.localLine == 0) addDefinitions(refs_, blk.chunk->definitions);
        refsDirty_ = false;
    }
    return refs_;
}

void MdLayout::invalidate(int blockNumber) {
    if (blockNumber >= 0 && blockNumber < static_cast<int>(blocks_.size())) {
        blocks_[blockNumber].exact = false;
        blocks_[blockNumber].tableGeometry.reset();
    }
}

// Invalidates a block and, if it is a table line, the whole run of table lines around it
// (whether or not they still form a valid table).
void MdLayout::invalidateWithTable(int blockNumber) {
    const int n = static_cast<int>(blocks_.size());
    if (blockNumber < 0 || blockNumber >= n) return;
    invalidate(blockNumber);
    ensureParsed(blockNumber);
    // Tables and the front matter are laid out as a unit: invalidate the whole run.
    auto group = [](LineKind kind) {
        return isTableKind(kind) ? 1 : kind == LineKind::FrontMatter ? 2 : 0;
    };
    const int g = group(blocks_[blockNumber].info().kind);
    if (g == 0) return;
    for (int k = blockNumber - 1; k >= 0; --k) {
        ensureParsed(k);
        invalidate(k);  // for a table, the line above may be its options line
        if (group(blocks_[k].info().kind) != g) break;
    }
    for (int k = blockNumber + 1; k < n; ++k) {
        ensureParsed(k);
        if (group(blocks_[k].info().kind) != g) break;
        invalidate(k);
    }
}

// Width, mode or font change: every block needs a new layout. Heights are re-estimated so that
// the scroll range is roughly right before the blocks are laid out for real.
void MdLayout::invalidateAll() {
    for (Block& blk : blocks_) {
        blk.exact = false;
        blk.tableGeometry.reset();
        blk.imageHeight = 0;
        blk.textHeight = estimateHeight(blk.chars, blk.mono);
    }
    topsValid_ = 1;
}

void MdLayout::heightChanged(int blockNumber) {
    topsValid_ = std::min(topsValid_, static_cast<size_t>(blockNumber) + 1);
    scheduleSizeNotification();
}

// ---------------------------------------------------------------------------------------------
// Per-block work

void MdLayout::ensureParsed(int blockNumber) const {
    Block& blk = blocks_[blockNumber];
    if (blk.parsed) return;
    const QString text = document()->findBlockByNumber(blockNumber).text();
    // Qt may query the layout in the middle of an edit, before documentChanged() reports it
    // (e.g. during setPlainText). The parse is stale then: answer with plain text, uncached.
    if (!inSync() || !blk.chunk || qHash(text) != blk.hash) {
        auto plain = std::make_shared<LineInfo>();
        plain->kind = LineKind::Paragraph;
        plain->roles.fill(RoleText, text.size());
        blk.infoData = std::move(plain);
        ++stats_.blocksParsed;
        return;
    }
    // Describe the whole paragraph at once: its inline content spans its lines.
    const int base = blockNumber - blk.localLine;
    describeLines(*blk.chunk, blk.localLine, references(), options_, [this, base](int local, LineInfo&& info) {
        Block& b = blocks_[base + local];
        if (b.parsed) return;
        b.infoData = std::make_shared<const LineInfo>(std::move(info));
        b.parsed = true;
        ++stats_.blocksParsed;
    });
}

bool MdLayout::inSync() const {
    return static_cast<int>(blocks_.size()) == document()->blockCount();
}

const LineInfo* MdLayout::lineInfo(int blockNumber) const {
    if (blockNumber < 0 || blockNumber >= static_cast<int>(blocks_.size())) return nullptr;
    ensureParsed(blockNumber);
    return &blocks_[blockNumber].info();
}

qreal MdLayout::estimateHeight(int chars, bool monoLine) const {
    const bool mono = source_ || monoLine;
    const qreal charWidth = mono ? monoCharWidth_ : textCharWidth_;
    const qreal lineHeight = mono ? monoLineHeight_ * codeLineHeight_ : textLineHeight_ * lineHeight_;
    const int perLine = std::max(1, static_cast<int>(contentWidth() / std::max<qreal>(1, charWidth)));
    const int lines = std::max(1, (chars + perLine - 1) / perLine);
    return lines * lineHeight;
}

MdLayout::TableRange MdLayout::tableRange(int blockNumber) const {
    ensureParsed(blockNumber);
    if (!isTableKind(blocks_[blockNumber].info().kind)) return {};
    const int n = static_cast<int>(blocks_.size());
    int first = blockNumber;
    while (first > 0) {
        ensureParsed(first - 1);
        if (!isTableKind(blocks_[first - 1].info().kind)) break;
        --first;
    }
    int last = blockNumber;
    while (last + 1 < n) {
        ensureParsed(last + 1);
        if (!isTableKind(blocks_[last + 1].info().kind)) break;
        ++last;
    }
    // A table is a header row followed by a separator row.
    if (last <= first || blocks_[first].info().kind != LineKind::TableRow ||
        blocks_[first + 1].info().kind != LineKind::TableSeparator) {
        return {};
    }
    return {first, last};
}

MdLayout::TableRange MdLayout::frontMatterRange(int blockNumber) const {
    ensureParsed(blockNumber);
    if (blocks_[blockNumber].info().kind != LineKind::FrontMatter) return {};
    int first = blockNumber;
    while (first > 0 && !blocks_[first].info().blockStart) {
        ensureParsed(first - 1);
        --first;
    }
    int last = blockNumber;
    const int n = static_cast<int>(blocks_.size());
    while (last + 1 < n && !blocks_[last].info().blockEnd) {
        ensureParsed(last + 1);
        ++last;
    }
    return {first, last};
}

bool MdLayout::lineActive(int blockNumber, const QTextBlock& block) const {
    if (const TableRange table = tableRange(blockNumber); table.valid()) return rangeActive(table.first, table.last);
    if (const TableRange fm = frontMatterRange(blockNumber); fm.valid()) return rangeActive(fm.first, fm.last);
    return isActive(block);
}

bool MdLayout::isActive(const QTextBlock& block) const {
    if (activeFrom_ < 0) return false;
    const int start = block.position();
    const int end = start + block.length() - 1;  // position of the paragraph separator
    return start <= activeTo_ && end >= activeFrom_;
}

bool MdLayout::rangeActive(int firstBlock, int lastBlock) const {
    if (activeFrom_ < 0) return false;
    const QTextBlock first = document()->findBlockByNumber(firstBlock);
    const QTextBlock last = document()->findBlockByNumber(lastBlock);
    return first.position() <= activeTo_ && last.position() + last.length() - 1 >= activeFrom_;
}

void MdLayout::ensureLaidOut(int blockNumber) const {
    if (blockNumber < 0 || blockNumber >= static_cast<int>(blocks_.size())) return;
    if (blocks_[blockNumber].exact) return;
    const_cast<MdLayout*>(this)->layoutBlock(blockNumber);
}

void MdLayout::layoutBlock(int blockNumber) {
    const QTextBlock b = document()->findBlockByNumber(blockNumber);
    ensureParsed(blockNumber);
    Block& blk = blocks_[blockNumber];
    const qreal oldHeight = blk.height();

    const TableRange table = tableRange(blockNumber);
    const bool inTable = table.valid();
    const TableRange frontMatter = frontMatterRange(blockNumber);
    const bool active = lineActive(blockNumber, b);
    const bool showMarkers = active || source_;
    const bool renderedTable = !source_ && inTable && !tableShownAsSource(table);
    // Front matter outside editing: a "Properties" header, the YAML (unless folded), no fences.
    const bool propertiesBox = !source_ && frontMatter.valid() && !active;
    const bool foldHeader = propertiesBox && blockNumber == frontMatter.first;
    const bool foldedAway = propertiesBox && !foldHeader &&
                            (frontMatterFolded_ || blockNumber == frontMatter.last);
    const qreal width = contentWidth();
    const LineInfo& info = blk.info();

    // A row of a table drawn as a grid, or the options line above one.
    const bool hiddenOptions = !source_ && !inTable && !isActive(b) && isOptionsLine(blockNumber) &&
                               !tableShownAsSource(tableRange(blockNumber + 1));
    if (renderedTable || hiddenOptions) {
        blk.foldHeader = false;
        blk.checkbox = QRectF();
        blk.listMarker = QRectF();
        blk.imageHeight = 0;
        blk.imageWidth = 0;
        blk.tableRow.reset();
        blk.hidden = false;
        qreal h = 0;
        if (renderedTable) {
            h = layoutTableRow(blockNumber, b, table);
        } else {
            b.layout()->beginLayout();
            b.layout()->endLayout();
            blk.hidden = true;
        }
        blk.textHeight = h;
        blk.exact = blk.parsed;
        ++stats_.blocksLaidOut;
        if (!qFuzzyCompare(oldHeight + 1, blk.height() + 1)) heightChanged(blockNumber);
        return;
    }
    blk.tableRow.reset();

    QTextLayout* tl = b.layout();
    QTextOption option;
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    tl->setTextOption(option);
    tl->setFont(source_ ? mono_ : text_);
    QList<QTextLayout::FormatRange> formats = formatsFor(info, showMarkers, inTable);
    addColourCodes(formats, b.text(), 0, int(b.text().size()), background_);
    tl->setFormats(formats);

    qreal indent = 0;
    qreal topPad = 0;
    if (!source_) {
        indent = info.quoteDepth * kQuoteIndent + info.listDepth * kListIndent;
        if (showMarkers && info.prefixEnd > 0 && (info.quoteDepth > 0 || info.listDepth > 0)) {
            // On the active line the container syntax ("> ", "  - ") is visible: move the line
            // left by its width so that the content does not jump when the cursor enters.
            const qreal prefix = QFontMetricsF(text_).horizontalAdvance(b.text().left(info.prefixEnd));
            indent = std::max<qreal>(0, indent - prefix);
        }
        switch (info.kind) {
        case LineKind::Code: indent += kCodeIndent; break;
        case LineKind::FrontMatter:
            if (!showMarkers) indent += kCodeIndent;
            break;
        case LineKind::Heading:
            if (info.blockStart) topPad = info.headingLevel <= 2 ? textLineHeight_ * 0.6 : textLineHeight_ * 0.3;
            break;
        default: break;
        }
    }

    qreal h = topPad;
    tl->beginLayout();
    if (!foldHeader && !foldedAway) {
        const qreal lineWidth = std::max<qreal>(50, width - indent - (info.kind == LineKind::Code ? kCodeIndent : 0));
        // Line spacing: each line gets `factor` times its height, the text centred in it.
        const qreal factor = (source_ || isCodeKind(info.kind)) ? codeLineHeight_ : lineHeight_;
        for (QTextLine line = tl->createLine(); line.isValid(); line = tl->createLine()) {
            line.setLineWidth(lineWidth);
            const qreal lh = line.height();
            line.setPosition(QPointF(indent, h + lh * (factor - 1) / 2));
            h += lh * factor;
        }
    }
    tl->endLayout();
    tl->setPosition(QPointF(0, 0));  // blocks are positioned through blockBoundingRect()

    blk.hidden = false;
    blk.foldHeader = foldHeader;
    if (foldHeader) {
        h = textLineHeight_ * 1.6;
    } else if (foldedAway) {
        h = 0;
        blk.hidden = true;
    }
    if (!source_ && !showMarkers && info.kind == LineKind::Rule) {
        h = textLineHeight_;  // the hidden "---" is replaced by a drawn line
    }

    blk.imageHeight = 0;
    blk.imageWidth = 0;
    if (!source_ && !info.imagePath.isEmpty()) {
        // Never decodes here: a missing image is requested and arrives later (imageChanged).
        const ImageStore::Entry& entry = images_->request(info.imagePath);
        blk.imageState = entry.state;
        if (entry.state == ImageStore::State::Ready) {
            const QSizeF natural = entry.image.deviceIndependentSize();
            blk.imageWidth = std::min(natural.width(), width);
            blk.imageHeight = natural.height() * (blk.imageWidth / std::max<qreal>(1, natural.width())) + 12;
        } else if (entry.state != ImageStore::State::Loading) {
            blk.imageWidth = width;
            blk.imageHeight = textLineHeight_ * 2 + 12;  // placeholder box
        }
    }

    blk.checkbox = QRectF();
    blk.listMarker = QRectF();
    if (!showMarkers && !source_ && tl->lineCount() > 0 && info.listDepth > 0) {
        const QTextLine firstLine = tl->lineAt(0);
        const qreal gutter = indent - kListIndent;
        if (info.task) {
            blk.checkbox = QRectF(gutter + 4, firstLine.y() + (firstLine.height() - kCheckboxSize) / 2, kCheckboxSize,
                                  kCheckboxSize);
        } else if (info.listMarker >= 0) {
            blk.listMarker = QRectF(gutter, firstLine.y(), kListIndent - 6, firstLine.height());
        }
    }

    blk.textHeight = h;
    blk.exact = blk.parsed;  // a mid-edit layout is provisional, like its classification
    ++stats_.blocksLaidOut;
    if (!qFuzzyCompare(oldHeight + 1, blk.height() + 1)) heightChanged(blockNumber);
}

// ---------------------------------------------------------------------------------------------
// Geometry

qreal MdLayout::contentWidth() const {
    return std::max<qreal>(200, std::min(viewportWidth_ - 2 * kSidePadding, maxWidth_));
}

qreal MdLayout::contentLeft() const {
    return std::max(kSidePadding, (viewportWidth_ - contentWidth()) / 2);
}

qreal MdLayout::blockTop(int blockNumber) const {
    const size_t target = static_cast<size_t>(blockNumber);
    while (topsValid_ <= target) {
        tops_[topsValid_] = tops_[topsValid_ - 1] + blocks_[topsValid_ - 1].height();
        ++topsValid_;
    }
    return tops_[target];
}

int MdLayout::blockAtY(qreal y) const {
    const int n = static_cast<int>(blocks_.size());
    if (n == 0) return 0;
    blockTop(n);  // make every position valid
    const auto it = std::upper_bound(tops_.begin(), tops_.begin() + n, y);
    return std::clamp(static_cast<int>(it - tops_.begin()) - 1, 0, n - 1);
}

QSizeF MdLayout::documentSize() const {
    return QSizeF(viewportWidth_, blockTop(static_cast<int>(blocks_.size())) + kBottomPadding);
}

QRectF MdLayout::frameBoundingRect(QTextFrame*) const {
    return QRectF(QPointF(0, 0), documentSize());
}

QRectF MdLayout::blockBoundingRect(const QTextBlock& block) const {
    const int n = block.blockNumber();
    if (n < 0 || n >= static_cast<int>(blocks_.size())) return {};
    ensureLaidOut(n);
    return QRectF(contentLeft(), blockTop(n), contentWidth(), blocks_[n].height());
}

int MdLayout::hitTest(const QPointF& point, Qt::HitTestAccuracy) const {
    if (blocks_.empty()) return 0;
    // Laying out the candidate can move it; settle on a block whose exact geometry contains y.
    int i = blockAtY(point.y());
    for (int attempt = 0; attempt < 4; ++attempt) {
        ensureLaidOut(i);
        const int again = blockAtY(point.y());
        if (again == i) break;
        i = again;
    }

    const QTextBlock target = document()->findBlockByNumber(i);
    const Block& blk = blocks_[i];
    const QTextLayout* tl = target.layout();
    if (blk.tableRow) {
        // A table drawn as a grid: the cell under the point, then the line of the cell.
        const TableRowLayout& row = *blk.tableRow;
        const QPointF local = point - QPointF(contentLeft(), blockTop(i));
        int c = 0;
        while (c + 1 < row.cells.size() && local.x() >= row.cells.at(c + 1).rect.left()) ++c;
        if (row.cells.isEmpty()) return target.position();
        const TableCellLines& cell = row.cells.at(c);
        if (cell.firstLine < 0) return target.position() + cell.begin;
        for (int l = cell.firstLine; l <= cell.lastLine; ++l) {
            const QTextLine line = tl->lineAt(l);
            if (local.y() < line.y() + line.height() || l == cell.lastLine)
                return target.position() + std::clamp(line.xToCursor(local.x()), cell.begin, cell.end);
        }
    }
    if (!source_ && blk.hidden) {
        // A hidden table line (the delimiter row) belongs to the table's first line.
        const TableRange table = tableRange(i);
        return document()->findBlockByNumber(table.valid() ? table.first : i).position();
    }
    if (tl->lineCount() == 0) return target.position();

    const QPointF local = point - QPointF(contentLeft(), blockTop(i));
    for (int l = 0; l < tl->lineCount(); ++l) {
        const QTextLine line = tl->lineAt(l);
        if (local.y() < line.y() + line.height() || l == tl->lineCount() - 1) {
            return target.position() + line.xToCursor(local.x());
        }
    }
    return target.position();
}

bool MdLayout::frontMatterHeaderAt(const QPointF& point) const {
    if (source_ || blocks_.empty()) return false;
    const int i = blockAtY(point.y());
    ensureLaidOut(i);
    return blocks_[i].foldHeader && point.y() >= blockTop(i) && point.y() < blockTop(i) + blocks_[i].height();
}

void MdLayout::toggleFrontMatter() {
    frontMatterFolded_ = !frontMatterFolded_;
    if (!blocks_.empty()) invalidateWithTable(0);
    notifyChanged();
}

int MdLayout::taskBlockAt(const QPointF& point) const {
    if (source_ || blocks_.empty()) return -1;
    const int i = blockAtY(point.y());
    ensureLaidOut(i);
    const QRectF box = blocks_[i].checkbox;
    if (box.isNull()) return -1;
    const QRectF global = box.translated(contentLeft(), blockTop(i));
    return global.adjusted(-4, -4, 4, 4).contains(point) ? i : -1;
}

// ---------------------------------------------------------------------------------------------
// Formatting

QTextCharFormat MdLayout::charFormat(const LineInfo& info, quint8 role, quint8 syntax, bool active,
                                     bool inTable) const {
    const bool codeLine = isCodeKind(info.kind);
    const bool sourceTable = !source_ && active && inTable;  // tables are edited as aligned source
    QFont font = (source_ || codeLine || sourceTable || (role & RoleCode)) ? mono_ : text_;

    if (info.kind == LineKind::Heading) {
        font.setBold(true);
        if (!source_) font.setPointSizeF(text_.pointSizeF() * theme_.markdown.headingScale.at(info.headingLevel - 1));
    }
    if (role & RoleBold) font.setBold(true);
    if (role & RoleItalic) font.setItalic(true);
    if ((role & RoleStrike) && !(role & RoleMarker)) font.setStrikeOut(true);

    QTextCharFormat format;
    if ((role & RoleMarker) && !active && !source_) {
        // Hidden marker, shown again when the block is active. A 1 px monospace font gives every
        // glyph the same advance; a negative letter spacing of exactly that advance collapses
        // the run to zero width without removing characters from the document.
        QFont hidden = mono_;
        hidden.setPixelSize(1);
        hidden.setLetterSpacing(QFont::AbsoluteSpacing, -hiddenAdvance_);
        format.setFont(hidden);
        format.setForeground(Qt::transparent);
        return format;
    }

    format.setFont(font);
    format.setForeground(info.kind == LineKind::Heading && !source_ ? heading_ : fg_);
    if (role & (RoleMarker | RoleMeta)) {
        format.setForeground(faint_);
    } else if (role & RoleLink) {
        format.setForeground(accent_);
        format.setFontUnderline(true);
    }
    if ((role & RoleCode) && !(role & RoleMarker) && !codeLine) format.setBackground(codeBg_);
    if (syntax != 0 && !(role & RoleMarker)) {
        const plumacode::TextStyle& style = theme_.style(plumacode::Token(syntax));
        if (style.hasColor) format.setForeground(QColor::fromRgb(QRgb(style.color)));
        if (style.bold) format.setFontWeight(QFont::Bold);
        if (style.italic) format.setFontItalic(true);
    }
    if (info.quoteDepth > 0 && !(role & RoleMarker) && !source_) {
        format.setForeground(quoteText_);
    }
    return format;
}

QList<QTextLayout::FormatRange> MdLayout::formatsFor(const LineInfo& info, bool active,
                                                     bool inTable) const {
    QList<QTextLayout::FormatRange> ranges;
    const qsizetype n = info.roles.size();
    const bool hasSyntax = info.syntax.size() == n;
    auto syntaxAt = [&](qsizetype i) -> quint8 { return hasSyntax ? info.syntax.at(i) : 0; };
    qsizetype start = 0;
    while (start < n) {
        const quint8 role = info.roles.at(start);
        const quint8 syntax = syntaxAt(start);
        qsizetype end = start + 1;
        while (end < n && info.roles.at(end) == role && syntaxAt(end) == syntax) ++end;
        ranges.append({static_cast<int>(start), static_cast<int>(end - start),
                       charFormat(info, role, syntax, active, inTable)});
        start = end;
    }
    return ranges;
}

// An image finished loading (or failed): lay out again the lines that show it.
void MdLayout::imageChanged(const QString& url) {
    bool any = false;
    for (Block& blk : blocks_) {
        if (blk.parsed && blk.info().imagePath == url) {
            blk.exact = false;
            any = true;
        }
    }
    if (any) notifyChanged();
}

bool MdLayout::remoteImageAt(const QPointF& point) const {
    if (source_ || blocks_.empty()) return false;
    const int i = blockAtY(point.y());
    ensureLaidOut(i);
    const Block& blk = blocks_[i];
    if (blk.imageHeight <= 0 || blk.imageState != ImageStore::State::Blocked) return false;
    const QRectF rect(contentLeft(), blockTop(i) + blk.textHeight + 6, blk.imageWidth, blk.imageHeight - 12);
    return rect.contains(point);
}

void MdLayout::drawImagePlaceholder(QPainter* painter, const QRectF& rect, const QString& text) const {
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setPen(QPen(quoteBar_, 1, Qt::DashLine));
    painter->setBrush(codeBg_);
    painter->drawRoundedRect(rect.adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
    QFont font = text_;
    font.setPointSizeF(text_.pointSizeF() * 0.85);
    painter->setFont(font);
    painter->setPen(faint_);
    painter->drawText(rect.adjusted(12, 0, -12, 0), Qt::AlignVCenter | Qt::AlignLeft | Qt::TextWordWrap, text);
    painter->restore();
}

// ---------------------------------------------------------------------------------------------
// Painting

// ---------------------------------------------------------------------------------------------
// Tables

bool MdLayout::tableShownAsSource(const TableRange& table) const {
    if (!table.valid() || !rangeActive(table.first, table.last)) return false;
    if (tablesAsSource_) return true;
    // The delimiter row has no cell: with the caret on it the table shows its Markdown.
    const QTextBlock separator = document()->findBlockByNumber(table.first + 1);
    return caret_ >= separator.position() && caret_ < separator.position() + separator.length();
}

bool MdLayout::isOptionsLine(int blockNumber) const {
    if (blockNumber + 1 >= static_cast<int>(blocks_.size())) return false;
    ensureParsed(blockNumber);
    if (blocks_[blockNumber].info().kind != LineKind::Html) return false;  // cheap test first
    const TableRange table = tableRange(blockNumber + 1);
    if (!table.valid() || table.first != blockNumber + 1) return false;
    return table::parseOptions(document()->findBlockByNumber(blockNumber).text()).has_value();
}

int MdLayout::tableFirst(int blockNumber) const {
    if (blockNumber < 0 || blockNumber >= static_cast<int>(blocks_.size())) return -1;
    const TableRange table = tableRange(blockNumber);
    return table.valid() ? table.first : -1;
}

int MdLayout::tableLast(int first) const {
    if (first < 0 || first >= static_cast<int>(blocks_.size())) return -1;
    return tableRange(first).last;
}

int MdLayout::tableRowCount(int first) const {
    if (first < 0 || first >= static_cast<int>(blocks_.size())) return 0;
    const TableRange table = tableRange(first);
    return table.valid() ? table.last - table.first : 0;
}

int MdLayout::tableColumnCount(int first) const {
    if (tableFirst(first) != first) return 0;
    return int(blocks_[first].info().cells.size());
}

bool MdLayout::tableShowsGrid(int blockNumber) const {
    if (source_ || blockNumber < 0 || blockNumber >= static_cast<int>(blocks_.size())) return false;
    const TableRange table = tableRange(blockNumber);
    return table.valid() && !tableShownAsSource(table);
}

table::Options MdLayout::tableOptions(int first) const {
    if (first <= 0) return {};
    return table::parseOptions(document()->findBlockByNumber(first - 1).text()).value_or(table::Options{});
}

int MdLayout::tableOptionsBlock(int first) const {
    if (first <= 0) return -1;
    return table::parseOptions(document()->findBlockByNumber(first - 1).text()).has_value() ? first - 1 : -1;
}

MdLayout::Cell MdLayout::tableCell(int first, int row, int column) const {
    if (tableFirst(first) != first) return {};
    const TableRange table = tableRange(first);
    const int n = row == 0 ? first : first + 1 + row;
    if (row < 0 || n > table.last || column < 0 || column >= tableColumnCount(first)) return {};
    ensureParsed(n);
    const LineInfo& info = blocks_[n].info();
    const QTextBlock b = document()->findBlockByNumber(n);
    Cell cell;
    cell.first = first;
    cell.row = row;
    cell.column = column;
    if (column < info.cells.size()) {
        cell.begin = b.position() + info.cells.at(column).begin;
        cell.end = b.position() + info.cells.at(column).end;
    } else {
        cell.begin = cell.end = b.position() + b.length() - 1;
        cell.missing = true;
    }
    return cell;
}

MdLayout::Cell MdLayout::tableCellAt(int position) const {
    if (blocks_.empty()) return {};
    const QTextBlock b = document()->findBlock(position);
    if (!b.isValid()) return {};
    const int n = b.blockNumber();
    const TableRange table = tableRange(n);
    if (!table.valid() || n == table.first + 1) return {};
    const LineInfo& info = blocks_[n].info();
    const int rel = position - b.position();
    const int columns = tableColumnCount(table.first);
    int column = 0;
    for (int c = 0; c < info.cells.size() && c < columns; ++c)
        if (info.cells.at(c).begin <= rel) column = c;
    // After the last pipe of a row that lacks cells: the first cell it lacks.
    if (!info.cells.isEmpty() && info.cells.size() < columns && column == info.cells.size() - 1 &&
        b.text().mid(info.cells.last().end, rel - info.cells.last().end).contains(u'|'))
        column = int(info.cells.size());
    return tableCell(table.first, n == table.first ? 0 : n - table.first - 1, column);
}

int MdLayout::tableVerticalMove(int position, bool down) const {
    const Cell cell = tableCellAt(position);
    if (!cell.valid()) return -1;
    const QTextBlock b = document()->findBlock(position);
    const int n = b.blockNumber();
    ensureLaidOut(n);
    if (!blocks_[n].tableRow) return -1;
    const TableCellLines lines = blocks_[n].tableRow->cells.value(cell.column);
    const QTextLayout* tl = b.layout();
    const int rel = position - b.position();
    const int current = tl->lineForTextPosition(rel).lineNumber();
    const QTextLine currentLine = tl->lineAt(std::max(0, current));
    const qreal x = currentLine.isValid() ? currentLine.cursorToX(rel) : 0;
    if (lines.firstLine >= 0) {
        int index = current;
        if (index < lines.firstLine || index > lines.lastLine) index = current > lines.lastLine ? lines.lastLine : lines.firstLine;
        const int target = index + (down ? 1 : -1);
        if (target >= lines.firstLine && target <= lines.lastLine)
            return b.position() + std::clamp(tl->lineAt(target).xToCursor(x), lines.begin, lines.end);
    }
    const int row = cell.row + (down ? 1 : -1);
    if (row < 0 || row >= tableRowCount(cell.first)) return -1;
    const Cell other = tableCell(cell.first, row, cell.column);
    const int m = row == 0 ? cell.first : cell.first + 1 + row;
    ensureLaidOut(m);
    if (!blocks_[m].tableRow) return other.begin;
    const TableCellLines otherLines = blocks_[m].tableRow->cells.value(cell.column);
    if (otherLines.firstLine < 0) return other.begin;
    const QTextBlock ob = document()->findBlockByNumber(m);
    const QTextLine line = ob.layout()->lineAt(down ? otherLines.firstLine : otherLines.lastLine);
    return ob.position() + std::clamp(line.xToCursor(x), otherLines.begin, otherLines.end);
}

MdLayout::TableHit MdLayout::tableAt(const QPointF& point) const {
    if (source_ || blocks_.empty()) return {};
    int i = blockAtY(point.y());
    for (int attempt = 0; attempt < 4; ++attempt) {
        ensureLaidOut(i);
        const int again = blockAtY(point.y());
        if (again == i) break;
        i = again;
    }
    const Block& blk = blocks_[i];
    if (!blk.tableRow) return {};
    const TableRowLayout& row = *blk.tableRow;
    const QPointF local = point - QPointF(contentLeft(), blockTop(i));
    constexpr qreal grab = 4;
    constexpr qreal edge = 14;  // TB-10: how far outside the grid the row and column edges reach
    const bool header = row.header;
    if (local.y() < row.gridTop - (header ? edge : 0) || local.y() > row.gridTop + row.height) return {};
    qreal total = 0;
    for (qreal w : row.table->columns) total += w;
    if (local.x() < -edge || local.x() > total + grab) return {};
    if (local.y() < row.gridTop && local.x() < 0) return {};  // the corner
    const TableRange table = tableRange(i);
    TableHit hit;
    hit.rowEdge = local.x() < grab && local.y() >= row.gridTop;
    hit.columnEdge = header && !hit.rowEdge && local.y() < row.gridTop + grab;
    hit.first = table.first;
    hit.row = i == table.first ? 0 : i - table.first - 1;
    hit.column = 0;
    qreal x = 0;
    for (int c = 0; c < row.table->columns.size(); ++c) {
        if (local.x() >= x) hit.column = c;
        x += row.table->columns.at(c);
        if (std::abs(local.x() - x) <= grab) hit.border = c;
    }
    return hit;
}

QRectF MdLayout::tableRect(int first) const {
    if (tableFirst(first) != first) return {};
    const TableRange table = tableRange(first);
    for (int k = table.first; k <= table.last; ++k) ensureLaidOut(k);
    const int lastRow = table.last == table.first + 1 ? table.first : table.last;
    if (!blocks_[first].tableRow || !blocks_[lastRow].tableRow) return {};
    const TableRowLayout& head = *blocks_[first].tableRow;
    const TableRowLayout& tail = *blocks_[lastRow].tableRow;
    qreal total = 0;
    for (qreal w : head.table->columns) total += w;
    const qreal top = blockTop(first) + head.gridTop;
    const qreal bottom = blockTop(lastRow) + tail.gridTop + tail.height;
    return QRectF(contentLeft(), top, total, bottom - top);
}

QList<qreal> MdLayout::tableColumnWidths(int first) const {
    if (tableFirst(first) != first) return {};
    ensureLaidOut(first);
    return blocks_[first].tableRow ? blocks_[first].tableRow->table->columns : QList<qreal>();
}

void MdLayout::previewTableWidths(int first, const QList<qreal>& widths) {
    previewTable_ = widths.isEmpty() ? -1 : first;
    previewWidths_ = widths;
    invalidateWithTable(first);
    notifyChanged();
}

QString MdLayout::clippedCellText(const QPointF& point) const {
    const TableHit hit = tableAt(point);
    if (!hit.valid()) return {};
    const int n = hit.row == 0 ? hit.first : hit.first + 1 + hit.row;
    const Block& blk = blocks_[n];
    if (!blk.tableRow || hit.column >= blk.tableRow->cells.size()) return {};
    const TableCellLines& cell = blk.tableRow->cells.at(hit.column);
    if (!cell.clipped) return {};
    return document()->findBlockByNumber(n).text().mid(cell.begin, cell.end - cell.begin);
}

int MdLayout::shownCellEnd(const LineInfo::Cell& cell, const QString& text, int position) const {
    if (cell.begin >= cell.end || selectionFrom_ != selectionTo_ || caret_ <= position + cell.end) return cell.end;
    const int caret = caret_ - position;
    return caret <= plumamd::table::typedSpacesEnd(text, cell.end) ? caret : cell.end;
}

QList<QTextLayout::FormatRange> MdLayout::tableRowFormats(const LineInfo& info, const QString& text, int position,
                                                          bool header) const {
    QTextCharFormat hidden;
    QFont hiddenFont = mono_;
    hiddenFont.setPixelSize(1);
    hiddenFont.setLetterSpacing(QFont::AbsoluteSpacing, -hiddenAdvance_);
    hidden.setFont(hiddenFont);
    hidden.setForeground(Qt::transparent);
    QTextCharFormat wall;
    // Word spacing makes a space wide on its own; letter spacing (which Qt scales by the
    // font's dpi over the default dpi, rounded down) also covers a pipe.
    QFont wallFont = text_;
    wallFont.setLetterSpacing(QFont::AbsoluteSpacing, kWall);
    wallFont.setWordSpacing(kWall);
    wall.setFont(wallFont);
    wall.setForeground(Qt::transparent);

    // Between cells everything takes no room (pipes, spaces, cells beyond the header's) except
    // one wall right before each cell: the last space before it, else the pipe.
    QList<int> walls;
    for (qsizetype k = 1; k < info.cells.size(); ++k) {
        int w = info.cells.at(k).begin - 1;
        if (w >= 0 && text.at(w) != u' ' && text.at(w) != u'|') {
            while (w > info.cells.at(k - 1).end && text.at(w) != u'|') --w;
        }
        if (w >= 0) walls.append(w);
    }
    QList<QTextLayout::FormatRange> ranges;
    auto between = [&](int from, int to) {
        for (int i = from; i < to;) {
            const bool isWall = walls.contains(i);
            const int j = isWall ? i + 1 : [&] {
                int e = i + 1;
                while (e < to && !walls.contains(e)) ++e;
                return e;
            }();
            ranges.append({i, j - i, isWall ? wall : hidden});
            i = j;
        }
    };
    int pos = 0;
    for (const LineInfo::Cell& cell : info.cells) {
        between(pos, cell.begin);
        const int end = shownCellEnd(cell, text, position);
        // The cells under the caret or the selection show their markers, as the active line does.
        const bool active = selectionFrom_ >= 0 && position + cell.begin <= selectionTo_ &&
                            position + end >= selectionFrom_;
        for (int i = cell.begin; i < end;) {
            int j = i + 1;
            while (j < end && info.roles.value(j) == info.roles.value(i)) ++j;
            const quint8 role = info.roles.value(i) | (header ? RoleBold : 0);
            ranges.append({i, j - i, charFormat(info, role, 0, active, false)});
            i = j;
        }
        addColourCodes(ranges, text, cell.begin, end, background_);
        pos = end;
    }
    between(pos, int(text.size()));
    return ranges;
}

// The width each cell of a row needs to show its text on one line, padding included.
QList<qreal> MdLayout::measureCells(const LineInfo& info, const QString& text, int position, bool header) const {
    const auto formats = tableRowFormats(info, text, position, header);
    QList<qreal> widths;
    for (const LineInfo::Cell& cell : info.cells) {
        const int end = shownCellEnd(cell, text, position);
        QTextLayout measure(text.mid(cell.begin, end - cell.begin), text_);
        QList<QTextLayout::FormatRange> own;
        for (const QTextLayout::FormatRange& f : formats) {
            const int from = std::max(f.start, cell.begin);
            const int to = std::min(f.start + f.length, end);
            if (to > from) own.append({from - cell.begin, to - from, f.format});
        }
        measure.setFormats(own);
        measure.beginLayout();
        QTextLine line = measure.createLine();
        if (line.isValid()) line.setLineWidth(kNoWrapWidth);
        measure.endLayout();
        widths.append((line.isValid() ? line.naturalTextWidth() : 0) + 2 * kCellPaddingH);
    }
    return widths;
}

std::shared_ptr<const MdLayout::TableGeometry> MdLayout::tableGeometry(const TableRange& table) {
    if (blocks_[table.first].tableGeometry) return blocks_[table.first].tableGeometry;
    auto geometry = std::make_shared<TableGeometry>();
    const table::Options options = tableOptions(table.first);
    geometry->wrap = options.wraps(tablesWrap_);
    ensureParsed(table.first);
    const QList<LineInfo::Cell> headerCells = blocks_[table.first].info().cells;
    const int columns = int(headerCells.size());
    for (const LineInfo::Cell& c : headerCells) geometry->aligns.append(c.align);
    const qreal available = contentWidth();

    QList<qreal> widths;
    if (table.first == previewTable_ && previewWidths_.size() == columns) {
        widths = previewWidths_;
    } else if (!options.widths.isEmpty()) {
        qreal mean = 0;
        for (double w : options.widths) mean += w;
        mean /= options.widths.size();
        for (int c = 0; c < columns; ++c)
            widths.append(std::max(kMinColumn, available * (c < options.widths.size() ? options.widths.at(c) : mean) / 100));
    } else {
        // As wide as the text, when it fits.
        QList<qreal> natural(columns, kMinColumn);
        if (naturalWidths_.size() > 20000) naturalWidths_.clear();
        QTextBlock b = document()->findBlockByNumber(table.first);
        for (int r = table.first; r <= table.last && b.isValid(); ++r, b = b.next()) {
            if (r == table.first + 1) continue;
            ensureParsed(r);
            const LineInfo& info = blocks_[r].info();
            const int position = b.position();
            quint64 active = 0;
            int typed = 0;  // spaces just typed that show
            for (int c = 0; c < info.cells.size() && c < 64; ++c) {
                const LineInfo::Cell& cell = info.cells.at(c);
                const int end = shownCellEnd(cell, b.text(), position);
                typed += end - cell.end;
                if (selectionFrom_ >= 0 && position + cell.begin <= selectionTo_ && position + end >= selectionFrom_)
                    active |= quint64(1) << c;
            }
            const size_t key = qHashMulti(0, blocks_[r].hash, r == table.first, active, typed);
            auto cached = naturalWidths_.constFind(key);
            if (cached == naturalWidths_.cend()) {
                cached = naturalWidths_.insert(key, measureCells(info, b.text(), position, r == table.first));
            }
            for (int c = 0; c < columns && c < cached->size(); ++c) natural[c] = std::max(natural[c], cached->at(c));
        }
        widths = natural;
        qreal total = 0;
        for (qreal w : widths) total += w;
        if (total > available) {
            // Narrow columns keep their width; the others share what is left (and wrap, or
            // end in an ellipsis).
            QList<int> order(columns);
            std::iota(order.begin(), order.end(), 0);
            std::sort(order.begin(), order.end(), [&](int a, int b) { return natural[a] < natural[b]; });
            qreal left = available;
            for (int k = 0; k < columns; ++k) {
                const int c = order[k];
                widths[c] = std::min(natural[c], left / (columns - k));
                left -= widths[c];
            }
        }
    }
    qreal total = 0;
    for (qreal w : widths) total += w;
    if (total > available && total > 0)
        for (qreal& w : widths) w *= available / total;
    geometry->columns = widths;
    blocks_[table.first].tableGeometry = geometry;
    return geometry;
}

qreal MdLayout::layoutTableRow(int blockNumber, const QTextBlock& b, const TableRange& table) {
    QTextLayout* tl = b.layout();
    if (blockNumber == table.first + 1) {  // the delimiter row: no cells, not drawn
        tl->beginLayout();
        tl->endLayout();
        blocks_[blockNumber].hidden = true;
        return 0;
    }
    const std::shared_ptr<const TableGeometry> geometry = tableGeometry(table);
    Block& blk = blocks_[blockNumber];
    const LineInfo& info = blk.info();
    const QString text = b.text();
    const int length = int(text.size());
    const bool header = blockNumber == table.first;

    QTextOption option;
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    tl->setTextOption(option);
    tl->setFont(text_);
    tl->setFormats(tableRowFormats(info, text, b.position(), header));

    auto row = std::make_shared<TableRowLayout>();
    row->table = geometry;
    row->header = header;
    row->gridTop = header ? kTableMargin : 0;
    const int columns = int(geometry->columns.size());
    qreal x = 0;
    for (int c = 0; c < columns; ++c) {
        TableCellLines cell;
        if (c < info.cells.size()) {
            cell.begin = info.cells.at(c).begin;
            cell.end = shownCellEnd(info.cells.at(c), text, b.position());
        } else {
            cell.begin = cell.end = length;
        }
        cell.rect = QRectF(x, row->gridTop, geometry->columns.at(c), 0);
        x += geometry->columns.at(c);
        row->cells.append(cell);
    }
    const int present = std::min<int>(columns, int(info.cells.size()));

    // Lines in text order, cell by cell: the walls end the lines of a cell right before the
    // next one. A line without any of the cell's text (pipes, spaces) goes where the caret is
    // drawn for those positions: after the cell's text, or at its start.
    struct Placed {
        int cell;
        bool content;
    };
    QList<Placed> placed;
    tl->beginLayout();
    int pos = 0;
    for (int c = 0; c < std::max(1, present) && pos < length; ++c) {
        const int zoneEnd = c + 1 < present ? row->cells[c + 1].begin : length;
        while (pos < zoneEnd || (c == std::max(1, present) - 1 && pos < length)) {
            QTextLine line = tl->createLine();
            if (!line.isValid()) break;
            const qreal inner = columns > 0 ? geometry->columns.at(c) - 2 * kCellPaddingH : 1;
            line.setLineWidth(geometry->wrap ? std::max<qreal>(1, inner) : kNoWrapWidth);
            const int next = line.textStart() + line.textLength();
            const bool content = c < present && std::min(next, row->cells[c].end) > std::max(pos, row->cells[c].begin);
            placed.append({c, content});
            if (content) {
                TableCellLines& cell = row->cells[c];
                if (cell.firstLine < 0) cell.firstLine = line.lineNumber();
                cell.lastLine = line.lineNumber();
            }
            if (next <= pos) {
                pos = length;
                break;
            }
            pos = next;
        }
    }
    tl->endLayout();

    const qreal minimum = QFontMetricsF(text_).height() * kCellLineFactor;
    qreal contentHeight = minimum;
    auto alignOffset = [&](int column, qreal room, qreal width) {
        const Align align = geometry->aligns.value(column);
        if (align == Align::Right) return std::max<qreal>(0, room - width);
        if (align == Align::Center) return std::max<qreal>(0, (room - width) / 2);
        return qreal(0);
    };
    QList<qreal> cellY(columns, 0);
    QList<int> previous(columns, -1);  // last content line placed in each cell
    for (int l = 0; l < tl->lineCount() && l < placed.size(); ++l) {
        const int c = placed.at(l).cell;
        row->lineCells.append(c);
        QTextLine line = tl->lineAt(l);
        if (c >= columns) {
            line.setPosition(QPointF(0, row->gridTop + kCellPaddingV));
            continue;
        }
        TableCellLines& cell = row->cells[c];
        const qreal room = cell.rect.width() - 2 * kCellPaddingH;
        const qreal lh = line.height();
        if (placed.at(l).content) {
            // The cell's text only: the pipes and spaces around it, hidden, still take a little.
            const qreal x1 = line.cursorToX(std::max(line.textStart(), cell.begin));
            const qreal x2 = line.cursorToX(std::min(line.textStart() + line.textLength(), cell.end));
            const qreal width = x2 - x1;
            if (width > room + 0.5) cell.clipped = true;
            line.setPosition(QPointF(cell.rect.left() + kCellPaddingH + alignOffset(c, room, width) - x1,
                                     row->gridTop + kCellPaddingV + cellY[c] + lh * (kCellLineFactor - 1) / 2));
            cellY[c] += lh * kCellLineFactor;
            previous[c] = l;
        } else if (previous[c] >= 0) {
            const QTextLine last = tl->lineAt(previous[c]);
            line.setPosition(QPointF(last.x() + last.naturalTextWidth(), last.y()));
        } else {
            const qreal textHeight = QFontMetricsF(text_).height();
            line.setPosition(QPointF(cell.rect.left() + kCellPaddingH + alignOffset(c, room, 0),
                                     row->gridTop + kCellPaddingV + textHeight * (kCellLineFactor - 1) / 2));
        }
    }
    for (qreal y : cellY) contentHeight = std::max(contentHeight, y);
    row->height = contentHeight + 2 * kCellPaddingV;
    for (TableCellLines& cell : row->cells) cell.rect.setHeight(row->height);

    blk.tableRow = row;
    blk.hidden = false;
    const bool lastRow = blockNumber == table.last || (header && table.last == table.first + 1);
    return row->gridTop + row->height + (lastRow ? kTableMargin : 0);
}

void MdLayout::drawTableRow(QPainter* painter, const Block& blk, const QTextBlock& block, qreal top,
                            const QList<QTextLayout::FormatRange>& textSelections) const {
    const TableRowLayout& row = *blk.tableRow;
    const QPointF origin(contentLeft(), top);
    const qreal gridTop = top + row.gridTop;
    const qreal gridBottom = gridTop + row.height;
    qreal total = 0;
    for (qreal w : row.table->columns) total += w;
    QTextLayout* tl = block.layout();
    // TB-10: whole rows or columns selected: their cells filled, instead of the text selection.
    int rowIndex = -1;
    QList<QTextLayout::FormatRange> selections = textSelections;
    if (cellSelection_.valid()) {
        const TableRange table = tableRange(block.blockNumber());
        if (table.first == cellSelection_.first) {
            rowIndex = block.blockNumber() == table.first ? 0 : block.blockNumber() - table.first - 1;
            selections.clear();
        }
    }

    painter->save();
    if (row.header) painter->fillRect(QRectF(origin.x(), gridTop, total, row.height), tableHeaderBg_);
    for (int c = 0; c < row.cells.size(); ++c) {
        const TableCellLines& cell = row.cells.at(c);
        const QRectF rect = cell.rect.translated(origin);
        if (cellSelection_.contains(rowIndex, c)) painter->fillRect(rect, cellSelectionBg_);
        painter->save();
        painter->setClipRect(rect, Qt::IntersectClip);
        painter->setPen(fg_);
        // Only this cell's lines: text that does not fit must not show in the next cell.
        for (int l = 0; l < tl->lineCount() && l < row.lineCells.size(); ++l) {
            if (row.lineCells.at(l) != c) continue;
            const QTextLine line = tl->lineAt(l);
            const int lineStart = line.textStart();
            const int lineEnd = lineStart + line.textLength();
            for (const QTextLayout::FormatRange& selection : selections) {
                const int from = std::max(lineStart, selection.start);
                const int to = std::min(lineEnd, selection.start + selection.length);
                if (to <= from) continue;
                // A selection that goes on past the line fills the rest of the cell.
                const qreal x1 = line.cursorToX(from);
                const qreal x2 = to == lineEnd && selection.start + selection.length > lineEnd ? rect.right() - origin.x()
                                                                                              : line.cursorToX(to);
                painter->fillRect(QRectF(origin.x() + x1, origin.y() + line.y(), x2 - x1, line.height()),
                                  selection.format.background());
            }
            line.draw(painter, origin);
        }
        if (cell.clipped && cell.firstLine >= 0) {
            // Text that does not fit ends in an ellipsis; the tooltip shows all of it.
            const QTextLine first = tl->lineAt(cell.firstLine);
            const QString dots = QStringLiteral("…");
            const qreal ew = QFontMetricsF(text_).horizontalAdvance(dots) + 4;
            const QRectF box(rect.right() - kCellPaddingH - ew, origin.y() + first.y(), ew + kCellPaddingH - 1,
                             first.height());
            painter->fillRect(box, row.header ? tableHeaderBg_ : background_);
            painter->setFont(text_);
            painter->setPen(faint_);
            painter->drawText(QRectF(box.left() + 2, box.top(), ew, box.height()), Qt::AlignLeft | Qt::AlignVCenter, dots);
        }
        painter->restore();
    }
    painter->setPen(QPen(tableBorder_, 1));
    painter->drawLine(QPointF(origin.x(), gridTop), QPointF(origin.x() + total, gridTop));
    painter->drawLine(QPointF(origin.x(), gridBottom), QPointF(origin.x() + total, gridBottom));
    qreal x = origin.x();
    painter->drawLine(QPointF(x, gridTop), QPointF(x, gridBottom));
    for (qreal w : row.table->columns) {
        x += w;
        painter->drawLine(QPointF(x, gridTop), QPointF(x, gridBottom));
    }
    painter->restore();
}

void MdLayout::drawListMarker(QPainter* painter, const QRectF& box, const LineInfo& info,
                              const QTextBlock& block) const {
    painter->save();
    if (info.orderedList) {
        // The number as written ("3." or "3)"), right-aligned in the gutter.
        painter->setFont(text_);
        painter->setPen(faint_);
        painter->drawText(box, Qt::AlignRight | Qt::AlignVCenter,
                          block.text().mid(info.listMarker, info.listMarkerLength));
    } else {
        // Bullets by depth: filled circle, hollow circle, filled square.
        painter->setRenderHint(QPainter::Antialiasing);
        const QPointF c(box.right() - 6, box.center().y());
        const qreal r = 2.6;
        const int style = (info.listDepth - 1) % 3;
        painter->setPen(style == 1 ? QPen(fg_, 1.1) : Qt::NoPen);
        painter->setBrush(style == 1 ? QBrush(Qt::NoBrush) : QBrush(fg_));
        if (style == 2)
            painter->drawRect(QRectF(c.x() - r, c.y() - r, 2 * r, 2 * r));
        else
            painter->drawEllipse(c, r, r);
    }
    painter->restore();
}

void MdLayout::drawCheckbox(QPainter* painter, const QRectF& rect, bool checked) const {
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    if (checked) {
        painter->setPen(Qt::NoPen);
        painter->setBrush(checkbox_);
        painter->drawRoundedRect(rect, 3, 3);
        QPainterPath tick;
        tick.moveTo(rect.left() + rect.width() * 0.25, rect.top() + rect.height() * 0.52);
        tick.lineTo(rect.left() + rect.width() * 0.43, rect.top() + rect.height() * 0.70);
        tick.lineTo(rect.left() + rect.width() * 0.76, rect.top() + rect.height() * 0.32);
        painter->setPen(QPen(background_, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter->setBrush(Qt::NoBrush);
        painter->drawPath(tick);
    } else {
        painter->setPen(QPen(faint_, 1.2));
        painter->setBrush(Qt::NoBrush);
        painter->drawRoundedRect(rect, 3, 3);
    }
    painter->restore();
}

void MdLayout::draw(QPainter* painter, const PaintContext& context) {
    const int n = static_cast<int>(blocks_.size());
    if (n == 0) return;
    const QRectF clip = context.clip.isValid() ? context.clip : QRectF(QPointF(0, 0), documentSize());

    // Lay out the visible blocks first: estimated heights become exact and positions settle.
    for (int i = blockAtY(clip.top()); i < n && blockTop(i) <= clip.bottom(); ++i) ensureLaidOut(i);

    painter->save();
    const qreal left = contentLeft();
    const qreal width = contentWidth();
    int i = blockAtY(clip.top());
    for (QTextBlock b = document()->findBlockByNumber(i); b.isValid() && i < n; b = b.next(), ++i) {
        const qreal top = blockTop(i);
        if (top > clip.bottom()) break;
        ensureLaidOut(i);
        const Block& blk = blocks_[i];
        if (blk.hidden) continue;

        const LineKind kind = blk.info().kind;
        if (!source_) {
            const qreal quoteIndent = blk.info().quoteDepth * kQuoteIndent;
            for (int q = 0; q < blk.info().quoteDepth; ++q)
                painter->fillRect(QRectF(left + q * kQuoteIndent, top, 3, blk.height()), quoteBar_);
            if (kind == LineKind::FrontMatter) {
                painter->fillRect(QRectF(left - 4, top, width + 8, blk.height()), codeBg_);
                if (blk.foldHeader) {
                    QFont font = text_;
                    font.setPointSizeF(text_.pointSizeF() * 0.85);
                    font.setBold(true);
                    painter->setFont(font);
                    painter->setPen(faint_);
                    const QString label = (frontMatterFolded_ ? QStringLiteral("\u25B8  ") : QStringLiteral("\u25BE  ")) +
                                          tr("Properties");
                    painter->drawText(QRectF(left + 8, top, width, blk.height()), Qt::AlignVCenter | Qt::AlignLeft, label);
                    continue;
                }
            } else if (kind == LineKind::Code || kind == LineKind::FenceMarker) {
                painter->fillRect(QRectF(left + quoteIndent - 4, top, width - quoteIndent + 8, blk.height()), codeBg_);
            } else if (kind == LineKind::Rule && !isActive(b)) {
                painter->setPen(QPen(quoteBar_, 1));
                const qreal ly = top + blk.textHeight / 2;
                painter->drawLine(QPointF(left, ly), QPointF(left + width, ly));
            }
        }

        // Selections that intersect this block, in block-relative positions.
        QList<QTextLayout::FormatRange> selections;
        const int start = b.position();
        const int length = b.length();
        for (const Selection& s : context.selections) {
            const int from = std::max(s.cursor.selectionStart(), start);
            const int to = std::min(s.cursor.selectionEnd(), start + length);
            if (to > from) selections.append({from - start, to - from, s.format});
        }

        const QPointF origin(left, top);
        if (blk.tableRow) {
            drawTableRow(painter, blk, b, top, selections);
            if (context.cursorPosition >= start && context.cursorPosition < start + length) {
                // As tall as the text also on a line of hidden pipes and spaces (an empty cell).
                const int rel = context.cursorPosition - start;
                const QTextLine line = b.layout()->lineForTextPosition(rel);
                if (line.isValid()) {
                    const qreal height = std::max(line.height(), QFontMetricsF(text_).height());
                    painter->fillRect(QRectF(left + line.cursorToX(rel), top + line.y(), 2, height), fg_);
                }
            }
            continue;
        }
        painter->setPen(fg_);
        b.layout()->draw(painter, origin, selections, clip);

        if (!blk.checkbox.isNull()) {
            drawCheckbox(painter, blk.checkbox.translated(origin), blk.info().taskChecked);
        }
        if (!blk.listMarker.isNull()) drawListMarker(painter, blk.listMarker.translated(origin), blk.info(), b);
        if (blk.imageHeight > 0) {
            const QRectF target(left, top + blk.textHeight + 6, blk.imageWidth, blk.imageHeight - 12);
            const ImageStore::Entry& entry = images_->request(blk.info().imagePath);
            if (entry.state == ImageStore::State::Ready) {
                painter->setRenderHint(QPainter::SmoothPixmapTransform);
                painter->drawImage(target, entry.image);
            } else if (entry.state == ImageStore::State::Blocked) {
                drawImagePlaceholder(painter, target,
                                     tr("Remote image not loaded: %1 \u2014 click to load remote images")
                                         .arg(blk.info().imagePath));
            } else if (entry.state == ImageStore::State::Failed) {
                drawImagePlaceholder(painter, target, entry.error);
            }
        }
        if (context.cursorPosition >= start && context.cursorPosition < start + length) {
            painter->setPen(fg_);
            b.layout()->drawCursor(painter, origin, context.cursorPosition - start, 2);
        }
    }
    painter->restore();
}

// ---------------------------------------------------------------------------------------------
// Testing

int MdLayout::verifyConsistency(QString* report) const {
    QTextDocument* doc = document();
    const int n = doc->blockCount();
    if (static_cast<int>(blocks_.size()) != n) return n;

    // Fresh parse of the whole document.
    DocumentLines lines(doc, true);
    const LineProvider provider = [&lines](int i) { return lines(i); };
    std::vector<std::shared_ptr<const Chunk>> fresh;
    References refs;
    for (int line = 0; line < n;) {
        const int chunkStart = line;
        const CutPredicate cut = [chunkStart](int next) { return next - chunkStart >= kMinChunkLines; };
        fresh.push_back(std::make_shared<const Chunk>(parseChunk(provider, line, n, cut, options_)));
        addDefinitions(refs, fresh.back()->definitions);
        line += fresh.back()->lineCount();
    }
    std::vector<LineInfo> expected(static_cast<size_t>(n));
    int base = 0;
    for (const auto& chunk : fresh) {
        for (int l = 0; l < chunk->lineCount();) {
            int last = l;
            describeLines(*chunk, l, refs, options_, [&](int local, LineInfo&& info) {
                expected[static_cast<size_t>(base + local)] = std::move(info);
                last = std::max(last, local);
            });
            l = last + 1;
        }
        base += chunk->lineCount();
    }

    // What the cached chunks say about every line, parsed or not (stale chunks after an edit
    // must be caught even where nothing has been drawn yet).
    std::vector<LineInfo> cached(static_cast<size_t>(n));
    for (int k = 0; k < n;) {
        const Block& blk = blocks_[k];
        if (!blk.chunk || blk.localLine != 0) {
            ++k;
            continue;
        }
        const Chunk& chunk = *blk.chunk;
        for (int l = 0; l < chunk.lineCount() && k + l < n;) {
            int last = l;
            describeLines(chunk, l, references(), options_, [&](int local, LineInfo&& info) {
                if (k + local < n) cached[static_cast<size_t>(k + local)] = std::move(info);
                last = std::max(last, local);
            });
            l = last + 1;
        }
        k += chunk.lineCount();
    }

    int mismatches = 0;
    int i = 0;
    for (QTextBlock b = doc->begin(); b.isValid(); b = b.next(), ++i) {
        const Block& blk = blocks_[i];
        const QString text = b.text();
        const char* problem = nullptr;
        const LineInfo& want = expected[static_cast<size_t>(i)];
        if (!blk.chunk || blk.localLine >= blk.chunk->lineCount()) {
            problem = "no chunk";
        } else if (blk.chars != text.size() || blk.hash != qHash(text) ||
                   blk.chunk->line(blk.localLine) != [&] {
                       QString sanitized = text;
                       plumamd::text::sanitize(sanitized);
                       return sanitized;
                   }()) {
            problem = "text differs from the parsed line";
        } else if (blk.localLine != 0 && !(i > 0 && blocks_[i - 1].chunk == blk.chunk &&
                                           blocks_[i - 1].localLine == blk.localLine - 1)) {
            problem = "chunk lines out of sequence";
        } else if (!(cached[static_cast<size_t>(i)] == want)) {
            problem = "cached chunk describes the line differently than a fresh parse";
        } else if (blk.parsed && !(blk.info() == want)) {
            problem = "stored description differs from a fresh parse";
        } else if (blk.exact && !blk.hidden && !blk.foldHeader && !blk.tableRow) {
            // A block marked as laid out must own a laid-out QTextLayout (catches cache entries
            // that ended up attached to a different QTextBlock).
            auto formats = formatsFor(blk.info(), lineActive(i, b) || source_, tableRange(i).valid());
            addColourCodes(formats, b.text(), 0, int(b.text().size()), background_);
            if (b.layout()->lineCount() == 0 || b.layout()->formats() != formats) problem = "layout formats are stale";
        }
        if (problem && mismatches++ == 0 && report) {
            const LineInfo& have = blk.parsed ? blk.info() : cached[static_cast<size_t>(i)];
            *report = QStringLiteral("line %1 \"%2\": %3 (kind %4 vs %5, quote %6 vs %7, list %8 vs %9, parsed=%10)")
                          .arg(i).arg(text.left(40)).arg(QLatin1StringView(problem))
                          .arg(int(have.kind)).arg(int(want.kind)).arg(have.quoteDepth).arg(want.quoteDepth)
                          .arg(have.listDepth).arg(want.listDepth).arg(blk.parsed);
        }
    }
    return mismatches;
}

// ---------------------------------------------------------------------------------------------
// Notifications

void MdLayout::notifyChanged() {
    emit documentSizeChanged(documentSize());
    emit update();
}

// Lazy layout can change heights while painting or answering queries; tell the view about the
// new size asynchronously (coalesced) instead of re-entering it.
void MdLayout::scheduleSizeNotification() const {
    if (sizeNotificationPending_) return;
    sizeNotificationPending_ = true;
    auto* self = const_cast<MdLayout*>(this);
    QMetaObject::invokeMethod(
        self,
        [self] {
            self->sizeNotificationPending_ = false;
            emit self->documentSizeChanged(self->documentSize());
        },
        Qt::QueuedConnection);
}

}  // namespace plumamd

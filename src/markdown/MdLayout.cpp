// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "markdown/MdLayout.h"

#include "core/SyntaxHighlighter.h"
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

    invalidateAll();  // fonts, colours and spacing are baked into the block layouts
    notifyChanged();
}

void MdLayout::setViewportWidth(qreal width) {
    if (qFuzzyCompare(width, viewportWidth_)) return;
    viewportWidth_ = width;
    invalidateAll();
    notifyChanged();
}

void MdLayout::setSourceMode(bool on) {
    if (on == source_) return;
    source_ = on;
    invalidateAll();
    notifyChanged();
}

void MdLayout::setActiveRange(int from, int to) {
    if (from == activeFrom_ && to == activeTo_) return;
    QTextDocument* doc = document();
    const int maxPos = doc->characterCount() - 1;
    auto invalidatePositions = [&](int f, int t) {
        if (f < 0) return;
        const int a = doc->findBlock(std::clamp(f, 0, maxPos)).blockNumber();
        const int z = doc->findBlock(std::clamp(t, 0, maxPos)).blockNumber();
        for (int k = a; k <= z; ++k) invalidateWithTable(k);
    };
    invalidatePositions(activeFrom_, activeTo_);
    activeFrom_ = from;
    activeTo_ = to;
    invalidatePositions(activeFrom_, activeTo_);
    emit update();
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
        for (Block& blk : blocks_) {
            blk.parsed = false;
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
        if (group(blocks_[k].info().kind) != g) break;
        invalidate(k);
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
    const bool renderedTable = !source_ && inTable && !active;
    // Front matter outside editing: a "Properties" header, the YAML (unless folded), no fences.
    const bool propertiesBox = !source_ && frontMatter.valid() && !active;
    const bool foldHeader = propertiesBox && blockNumber == frontMatter.first;
    const bool foldedAway = propertiesBox && !foldHeader &&
                            (frontMatterFolded_ || blockNumber == frontMatter.last);
    const qreal width = contentWidth();
    const LineInfo& info = blk.info();

    QTextLayout* tl = b.layout();
    QTextOption option;
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    tl->setTextOption(option);
    tl->setFont(source_ ? mono_ : text_);
    tl->setFormats(formatsFor(info, showMarkers, inTable));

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
    if (!renderedTable && !foldHeader && !foldedAway) {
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
    blk.tableRows.clear();
    blk.columnWidths.clear();
    if (renderedTable) {
        if (blockNumber == table.first) {
            measureTable(blk, table);
            h = blk.tableRows.size() * blk.rowHeight + 2 * kTableMargin;
        } else {
            h = 0;
            blk.hidden = true;
        }
    } else if (!source_ && !showMarkers && info.kind == LineKind::Rule) {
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
    if (!source_ && (blk.hidden || !blk.tableRows.isEmpty())) {
        // Clicking a rendered table activates it at its first line.
        const TableRange table = tableRange(i);
        return document()->findBlockByNumber(table.valid() ? table.first : i).position();
    }
    const QTextLayout* tl = target.layout();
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

void MdLayout::measureTable(Block& header, const TableRange& range) {
    // One QTextLayout per cell, with the cell's inline formatting (markers hidden).
    int columns = 0;
    QTextBlock b = document()->findBlockByNumber(range.first);
    for (int r = range.first; r <= range.last && b.isValid(); ++r, b = b.next()) {
        if (r == range.first + 1) continue;  // delimiter row
        ensureParsed(r);
        const LineInfo& info = blocks_[r].info();
        const QString text = b.text();
        QList<TableCell> row;
        for (const LineInfo::Cell& c : info.cells) {
            TableCell cell;
            cell.align = c.align;
            cell.layout = std::make_shared<QTextLayout>(text.mid(c.begin, c.end - c.begin), text_);
            QList<QTextLayout::FormatRange> formats;
            for (int i = c.begin; i < c.end;) {
                int j = i + 1;
                while (j < c.end && info.roles.at(j) == info.roles.at(i)) ++j;
                const quint8 role = info.roles.at(i) | (info.tableHeader ? RoleBold : 0);
                formats.append({i - c.begin, j - i, charFormat(info, role, 0, false, false)});
                i = j;
            }
            cell.layout->setFormats(formats);
            cell.layout->beginLayout();
            QTextLine line = cell.layout->createLine();
            if (line.isValid()) line.setLineWidth(1e6);
            cell.layout->endLayout();
            row.append(cell);
        }
        if (header.tableRows.isEmpty()) columns = int(row.size());  // the header defines the columns
        header.tableRows.append(row);
    }

    header.columnWidths.fill(0, columns);
    for (const QList<TableCell>& row : header.tableRows) {
        for (qsizetype c = 0; c < row.size() && c < columns; ++c) {
            const QTextLine line = row.at(c).layout->lineAt(0);
            const qreal w = (line.isValid() ? line.naturalTextWidth() : 0) + 2 * kCellPaddingH;
            header.columnWidths[c] = std::max(header.columnWidths.at(c), w);
        }
    }
    qreal total = 0;
    for (qreal w : header.columnWidths) total += w;
    if (total > contentWidth()) {
        const qreal scale = contentWidth() / total;
        for (qreal& w : header.columnWidths) w *= scale;
    }
    header.rowHeight = QFontMetricsF(text_).height() + 2 * kCellPaddingV;
}

void MdLayout::drawTable(QPainter* painter, const Block& header, qreal y) const {
    painter->save();
    const qreal left = contentLeft();
    const qreal gridTop = y + kTableMargin;
    qreal totalWidth = 0;
    for (qreal w : header.columnWidths) totalWidth += w;

    painter->fillRect(QRectF(left, gridTop, totalWidth, header.rowHeight), tableHeaderBg_);
    qreal top = gridTop;
    for (const QList<TableCell>& row : header.tableRows) {
        qreal x = left;
        for (qsizetype c = 0; c < header.columnWidths.size(); ++c) {
            const qreal w = header.columnWidths.at(c);
            if (c < row.size()) {
                const TableCell& cell = row.at(c);
                const QTextLine line = cell.layout->lineAt(0);
                const qreal textWidth = line.isValid() ? line.naturalTextWidth() : 0;
                const qreal room = w - 2 * kCellPaddingH;
                qreal dx = kCellPaddingH;
                if (cell.align == Align::Right) dx += std::max<qreal>(0, room - textWidth);
                if (cell.align == Align::Center) dx += std::max<qreal>(0, (room - textWidth) / 2);
                const qreal dy = (header.rowHeight - (line.isValid() ? line.height() : 0)) / 2;
                painter->save();
                painter->setClipRect(QRectF(x, top, w, header.rowHeight));
                painter->setPen(fg_);
                cell.layout->draw(painter, QPointF(x + dx, top + dy));
                painter->restore();
            }
            x += w;
        }
        top += header.rowHeight;
    }

    painter->setPen(QPen(tableBorder_, 1));
    const qreal gridBottom = gridTop + header.tableRows.size() * header.rowHeight;
    for (qsizetype r = 0; r <= header.tableRows.size(); ++r) {
        const qreal ly = gridTop + r * header.rowHeight;
        painter->drawLine(QPointF(left, ly), QPointF(left + totalWidth, ly));
    }
    qreal x = left;
    painter->drawLine(QPointF(x, gridTop), QPointF(x, gridBottom));
    for (qreal w : header.columnWidths) {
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
            if (!blk.tableRows.isEmpty()) {
                drawTable(painter, blk, top);
                continue;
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
        } else if (blk.exact && !blk.hidden && !blk.foldHeader && blk.tableRows.isEmpty()) {
            // A block marked as laid out must own a laid-out QTextLayout (catches cache entries
            // that ended up attached to a different QTextBlock).
            const auto formats = formatsFor(blk.info(), lineActive(i, b) || source_, tableRange(i).valid());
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

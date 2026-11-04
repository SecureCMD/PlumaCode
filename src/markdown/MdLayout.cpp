// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "markdown/MdLayout.h"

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
constexpr qreal kMaxContentWidth = 760;
constexpr qreal kTopPadding = 24;
constexpr qreal kBottomPadding = 120;
constexpr qreal kQuoteIndent = 16;
constexpr qreal kCodeIndent = 12;
constexpr qreal kTaskIndent = 26;
constexpr qreal kCheckboxSize = 14;
constexpr qreal kCellPaddingH = 10;
constexpr qreal kCellPaddingV = 6;
constexpr qreal kTableMargin = 8;
constexpr std::array<qreal, 6> kHeadingScale{2.0, 1.6, 1.35, 1.15, 1.0, 0.95};

QColor mix(const QColor& a, const QColor& b, qreal t) {
    return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * t,
                            a.greenF() + (b.greenF() - a.greenF()) * t,
                            a.blueF() + (b.blueF() - a.blueF()) * t);
}

// Cell text without the simplest inline markers (until the real inline parser lands).
QString plainCell(QString cell) {
    static const QRegularExpression markers(QStringLiteral("\\*\\*|__|`|~~"));
    return cell.remove(markers);
}

// Cheap check used to propagate fenced-code state without a full parse.
bool isFenceLine(QStringView text) {
    qsizetype i = 0;
    while (i < text.size() && i < 3 && text.at(i) == QLatin1Char(' ')) ++i;
    return text.mid(i).startsWith(QLatin1String("```"));
}

bool isTableKind(LineKind kind) {
    return kind == LineKind::TableRow || kind == LineKind::TableSeparator;
}

}  // namespace

MdLayout::MdLayout(QTextDocument* document) : QAbstractTextDocumentLayout(document) {
    rebuildAll();
}

// ---------------------------------------------------------------------------------------------
// Configuration

void MdLayout::setFonts(const QFont& text, const QFont& mono) {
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
    invalidateAll();
    notifyChanged();
}

void MdLayout::setColors(const QPalette& palette) {
    fg_ = palette.color(QPalette::Text);
    background_ = palette.color(QPalette::Base);
    faint_ = mix(background_, fg_, 0.45);
    codeBg_ = mix(background_, fg_, 0.06);
    quoteBar_ = mix(background_, fg_, 0.25);
    accent_ = palette.color(QPalette::Link);
    invalidateAll();  // colours are baked into the block formats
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
    propagateFenceState(0, n - 1);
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
    if (lastOld >= first) blocks_.erase(blocks_.begin() + first, blocks_.begin() + lastOld + 1);
    if (lastNew >= first) {
        blocks_.insert(blocks_.begin() + first, static_cast<size_t>(lastNew - first + 1), Block{});
    }
    tops_.resize(blocks_.size() + 1);
    topsValid_ = std::min(topsValid_, static_cast<size_t>(first) + 1);

    propagateFenceState(first, lastNew);

    // Table membership around the edit may have changed (a separator typed or deleted). Inner
    // blocks are new and not laid out yet; only runs of table lines crossing the edges matter.
    for (int k : {first - 1, first, lastNew, lastNew + 1}) invalidateWithTable(k);
}

// Recomputes `fenceIn` from `from` downwards. Blocks up to `changedUpTo` are always reset;
// below that, propagation stops at the first block whose incoming state did not change.
void MdLayout::propagateFenceState(int from, int changedUpTo) {
    if (blocks_.empty()) return;
    QTextDocument* doc = document();
    QTextBlock block = doc->findBlockByNumber(from);
    bool fence = false;
    if (from > 0) {
        const QTextBlock prev = block.previous();
        const Block& p = blocks_[from - 1];
        fence = isFenceLine(prev.text()) ? !p.fenceIn : p.fenceIn;
    }
    // For large ranges (opening a file), read the whole text once instead of building one
    // QString per block. Block positions map 1:1 to offsets in toPlainText().
    const bool bulk = changedUpTo - from > 1000;
    const QString all = bulk ? doc->toPlainText() : QString();

    const int n = static_cast<int>(blocks_.size());
    for (int i = from; i < n && block.isValid(); ++i, block = block.next()) {
        Block& blk = blocks_[i];
        const bool reset = i <= changedUpTo;
        if (!reset && blk.fenceIn == fence) break;
        const int chars = block.length() - 1;
        const QString single = bulk ? QString() : block.text();
        const QStringView text = bulk ? QStringView(all).mid(block.position(), chars) : QStringView(single);
        const bool fenceLine = isFenceLine(text);
        blk.fenceIn = fence;
        blk.hash = qHash(text);
        blk.chars = chars;
        blk.parsed = false;
        blk.exact = false;
        blk.imageHeight = 0;
        blk.textHeight = estimateHeight(chars, fence);
        heightChanged(i);
        if (fenceLine) fence = !fence;
    }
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
    if (!isTableKind(blocks_[blockNumber].info.kind)) return;
    for (int k = blockNumber - 1; k >= 0; --k) {
        ensureParsed(k);
        if (!isTableKind(blocks_[k].info.kind)) break;
        invalidate(k);
    }
    for (int k = blockNumber + 1; k < n; ++k) {
        ensureParsed(k);
        if (!isTableKind(blocks_[k].info.kind)) break;
        invalidate(k);
    }
}

// Width, mode or font change: every block needs a new layout. Heights are re-estimated so that
// the scroll range is roughly right before the blocks are laid out for real.
void MdLayout::invalidateAll() {
    for (Block& blk : blocks_) {
        blk.exact = false;
        blk.imageHeight = 0;
        blk.textHeight = estimateHeight(blk.chars, blk.fenceIn);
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
    blk.info = parseLine(text, blk.fenceIn);
    // Qt may query the layout in the middle of an edit, before documentChanged() reports it
    // (e.g. during setPlainText). Only cache a result that matches the block's known content.
    blk.parsed = inSync() && qHash(text) == blk.hash;
    ++stats_.blocksParsed;
}

bool MdLayout::inSync() const {
    return static_cast<int>(blocks_.size()) == document()->blockCount();
}

const LineInfo* MdLayout::lineInfo(int blockNumber) const {
    if (blockNumber < 0 || blockNumber >= static_cast<int>(blocks_.size())) return nullptr;
    ensureParsed(blockNumber);
    return &blocks_[blockNumber].info;
}

qreal MdLayout::estimateHeight(int chars, bool fenceIn) const {
    const bool mono = source_ || fenceIn;
    const qreal charWidth = mono ? monoCharWidth_ : textCharWidth_;
    const qreal lineHeight = mono ? monoLineHeight_ : textLineHeight_;
    const int perLine = std::max(1, static_cast<int>(contentWidth() / std::max<qreal>(1, charWidth)));
    const int lines = std::max(1, (chars + perLine - 1) / perLine);
    return lines * lineHeight;
}

MdLayout::TableRange MdLayout::tableRange(int blockNumber) const {
    ensureParsed(blockNumber);
    if (!isTableKind(blocks_[blockNumber].info.kind)) return {};
    const int n = static_cast<int>(blocks_.size());
    int first = blockNumber;
    while (first > 0) {
        ensureParsed(first - 1);
        if (!isTableKind(blocks_[first - 1].info.kind)) break;
        --first;
    }
    int last = blockNumber;
    while (last + 1 < n) {
        ensureParsed(last + 1);
        if (!isTableKind(blocks_[last + 1].info.kind)) break;
        ++last;
    }
    // A table is a header row followed by a separator row.
    if (last <= first || blocks_[first].info.kind != LineKind::TableRow ||
        blocks_[first + 1].info.kind != LineKind::TableSeparator) {
        return {};
    }
    return {first, last};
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
    const bool active = inTable ? rangeActive(table.first, table.last) : isActive(b);
    const bool showMarkers = active || source_;
    const bool renderedTable = !source_ && inTable && !active;
    const qreal width = contentWidth();
    const LineInfo& info = blk.info;

    QTextLayout* tl = b.layout();
    QTextOption option;
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    tl->setTextOption(option);
    tl->setFont(source_ ? mono_ : text_);
    tl->setFormats(formatsFor(info, showMarkers, inTable));

    qreal indent = 0;
    qreal topPad = 0;
    if (!source_) {
        switch (info.kind) {
        case LineKind::Quote: indent = kQuoteIndent; break;
        case LineKind::Code: indent = kCodeIndent; break;
        case LineKind::Task: indent = showMarkers ? 0 : kTaskIndent; break;
        case LineKind::Heading:
            topPad = info.headingLevel <= 2 ? textLineHeight_ * 0.6 : textLineHeight_ * 0.3;
            break;
        default: break;
        }
    }

    qreal h = topPad;
    tl->beginLayout();
    if (!renderedTable) {
        const qreal lineWidth =
            std::max<qreal>(50, width - indent - (info.kind == LineKind::Code ? kCodeIndent : 0));
        for (QTextLine line = tl->createLine(); line.isValid(); line = tl->createLine()) {
            line.setLineWidth(lineWidth);
            line.setPosition(QPointF(indent, h));
            h += line.height();
        }
    }
    tl->endLayout();
    tl->setPosition(QPointF(0, 0));  // blocks are positioned through blockBoundingRect()

    blk.hidden = false;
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
    if (!source_ && info.kind == LineKind::Image) {
        if (const QImage* img = image(info.imagePath)) {
            const qreal dpr = img->devicePixelRatio();
            const qreal natural = img->width() / dpr;
            blk.imageWidth = std::min(natural, width);
            blk.imageHeight = img->height() / dpr * (blk.imageWidth / natural) + 12;
        }
    }

    blk.checkbox = QRectF();
    if (info.kind == LineKind::Task && !showMarkers && tl->lineCount() > 0) {
        const QTextLine firstLine = tl->lineAt(0);
        blk.checkbox = QRectF(4, firstLine.y() + (firstLine.height() - kCheckboxSize) / 2,
                              kCheckboxSize, kCheckboxSize);
    }

    blk.textHeight = h;
    blk.exact = blk.parsed;  // a mid-edit layout is provisional, like its classification
    ++stats_.blocksLaidOut;
    if (!qFuzzyCompare(oldHeight + 1, blk.height() + 1)) heightChanged(blockNumber);
}

// ---------------------------------------------------------------------------------------------
// Geometry

qreal MdLayout::contentWidth() const {
    return std::max<qreal>(200, std::min(viewportWidth_ - 2 * kSidePadding, kMaxContentWidth));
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

QTextCharFormat MdLayout::charFormat(const LineInfo& info, quint8 role, bool active,
                                     bool inTable) const {
    const bool codeLine = info.kind == LineKind::Code || info.kind == LineKind::FenceMarker;
    const bool sourceTable = !source_ && active && inTable;  // tables are edited as aligned source
    QFont font = (source_ || codeLine || sourceTable || (role & RoleCode)) ? mono_ : text_;

    if (info.kind == LineKind::Heading) {
        font.setBold(true);
        if (!source_) font.setPointSizeF(text_.pointSizeF() * kHeadingScale.at(info.headingLevel - 1));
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
    format.setForeground(fg_);
    if (role & RoleMarker) {
        format.setForeground(faint_);
    } else if (role & RoleLink) {
        format.setForeground(accent_);
        format.setFontUnderline(true);
    }
    if ((role & RoleCode) && !(role & RoleMarker) && !codeLine) format.setBackground(codeBg_);
    if (info.kind == LineKind::Quote && !(role & RoleMarker) && !source_) {
        format.setForeground(mix(fg_, background_, 0.25));
    }
    return format;
}

QList<QTextLayout::FormatRange> MdLayout::formatsFor(const LineInfo& info, bool active,
                                                     bool inTable) const {
    QList<QTextLayout::FormatRange> ranges;
    const qsizetype n = info.roles.size();
    qsizetype start = 0;
    while (start < n) {
        const quint8 role = info.roles.at(start);
        qsizetype end = start + 1;
        while (end < n && info.roles.at(end) == role) ++end;
        ranges.append({static_cast<int>(start), static_cast<int>(end - start),
                       charFormat(info, role, active, inTable)});
        start = end;
    }
    return ranges;
}

const QImage* MdLayout::image(const QString& path) const {
    // MD-07: remote resources are never fetched implicitly.
    if (path.startsWith(QLatin1String("http://")) || path.startsWith(QLatin1String("https://"))) {
        return nullptr;
    }
    auto it = images_.find(path);
    if (it == images_.end()) {
        it = images_.insert(path, QImage(QDir(baseDir_).absoluteFilePath(path)));
    }
    return it->isNull() ? nullptr : &it.value();
}

// ---------------------------------------------------------------------------------------------
// Painting

void MdLayout::measureTable(Block& header, const TableRange& range) {
    QTextBlock b = document()->findBlockByNumber(range.first);
    for (int r = range.first; r <= range.last && b.isValid(); ++r, b = b.next()) {
        if (r == range.first + 1) continue;  // separator row
        header.tableRows.append(tableCells(b.text()));
    }

    QFont bold = text_;
    bold.setBold(true);
    const QFontMetricsF fm(text_);
    const QFontMetricsF fmBold(bold);
    qsizetype columns = 0;
    for (const QStringList& row : header.tableRows) columns = std::max(columns, row.size());
    header.columnWidths.fill(0, columns);
    for (qsizetype r = 0; r < header.tableRows.size(); ++r) {
        const QFontMetricsF& m = r == 0 ? fmBold : fm;
        for (qsizetype c = 0; c < header.tableRows.at(r).size(); ++c) {
            const qreal w = m.horizontalAdvance(plainCell(header.tableRows.at(r).at(c))) + 2 * kCellPaddingH;
            header.columnWidths[c] = std::max(header.columnWidths.at(c), w);
        }
    }
    qreal total = 0;
    for (qreal w : header.columnWidths) total += w;
    if (total > contentWidth()) {
        const qreal scale = contentWidth() / total;
        for (qreal& w : header.columnWidths) w *= scale;
    }
    header.rowHeight = fm.height() + 2 * kCellPaddingV;
}

void MdLayout::drawTable(QPainter* painter, const Block& header, qreal y) const {
    painter->save();
    QFont bold = text_;
    bold.setBold(true);
    const qreal left = contentLeft();
    const qreal gridTop = y + kTableMargin;
    qreal totalWidth = 0;
    for (qreal w : header.columnWidths) totalWidth += w;

    painter->fillRect(QRectF(left, gridTop, totalWidth, header.rowHeight), codeBg_);
    qreal top = gridTop;
    for (qsizetype r = 0; r < header.tableRows.size(); ++r) {
        qreal x = left;
        painter->setFont(r == 0 ? bold : text_);
        painter->setPen(fg_);
        for (qsizetype c = 0; c < header.columnWidths.size(); ++c) {
            const QRectF cell(x, top, header.columnWidths.at(c), header.rowHeight);
            const QStringList& row = header.tableRows.at(r);
            const QString text = c < row.size() ? plainCell(row.at(c)) : QString();
            painter->drawText(cell.adjusted(kCellPaddingH, 0, -kCellPaddingH, 0),
                              Qt::AlignVCenter | Qt::AlignLeft, text);
            x += header.columnWidths.at(c);
        }
        top += header.rowHeight;
    }

    painter->setPen(QPen(quoteBar_, 1));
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

void MdLayout::drawCheckbox(QPainter* painter, const QRectF& rect, bool checked) const {
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    if (checked) {
        painter->setPen(Qt::NoPen);
        painter->setBrush(accent_);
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

        const LineKind kind = blk.info.kind;
        if (!source_) {
            if (kind == LineKind::Code || kind == LineKind::FenceMarker) {
                painter->fillRect(QRectF(left - 4, top, width + 8, blk.height()), codeBg_);
            } else if (kind == LineKind::Quote) {
                painter->fillRect(QRectF(left, top, 3, blk.height()), quoteBar_);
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
            drawCheckbox(painter, blk.checkbox.translated(origin), blk.info.taskChecked);
        }
        if (blk.imageHeight > 0) {
            if (const QImage* img = image(blk.info.imagePath)) {
                const QRectF target(left, top + blk.textHeight + 6, blk.imageWidth, blk.imageHeight - 12);
                painter->setRenderHint(QPainter::SmoothPixmapTransform);
                painter->drawImage(target, *img);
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
    if (static_cast<int>(blocks_.size()) != doc->blockCount()) return doc->blockCount();
    int mismatches = 0;
    bool fence = false;
    int i = 0;
    for (QTextBlock b = doc->begin(); b.isValid(); b = b.next(), ++i) {
        const Block& blk = blocks_[i];
        const QString text = b.text();
        bool ok = blk.fenceIn == fence && blk.chars == text.size() && blk.hash == qHash(text);
        // A block marked as laid out must own a laid-out QTextLayout (catches cache entries that
        // ended up attached to a different QTextBlock).
        if (ok && blk.exact && !blk.hidden && blk.tableRows.isEmpty()) {
            const TableRange table = tableRange(i);
            const bool active = table.valid() ? rangeActive(table.first, table.last) : isActive(b);
            const auto expected = formatsFor(blk.info, active || source_, table.valid());
            ok = b.layout()->lineCount() > 0 && b.layout()->formats() == expected;
        }
        if (ok && blk.parsed) {
            const LineInfo fresh = parseLine(text, fence);
            ok = fresh.kind == blk.info.kind && fresh.roles == blk.info.roles &&
                 fresh.headingLevel == blk.info.headingLevel && fresh.taskChecked == blk.info.taskChecked;
        }
        if (!ok && mismatches++ == 0 && report) {
            *report = QStringLiteral("block %1 \"%2\": cached fenceIn=%3 chars=%4 parsed=%5 kind=%6; "
                                     "expected fenceIn=%8 chars=%9 (exact=%10, layout lines=%11)")
                          .arg(i).arg(text.left(40)).arg(blk.fenceIn).arg(blk.chars).arg(blk.parsed)
                          .arg(static_cast<int>(blk.info.kind)).arg(fence).arg(text.size())
                          .arg(blk.exact).arg(b.layout()->lineCount());
        }
        if (isFenceLine(text)) fence = !fence;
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

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "MdLayout.h"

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

namespace proto {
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
constexpr std::array<qreal, 6> kHeadingScale{2.0, 1.6, 1.35, 1.15, 1.0, 0.95};

QColor mix(const QColor& a, const QColor& b, qreal t) {
    return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * t,
                            a.greenF() + (b.greenF() - a.greenF()) * t,
                            a.blueF() + (b.blueF() - a.blueF()) * t);
}

// Cell text without the simplest inline markers (prototype only).
QString plainCell(QString cell) {
    static const QRegularExpression markers(QStringLiteral("\\*\\*|__|`|~~"));
    return cell.remove(markers);
}

}  // namespace

MdLayout::MdLayout(QTextDocument* document) : QAbstractTextDocumentLayout(document) {}

void MdLayout::setFonts(const QFont& text, const QFont& mono) {
    text_ = text;
    mono_ = mono;
    QFont hidden = mono_;
    hidden.setPixelSize(1);
    hiddenAdvance_ = QFontMetricsF(hidden).horizontalAdvance(QLatin1Char('x'));
    notifyChanged();
}

void MdLayout::setColors(const QPalette& palette) {
    fg_ = palette.color(QPalette::Text);
    background_ = palette.color(QPalette::Base);
    faint_ = mix(background_, fg_, 0.45);
    codeBg_ = mix(background_, fg_, 0.06);
    quoteBar_ = mix(background_, fg_, 0.25);
    accent_ = palette.color(QPalette::Link);
    update();
}

void MdLayout::setViewportWidth(qreal width) {
    if (qFuzzyCompare(width, viewportWidth_)) return;
    viewportWidth_ = width;
    notifyChanged();
}

void MdLayout::setActiveRange(int from, int to) {
    if (from == activeFrom_ && to == activeTo_) return;
    activeFrom_ = from;
    activeTo_ = to;
    notifyChanged();
}

void MdLayout::setSourceMode(bool on) {
    if (on == source_) return;
    source_ = on;
    notifyChanged();
}

void MdLayout::documentChanged(int, int, int) {
    notifyChanged();
}

void MdLayout::notifyChanged() {
    relayout();
    emit documentSizeChanged(size_);
    emit update();
}

qreal MdLayout::contentWidth() const {
    return std::max<qreal>(200, std::min(viewportWidth_ - 2 * kSidePadding, kMaxContentWidth));
}

qreal MdLayout::contentLeft() const {
    return std::max(kSidePadding, (viewportWidth_ - contentWidth()) / 2);
}

bool MdLayout::isActive(const QTextBlock& block) const {
    if (activeFrom_ < 0) return false;
    const int start = block.position();
    const int end = start + block.length() - 1;  // position of the paragraph separator
    return start <= activeTo_ && end >= activeFrom_;
}

bool MdLayout::tableActive(int table) const {
    const Table& t = tables_.at(table);
    const QTextBlock first = document()->findBlockByNumber(t.first);
    const QTextBlock last = document()->findBlockByNumber(t.last);
    if (activeFrom_ < 0) return false;
    return first.position() <= activeTo_ && last.position() + last.length() - 1 >= activeFrom_;
}

const LineInfo* MdLayout::lineInfo(int blockNumber) const {
    if (blockNumber < 0 || blockNumber >= blocks_.size()) return nullptr;
    return &blocks_.at(blockNumber).info;
}

QTextCharFormat MdLayout::charFormat(const LineInfo& info, quint8 role, bool active) const {
    const bool codeLine = info.kind == LineKind::Code || info.kind == LineKind::FenceMarker;
    // `active` is already true for every row when the cursor is anywhere in the table.
    const bool sourceTable = !source_ && active &&
                             (info.kind == LineKind::TableRow || info.kind == LineKind::TableSeparator);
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

QList<QTextLayout::FormatRange> MdLayout::formatsFor(const LineInfo& info, bool active) const {
    QList<QTextLayout::FormatRange> ranges;
    const qsizetype n = info.roles.size();
    qsizetype start = 0;
    while (start < n) {
        const quint8 role = info.roles.at(start);
        qsizetype end = start + 1;
        while (end < n && info.roles.at(end) == role) ++end;
        ranges.append({static_cast<int>(start), static_cast<int>(end - start),
                       charFormat(info, role, active)});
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
        const QString full = QDir(baseDir_).absoluteFilePath(path);
        it = images_.insert(path, QImage(full));
    }
    return it->isNull() ? nullptr : &it.value();
}

void MdLayout::measureTable(Table& table) const {
    QFont bold = text_;
    bold.setBold(true);
    const QFontMetricsF fm(text_);
    const QFontMetricsF fmBold(bold);

    qsizetype columns = 0;
    for (const QStringList& row : table.rows) columns = std::max(columns, row.size());
    table.columnWidths.fill(0, columns);
    for (qsizetype r = 0; r < table.rows.size(); ++r) {
        const QFontMetricsF& m = r == 0 ? fmBold : fm;
        for (qsizetype c = 0; c < table.rows.at(r).size(); ++c) {
            const qreal w = m.horizontalAdvance(plainCell(table.rows.at(r).at(c))) + 2 * kCellPaddingH;
            table.columnWidths[c] = std::max(table.columnWidths.at(c), w);
        }
    }
    qreal total = 0;
    for (qreal w : table.columnWidths) total += w;
    if (total > contentWidth()) {
        const qreal scale = contentWidth() / total;
        for (qreal& w : table.columnWidths) w *= scale;
    }
    table.rowHeight = fm.height() + 2 * kCellPaddingV;
    table.height = table.rows.size() * table.rowHeight + 16;  // 8 px margin above and below
}

void MdLayout::relayout() {
    QElapsedTimer timer;
    timer.start();

    QTextDocument* doc = document();
    const int count = doc->blockCount();
    blocks_.resize(count);
    tables_.clear();

    // Pass 1: classify lines (fence state flows from top to bottom).
    bool inFence = false;
    int i = 0;
    for (QTextBlock b = doc->begin(); b.isValid(); b = b.next(), ++i) {
        blocks_[i] = Block{};
        blocks_[i].info = parseLine(b.text(), inFence);
        if (blocks_[i].info.kind == LineKind::FenceMarker) inFence = !inFence;
    }

    // Pass 2: tables = header row + separator + body rows.
    for (int k = 0; k < count;) {
        if (blocks_.at(k).info.kind == LineKind::TableRow && k + 1 < count &&
            blocks_.at(k + 1).info.kind == LineKind::TableSeparator) {
            Table table;
            table.first = k;
            int end = k + 2;
            while (end < count && blocks_.at(end).info.kind == LineKind::TableRow) ++end;
            table.last = end - 1;
            for (int r = table.first; r <= table.last; ++r) {
                if (r == table.first + 1) continue;
                table.rows.append(tableCells(doc->findBlockByNumber(r).text()));
            }
            const int id = static_cast<int>(tables_.size());
            tables_.append(table);
            for (int r = table.first; r <= table.last; ++r) blocks_[r].table = id;
            k = end;
        } else {
            ++k;
        }
    }

    // Pass 3: lay out every block.
    const qreal left = contentLeft();
    const qreal width = contentWidth();
    const qreal baseLine = QFontMetricsF(text_).height();
    qreal y = kTopPadding;
    i = 0;
    for (QTextBlock b = doc->begin(); b.isValid(); b = b.next(), ++i) {
        Block& blk = blocks_[i];
        const bool active = blk.table >= 0 ? tableActive(blk.table) : isActive(b);
        const bool showMarkers = active || source_;
        const bool renderedTable = !source_ && blk.table >= 0 && !tableActive(blk.table);

        QTextLayout* tl = b.layout();
        QTextOption option;
        option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        tl->setTextOption(option);
        tl->setFont(source_ ? mono_ : text_);
        tl->setFormats(formatsFor(blk.info, showMarkers));

        qreal indent = 0;
        qreal topPad = 0;
        if (!source_) {
            switch (blk.info.kind) {
            case LineKind::Quote: indent = kQuoteIndent; break;
            case LineKind::Code: indent = kCodeIndent; break;
            case LineKind::Task: indent = showMarkers ? 0 : kTaskIndent; break;
            case LineKind::Heading: topPad = blk.info.headingLevel <= 2 ? baseLine * 0.6 : baseLine * 0.3; break;
            default: break;
            }
        }

        qreal h = topPad;
        tl->beginLayout();
        if (!renderedTable) {
            for (QTextLine line = tl->createLine(); line.isValid(); line = tl->createLine()) {
                line.setLineWidth(std::max<qreal>(50, width - indent - (blk.info.kind == LineKind::Code ? kCodeIndent : 0)));
                line.setPosition(QPointF(indent, h));
                h += line.height();
            }
        }
        tl->endLayout();
        tl->setPosition(QPointF(0, 0));  // blocks are positioned through blockBoundingRect()

        if (renderedTable) {
            Table& table = tables_[blk.table];
            if (i == table.first) {
                measureTable(table);
                h = table.height;
            } else {
                h = 0;
                blk.hidden = true;
            }
        } else if (!source_ && !showMarkers && blk.info.kind == LineKind::Rule) {
            h = baseLine;  // the hidden "---" is replaced by a drawn line
        }

        if (!source_ && blk.info.kind == LineKind::Image) {
            if (const QImage* img = image(blk.info.imagePath)) {
                const qreal dpr = img->devicePixelRatio();
                const qreal natural = img->width() / dpr;
                blk.imageWidth = std::min(natural, width);
                blk.imageHeight = img->height() / dpr * (blk.imageWidth / natural) + 12;
            }
        }

        if (blk.info.kind == LineKind::Task && !showMarkers && !source_ && tl->lineCount() > 0) {
            const QTextLine first = tl->lineAt(0);
            blk.checkbox = QRectF(left + 4, y + first.y() + (first.height() - kCheckboxSize) / 2,
                                  kCheckboxSize, kCheckboxSize);
        }

        blk.y = y;
        blk.textHeight = h;
        y += blk.height();
    }

    size_ = QSizeF(viewportWidth_, y + kBottomPadding);
    lastLayoutUs_ = timer.nsecsElapsed() / 1000;
}

QRectF MdLayout::blockBoundingRect(const QTextBlock& block) const {
    const int n = block.blockNumber();
    if (n < 0 || n >= blocks_.size()) return {};
    const Block& blk = blocks_.at(n);
    return QRectF(contentLeft(), blk.y, contentWidth(), blk.height());
}

QRectF MdLayout::frameBoundingRect(QTextFrame*) const {
    return QRectF(QPointF(0, 0), size_);
}

int MdLayout::hitTest(const QPointF& point, Qt::HitTestAccuracy) const {
    QTextDocument* doc = document();
    QTextBlock target;
    int i = 0;
    for (QTextBlock b = doc->begin(); b.isValid() && i < blocks_.size(); b = b.next(), ++i) {
        const Block& blk = blocks_.at(i);
        if (blk.hidden) continue;
        target = b;
        if (point.y() < blk.y + blk.height()) break;
    }
    if (!target.isValid()) return 0;

    const Block& blk = blocks_.at(target.blockNumber());
    if (blk.table >= 0 && !source_ && !tableActive(blk.table)) {
        return target.position();  // clicking a rendered table activates it at its first line
    }
    const QTextLayout* tl = target.layout();
    if (tl->lineCount() == 0) return target.position();

    const QPointF local = point - QPointF(contentLeft(), blk.y);
    for (int l = 0; l < tl->lineCount(); ++l) {
        const QTextLine line = tl->lineAt(l);
        if (local.y() < line.y() + line.height() || l == tl->lineCount() - 1) {
            return target.position() + line.xToCursor(local.x());
        }
    }
    return target.position();
}

int MdLayout::taskBlockAt(const QPointF& point) const {
    if (source_) return -1;
    for (int i = 0; i < blocks_.size(); ++i) {
        const Block& blk = blocks_.at(i);
        if (!blk.checkbox.isNull() && blk.checkbox.adjusted(-4, -4, 4, 4).contains(point)) return i;
    }
    return -1;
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

void MdLayout::drawTable(QPainter* painter, const Table& table, qreal y) const {
    painter->save();
    QFont bold = text_;
    bold.setBold(true);
    qreal top = y + 8;
    qreal totalWidth = 0;
    for (qreal w : table.columnWidths) totalWidth += w;
    const qreal left = contentLeft();

    painter->fillRect(QRectF(left, top, totalWidth, table.rowHeight), codeBg_);
    for (qsizetype r = 0; r < table.rows.size(); ++r) {
        qreal x = left;
        painter->setFont(r == 0 ? bold : text_);
        painter->setPen(fg_);
        for (qsizetype c = 0; c < table.columnWidths.size(); ++c) {
            const QRectF cell(x, top, table.columnWidths.at(c), table.rowHeight);
            const QString text = c < table.rows.at(r).size() ? plainCell(table.rows.at(r).at(c)) : QString();
            painter->drawText(cell.adjusted(kCellPaddingH, 0, -kCellPaddingH, 0),
                              Qt::AlignVCenter | Qt::AlignLeft, text);
            x += table.columnWidths.at(c);
        }
        top += table.rowHeight;
    }
    // Grid
    painter->setPen(QPen(quoteBar_, 1));
    const qreal gridTop = y + 8;
    const qreal gridBottom = gridTop + table.rows.size() * table.rowHeight;
    for (qsizetype r = 0; r <= table.rows.size(); ++r) {
        const qreal ly = gridTop + r * table.rowHeight;
        painter->drawLine(QPointF(left, ly), QPointF(left + totalWidth, ly));
    }
    qreal x = left;
    painter->drawLine(QPointF(x, gridTop), QPointF(x, gridBottom));
    for (qreal w : table.columnWidths) {
        x += w;
        painter->drawLine(QPointF(x, gridTop), QPointF(x, gridBottom));
    }
    painter->restore();
}

void MdLayout::draw(QPainter* painter, const PaintContext& context) {
    painter->save();
    const QRectF clip = context.clip.isValid() ? context.clip : QRectF(QPointF(0, 0), size_);
    const qreal left = contentLeft();
    const qreal width = contentWidth();

    int i = 0;
    for (QTextBlock b = document()->begin(); b.isValid() && i < blocks_.size(); b = b.next(), ++i) {
        const Block& blk = blocks_.at(i);
        if (blk.y > clip.bottom()) break;
        if (blk.hidden || blk.y + blk.height() < clip.top()) continue;

        const bool active = isActive(b);
        if (!source_) {
            const LineKind kind = blk.info.kind;
            if (kind == LineKind::Code || kind == LineKind::FenceMarker) {
                painter->fillRect(QRectF(left - 4, blk.y, width + 8, blk.height()), codeBg_);
            } else if (kind == LineKind::Quote) {
                painter->fillRect(QRectF(left, blk.y, 3, blk.height()), quoteBar_);
            } else if (kind == LineKind::Rule && !active) {
                painter->setPen(QPen(quoteBar_, 1));
                const qreal ly = blk.y + blk.textHeight / 2;
                painter->drawLine(QPointF(left, ly), QPointF(left + width, ly));
            }
            if (blk.table >= 0 && !tableActive(blk.table)) {
                drawTable(painter, tables_.at(blk.table), blk.y);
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
            if (to <= from) continue;
            selections.append({from - start, to - from, s.format});
        }

        const QPointF origin(left, blk.y);
        painter->setPen(fg_);
        b.layout()->draw(painter, origin, selections, clip);

        if (!blk.checkbox.isNull()) drawCheckbox(painter, blk.checkbox, blk.info.taskChecked);

        if (blk.imageHeight > 0) {
            if (const QImage* img = image(blk.info.imagePath)) {
                const QRectF target(left, blk.y + blk.textHeight + 6, blk.imageWidth,
                                    blk.imageHeight - 12);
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

}  // namespace proto

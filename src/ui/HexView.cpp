// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/HexView.h"

#include <QAccessible>
#include <QApplication>
#include <QClipboard>
#include <QFontDatabase>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QMimeData>
#include <QPainter>
#include <QScrollBar>
#include <QToolTip>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

#include "editor/PixelFonts.h"

namespace {

// A byte's digits in the hex column: two hex digits, or eight bits (HX-37).
QString byteDigits(uchar byte, bool binary) {
    static const char digits[] = "0123456789ABCDEF";
    if (!binary) return QString(QLatin1Char(digits[byte >> 4])) + QLatin1Char(digits[byte & 15]);
    QString bits(8, QLatin1Char('0'));
    for (int i = 0; i < 8; ++i)
        if (byte & (0x80 >> i)) bits[i] = QLatin1Char('1');
    return bits;
}

// HX-35: 0 zero, 1 printable ASCII, 2 white space and control, 3 above 0x7F.
int byteClass(uchar byte) {
    if (byte == 0) return 0;
    if (byte >= 0x20 && byte < 0x7F) return 1;
    if (byte < 0x20 || byte == 0x7F) return 2;
    return 3;
}


// The bytes themselves, on the clipboard next to their text: pasting them back gives them
// exactly, whatever the text column made of them.
const QString kBytesMime = QStringLiteral("application/x-plumacode-bytes");

constexpr int kMergeHex = 1;   // typing digits is one undo step
constexpr int kMergeText = 2;  // and typing text another

QColor color(plumacode::Rgb rgb) {
    return QColor::fromRgb(QRgb(rgb));
}

int hexDigit(QChar c) {
    const char16_t u = c.unicode();
    if (u >= '0' && u <= '9') return u - '0';
    if (u >= 'a' && u <= 'f') return u - 'a' + 10;
    if (u >= 'A' && u <= 'F') return u - 'A' + 10;
    return -1;
}

}  // namespace

HexView::HexView(QWidget* parent) : QAbstractScrollArea(parent) {
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_InputMethodEnabled);
    viewport()->setCursor(Qt::IBeamCursor);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    verticalScrollBar()->setSingleStep(1);
    font_ = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    // HX-25: an edit realigns the two compared, after a pause.
    realign_.setSingleShot(true);
    realign_.setInterval(600);
    connect(&realign_, &QTimer::timeout, this, &HexView::realign);
    relayout();
    // HX-22: the caret's place, said once it stops (not for each key held down).
    announce_.setSingleShot(true);
    announce_.setInterval(150);
    connect(this, &HexView::caretMoved, &announce_, qOverload<>(&QTimer::start));
    connect(&announce_, &QTimer::timeout, this, [this] {
        if (!hasFocus()) return;
        QAccessibleAnnouncementEvent event(this, describeCaret());
        QAccessible::updateAccessibility(&event);
    });
}

QString HexView::describeCaret() const {
    auto offset = [this](qint64 at) {
        const quint64 address = base_ + quint64(at);
        return display_.decimalOffsets ? QString::number(address) : QStringLiteral("0x") + QString::number(address, 16).toUpper();
    };
    if (hasSelection()) {
        const auto [start, end] = selection();
        return tr("Selection from offset %2 to %3, length %1").arg(QString::number(end - start), offset(start), offset(end - 1));
    }
    if (caret_ >= buffer_.size()) return tr("End of the bytes, offset %1").arg(offset(caret_));
    if (!buffer_.isAvailable(caret_)) return tr("Offset %1: not read from the server yet").arg(offset(caret_));
    const uchar byte = buffer_.at(caret_);
    const plumacode::hextools::TextCell cell = textCell(caret_);
    QString character;
    if (cell.printable && !cell.text.isEmpty()) character = cell.text == QLatin1String(" ") ? tr("space") : cell.text;
    else if (cell.printable) character = tr("part of a character");
    else character = tr("not a character");
    const QString hex = QStringLiteral("%1").arg(byte, 2, 16, QLatin1Char('0')).toUpper();
    return tr("Offset %1: %2, %3").arg(offset(caret_), hex, character);
}

void HexView::setBuffer(plumacode::ByteBuffer buffer) {
    buffer_ = std::move(buffer);
    caret_ = 0;
    anchor_ = -1;
    nibble_ = 0;
    backStack_.clear();
    forwardStack_.clear();
    wasModified_ = buffer_.isModified();
    relayout();
    verticalScrollBar()->setValue(0);
    viewport()->update();
    emit bufferReset();
    emit caretMoved();
}

void HexView::setAppearance(const plumacode::Theme& theme, const QString& fontFamily, double fontSize, int zoom) {
    theme_ = theme;
    QFont font = fontFamily.isEmpty() ? QFontDatabase::systemFont(QFontDatabase::FixedFont) : QFont(fontFamily);
    if (pixelfonts::cellHeight(fontFamily) > 0) {
        // A pixel font only at whole multiples of its size, as the code editor draws it.
        pixelfonts::ensureLoaded(fontFamily);
        font = QFont(fontFamily);
        font.setPixelSize(pixelfonts::crispPixelSize(fontFamily, fontSize, logicalDpiY(), zoom));
        font.setStyleStrategy(QFont::NoAntialias);
    } else {
        font.setPointSizeF(std::max(4.0, fontSize + zoom));
    }
    font.setStyleHint(QFont::Monospace);
    font.setFixedPitch(true);
    font_ = font;
    QPalette p = palette();
    p.setColor(QPalette::Base, color(theme.editor.background));
    p.setColor(QPalette::Window, color(theme.editor.background));
    setPalette(p);
    viewport()->setAutoFillBackground(true);
    relayout();
}

void HexView::setBytesPerRow(int bytes) {
    requestedPerRow_ = std::clamp(bytes, 0, 64);
    relayout();
}

void HexView::setDisplay(const Display& display) {
    Display d = display;
    if (d.group != 1 && d.group != 2 && d.group != 4 && d.group != 8) d.group = 1;
    if (d == display_) return;
    display_ = d;
    nibble_ = 0;
    relayout();
    emit offsetsChanged();
}

void HexView::setReadOnly(bool readOnly) {
    readOnly_ = readOnly;
    if (readOnly) caret_ = std::min(caret_, std::max<qint64>(0, buffer_.size() - 1));
    viewport()->update();
}

void HexView::setOverwriteMode(bool overwrite) {
    if (overwrite_ == overwrite) return;
    overwrite_ = overwrite;
    buffer_.closeStep();
    viewport()->update();
    emit overwriteModeChanged();
    emit caretMoved();
}

void HexView::setPane(Pane pane) {
    if (pane_ == pane) return;
    pane_ = pane;
    nibble_ = 0;
    buffer_.closeStep();
    viewport()->update();
    emit caretMoved();
}

std::pair<qint64, qint64> HexView::selection() const {
    if (anchor_ < 0) return {caret_, caret_};
    const qint64 start = std::min(anchor_, caret_);
    const qint64 end = std::min(std::max(anchor_, caret_) + 1, buffer_.size());
    return {start, std::max(start, end)};
}

void HexView::setCaret(qint64 offset, qint64 anchor) {
    caret_ = std::clamp<qint64>(offset, 0, readOnly_ ? std::max<qint64>(0, buffer_.size() - 1) : buffer_.size());
    anchor_ = anchor;
    nibble_ = 0;
    buffer_.closeStep();
    ensureVisible();
    viewport()->update();
    emit caretMoved();
}

void HexView::select(qint64 start, qint64 end) {
    if (end <= start) setCaret(start);
    else setCaret(end - 1, start);
}

// --- HX-16 --------------------------------------------------------------------------------

void HexView::setRegions(QList<Region> regions) {
    std::stable_sort(regions.begin(), regions.end(), [](const Region& a, const Region& b) { return a.start < b.start; });
    regions_ = std::move(regions);
    viewport()->update();
}

// --- HX-17 --------------------------------------------------------------------------------

void HexView::setBookmarks(const QList<plumacode::hextools::Bookmark>& bookmarks) {
    bookmarks_ = bookmarks;
    std::stable_sort(bookmarks_.begin(), bookmarks_.end(), [](const auto& a, const auto& b) { return a.start < b.start; });
    viewport()->update();
    emit bookmarksChanged();
}

void HexView::addBookmark(const plumacode::hextools::Bookmark& bookmark) {
    QList<plumacode::hextools::Bookmark> list = bookmarks_;
    list.append(bookmark);
    setBookmarks(list);
}

void HexView::removeBookmark(qsizetype index) {
    if (index < 0 || index >= bookmarks_.size()) return;
    bookmarks_.removeAt(index);
    viewport()->update();
    emit bookmarksChanged();
}

void HexView::setBookmarkNote(qsizetype index, const QString& note) {
    if (index < 0 || index >= bookmarks_.size() || bookmarks_[index].note == note) return;
    bookmarks_[index].note = note;
    emit bookmarksChanged();
}

bool HexView::goToBookmark(bool forward) {
    if (bookmarks_.isEmpty()) return false;
    const qint64 at = hasSelection() ? selection().first : caret_;
    const plumacode::hextools::Bookmark* found = nullptr;
    if (forward) {
        for (const auto& b : bookmarks_)
            if (b.start > at) {
                found = &b;
                break;
            }
    } else {
        for (auto it = bookmarks_.crbegin(); it != bookmarks_.crend(); ++it)
            if (it->start < at) {
                found = &*it;
                break;
            }
    }
    if (!found) return false;
    select(found->start, std::min(found->start + found->length, buffer_.size()));
    return true;
}

bool HexView::viewportEvent(QEvent* event) {
    if (event->type() == QEvent::ToolTip) {
        // HX-17: the note of the bookmark under the mouse.
        auto* help = static_cast<QHelpEvent*>(event);
        if (const auto hit = hitTest(help->pos()); hit && hit->first < buffer_.size()) {
            QStringList notes;
            for (const auto& b : std::as_const(bookmarks_))
                if (hit->first >= b.start && hit->first < b.start + b.length && !b.note.isEmpty()) notes << b.note;
            if (!notes.isEmpty()) {
                QToolTip::showText(help->globalPos(), notes.join(u'\n'), viewport());
                return true;
            }
        }
        QToolTip::hideText();
        event->ignore();
        return true;
    }
    return QAbstractScrollArea::viewportEvent(event);
}

// --- HX-12 --------------------------------------------------------------------------------

void HexView::setPartner(HexView* other) {
    if (partner_ == other) return;
    HexView* old = partner_;
    for (const QMetaObject::Connection& c : std::as_const(partnerConnections_)) disconnect(c);
    partnerConnections_.clear();
    partner_ = other;
    alignment_.reset();
    lastRun_ = -1;
    realign_.stop();
    if (old && old->partner_ == this) old->setPartner(nullptr);
    if (other) {
        // Each repaints when the other changes, and follows its scrolling.
        partnerConnections_ << connect(other, &HexView::contentChanged, viewport(), qOverload<>(&QWidget::update))
                            << connect(other, &QObject::destroyed, viewport(), qOverload<>(&QWidget::update))
                            << connect(other->verticalScrollBar(), &QScrollBar::valueChanged, this, &HexView::followPartnerScroll)
                            // HX-25: an edit on either side aligns them again, after a pause.
                            << connect(other, &HexView::contentChanged, this, [this] {
                                   if (alignment_ && first_) realign_.start();
                               });
        if (other->partner_ != this) other->setPartner(this);
        verticalScrollBar()->setValue(other->verticalScrollBar()->value());
    }
    viewport()->update();
}

namespace {
qint64 alignLimitBytes = qint64(64) << 20;
constexpr qint64 kAutoRealign = qint64(8) << 20;
}  // namespace

qint64 HexView::alignLimit() {
    return alignLimitBytes;
}

void HexView::setAlignLimit(qint64 bytes) {
    alignLimitBytes = bytes;
}

bool HexView::alignWithPartner(const std::function<bool(qint64)>& progress) {
    if (!partner_) return false;
    const plumacode::ByteBuffer& a = buffer_;
    const plumacode::ByteBuffer& b = partner_->buffer_;
    if (!a.isComplete() || !b.isComplete() || std::max(a.size(), b.size()) > alignLimitBytes) {
        setAlignment(nullptr, true);
        return false;
    }
    const QByteArray x = a.bytes();
    const QByteArray y = b.bytes();
    std::optional<Alignment> runs = plumacode::hextools::alignBytes(x, y, progress);
    if (!runs) {
        setAlignment(nullptr, true);
        return false;
    }
    setAlignment(std::make_shared<const Alignment>(std::move(*runs)), true);
    return true;
}

void HexView::setAlignment(std::shared_ptr<const Alignment> alignment, bool first) {
    alignment_ = alignment;
    first_ = first;
    lastRun_ = -1;
    viewport()->update();
    if (partner_ && (partner_->alignment_ != alignment || partner_->first_ == first)) partner_->setAlignment(alignment, !first);
    if (first) {
        // Edits here align again too (the partner's come through setPartner's connection).
        disconnect(alignConnection_);
        if (alignment) alignConnection_ = connect(this, &HexView::contentChanged, &realign_, qOverload<>(&QTimer::start));
        if (partner_) followPartnerScroll(partner_->verticalScrollBar()->value());
    }
}

void HexView::realign() {
    // Small enough to do it again at once; else back to offset by offset.
    if (partner_ && std::max(buffer_.size(), partner_->buffer_.size()) <= kAutoRealign) alignWithPartner();
    else setAlignment(nullptr, true);
}

size_t HexView::runAt(qint64 offset) const {
    if (!alignment_) return 0;
    const Alignment& runs = *alignment_;
    // The first run that ends after `offset` here (zero-length runs end where they start).
    auto it = std::partition_point(runs.begin(), runs.end(), [&](const plumacode::hextools::DiffRun& r) {
        return runStart(r) + std::max<qint64>(runLength(r), 1) <= offset;
    });
    return size_t(it - runs.begin());
}

qint64 HexView::mapToPartner(qint64 offset) const {
    if (!alignment_ || alignment_->empty()) return offset;
    const size_t i = runAt(offset);
    if (i >= alignment_->size()) return partner_ ? partner_->buffer_.size() : offset;
    const auto& r = (*alignment_)[i];
    const qint64 mine = runStart(r);
    const qint64 theirs = first_ ? r.bStart : r.aStart;
    const qint64 theirLength = first_ ? r.bLength : r.aLength;
    return theirs + std::clamp<qint64>(offset - mine, 0, theirLength);
}

void HexView::followPartnerScroll(int value) {
    if (!partner_ || syncing_) return;
    int row = value;
    if (alignment_) {
        // The partner's first row, mapped here.
        const qint64 theirs = qint64(value) * partner_->perRow_;
        row = int(std::min<qint64>(partner_->mapToPartner(theirs) / perRow_, std::numeric_limits<int>::max()));
    }
    if (verticalScrollBar()->value() == row) return;
    syncing_ = true;
    partner_->syncing_ = true;
    verticalScrollBar()->setValue(row);
    partner_->syncing_ = false;
    syncing_ = false;
}

HexView::DiffSummary HexView::diffSummary() const {
    DiffSummary s;
    if (!alignment_) {
        s.changed = differenceCount();
        return s;
    }
    for (const auto& r : *alignment_) {
        switch (r.kind) {
        case plumacode::hextools::DiffRun::Changed: s.changed += r.aLength; break;
        case plumacode::hextools::DiffRun::Deleted: (first_ ? s.deleted : s.inserted) += r.aLength; break;
        case plumacode::hextools::DiffRun::Inserted: (first_ ? s.inserted : s.deleted) += r.bLength; break;
        default: break;
        }
    }
    return s;
}

std::optional<qint64> HexView::scan(qint64 from, bool forward, bool different) const {
    if (!partner_) return std::nullopt;
    const plumacode::ByteBuffer& a = buffer_;
    const plumacode::ByteBuffer& b = partner_->buffer_;
    const qint64 common = std::min(a.size(), b.size());
    const qint64 total = std::max(a.size(), b.size());
    constexpr qint64 kBlock = 64 << 10;
    if (forward) {
        for (qint64 at = std::max<qint64>(0, from); at < total;) {
            if (at >= common) return different ? std::optional<qint64>(at) : std::nullopt;  // only one has them
            const qint64 n = std::min(kBlock, common - at);
            const QByteArray x = a.read(at, n);
            const QByteArray y = b.read(at, n);
            for (qint64 i = 0; i < n; ++i)
                if ((x[i] != y[i]) == different) return at + i;
            at += n;
        }
        return std::nullopt;
    }
    for (qint64 end = std::min(from, total); end > 0;) {
        if (end > common) {
            if (different) return end - 1;
            end = common;
            continue;
        }
        const qint64 start = std::max<qint64>(0, end - kBlock);
        const QByteArray x = a.read(start, end - start);
        const QByteArray y = b.read(start, end - start);
        for (qint64 i = end - start - 1; i >= 0; --i)
            if ((x[i] != y[i]) == different) return start + i;
        end = start;
    }
    return std::nullopt;
}

std::optional<qint64> HexView::difference(qint64 from, bool forward) const {
    return scan(from, forward, true);
}

bool HexView::goToDifference(bool forward) {
    if (!partner_) return false;
    if (alignment_) {
        // HX-25: from run to run; the one gone to is remembered while the caret stays there.
        const Alignment& runs = *alignment_;
        const auto [selStart, selEnd] = selection();
        int i = 0;
        if (lastRun_ >= 0 && caret_ == lastRunCaret_) i = lastRun_ + (forward ? 1 : -1);
        else if (forward) i = int(runAt(hasSelection() ? selEnd : caret_));
        else i = int(runAt(hasSelection() ? selStart : caret_)) - 1;
        while (i >= 0 && i < int(runs.size()) && runs[size_t(i)].kind == plumacode::hextools::DiffRun::Equal) i += forward ? 1 : -1;
        if (i < 0 || i >= int(runs.size())) return false;
        const auto& r = runs[size_t(i)];
        auto show = [&r](HexView* v) {
            const qint64 start = v->runStart(r);
            const qint64 length = v->runLength(r);
            if (length > 0) v->select(start, start + length);
            else v->setCaret(std::min(start, v->buffer_.size()));
        };
        show(partner_);
        show(this);
        lastRun_ = i;
        lastRunCaret_ = caret_;
        partner_->lastRun_ = i;
        partner_->lastRunCaret_ = partner_->caret_;
        return true;
    }
    const qint64 total = std::max(buffer_.size(), partner_->buffer_.size());
    const auto [selStart, selEnd] = selection();
    if (forward) {
        // Past the run the caret is in, to the next one.
        qint64 from = hasSelection() ? selEnd : caret_;
        if (!hasSelection() && difference(from, true) == from) from = scan(from, true, false).value_or(total);
        const std::optional<qint64> start = difference(from, true);
        if (!start) return false;
        const qint64 end = scan(*start, true, false).value_or(total);
        select(*start, std::min(end, buffer_.size()) > *start ? std::min(end, buffer_.size()) : *start + 1);
        if (*start >= buffer_.size()) setCaret(buffer_.size());  // only the other has them: here, the end
        return true;
    }
    qint64 from = hasSelection() ? selStart : caret_;
    if (!hasSelection() && from > 0 && difference(from, true) == from) {
        const std::optional<qint64> equal = scan(from, false, false);
        from = equal ? *equal + 1 : 0;
    }
    const std::optional<qint64> last = difference(from, false);
    if (!last) return false;
    const std::optional<qint64> before = scan(*last, false, false);
    const qint64 start = before ? *before + 1 : 0;
    if (start >= buffer_.size()) {
        setCaret(buffer_.size());
        return true;
    }
    select(start, std::min(*last + 1, buffer_.size()));
    return true;
}

qint64 HexView::differenceCount() const {
    if (!partner_) return 0;
    if (alignment_) {
        qint64 count = 0;
        for (const auto& r : *alignment_)
            if (r.kind != plumacode::hextools::DiffRun::Equal) count += std::max(r.aLength, r.bLength);
        return count;
    }
    const plumacode::ByteBuffer& a = buffer_;
    const plumacode::ByteBuffer& b = partner_->buffer_;
    const qint64 common = std::min(a.size(), b.size());
    qint64 count = std::max(a.size(), b.size()) - common;
    constexpr qint64 kBlock = 1 << 20;
    for (qint64 at = 0; at < common; at += kBlock) {
        const qint64 n = std::min(kBlock, common - at);
        const QByteArray x = a.read(at, n);
        const QByteArray y = b.read(at, n);
        for (qint64 i = 0; i < n; ++i) count += x[i] != y[i];
    }
    return count;
}

// --- Layout -------------------------------------------------------------------------------

void HexView::relayout() {
    const QFontMetrics metrics(font_);
    Layout& l = layout_;
    l.charWidth = std::max(1, metrics.horizontalAdvance(QLatin1Char('0')));
    l.lineHeight = std::max(1, metrics.height());
    l.ascent = metrics.ascent();
    // Offsets with as many digits as the size needs, eight at least.
    l.digits = 8;
    const quint64 lastAddress = base_ + quint64(buffer_.size());
    if (display_.decimalOffsets) l.digits = std::max(8, int(QString::number(lastAddress).size()));
    else
        while (l.digits < 16 && (lastAddress >> (4 * l.digits)) > 0) l.digits += 2;
    auto widthFor = [&](int n) { return (l.digits + 2 + hexWidthChars(n) + 2 + n + 2) * l.charWidth; };
    if (requestedPerRow_ > 0) {
        perRow_ = requestedPerRow_;
    } else {
        perRow_ = 8;
        while (perRow_ < 64 && widthFor(perRow_ + 8) <= viewport()->width()) perRow_ += 8;
    }
    l.offsetX = l.charWidth;
    l.hexX = l.offsetX + (l.digits + 2) * l.charWidth;
    l.textX = l.hexX + (hexWidthChars(perRow_) + 2) * l.charWidth;
    l.width = l.textX + (perRow_ + 1) * l.charWidth;
    updateScrollBar();
    viewport()->update();
}

int HexView::perRow() const {
    return perRow_;
}

qint64 HexView::rows() const {
    // A row more for the place after the last byte, where bytes are added.
    return buffer_.size() / perRow_ + 1;
}

qint64 HexView::firstRow() const {
    return verticalScrollBar()->value();
}

int HexView::visibleRows() const {
    return std::max(1, viewport()->height() / layout_.lineHeight);
}

QString HexView::offsetText(qint64 offset) const {
    return QStringLiteral("%1").arg(base_ + quint64(offset), layout_.digits, display_.decimalOffsets ? 10 : 16, QLatin1Char('0')).toUpper();
}

void HexView::setCharTable(std::shared_ptr<const plumacode::hextools::CharTable> table, const QString& path) {
    table_ = std::move(table);
    tablePath_ = table_ ? path : QString();
    viewport()->update();
    emit caretMoved();
}

std::optional<QByteArray> HexView::encodeText(const QString& text) const {
    return table_ ? plumacode::hextools::tableEncode(*table_, text) : plumacode::hextools::encodeText(display_.encoding, text);
}

QString HexView::decodeText(QByteArrayView bytes) const {
    return table_ ? plumacode::hextools::tableDecode(*table_, bytes) : plumacode::hextools::decodeText(display_.encoding, bytes);
}

void HexView::setBaseAddress(quint64 base) {
    if (base == base_) return;
    base_ = base;
    relayout();
    emit offsetsChanged();
    emit caretMoved();
}

std::optional<quint64> HexView::pointerAt(qint64 offset, int width, bool bigEndian) const {
    if (width < 1 || width > 8 || offset < 0 || offset + width > buffer_.size()) return std::nullopt;
    const QByteArray bytes = buffer_.read(offset, width);
    quint64 value = 0;
    for (int i = 0; i < width; ++i) {
        const uchar b = uchar(bytes[bigEndian ? i : width - 1 - i]);
        value = (value << 8) | b;
    }
    return value;
}

void HexView::jumpTo(qint64 offset) {
    if (backStack_.isEmpty() || backStack_.last() != caret_) backStack_.append(caret_);
    if (backStack_.size() > 100) backStack_.removeFirst();
    forwardStack_.clear();
    setCaret(offset);
}

bool HexView::back() {
    if (backStack_.isEmpty()) return false;
    forwardStack_.append(caret_);
    setCaret(std::min(backStack_.takeLast(), buffer_.size()));
    return true;
}

bool HexView::forward() {
    if (forwardStack_.isEmpty()) return false;
    backStack_.append(caret_);
    setCaret(std::min(forwardStack_.takeLast(), buffer_.size()));
    return true;
}

int HexView::hexColumnChars(int column) const {
    // Two digits a byte (8 in binary, HX-37), a space between groups, and another every eight
    // bytes (when the groups are smaller).
    const int g = display_.group;
    return column * digitsPerByte() + column / g + (g < 8 ? column / 8 : 0);
}

int HexView::hexWidthChars(int bytes) const {
    return bytes <= 0 ? 0 : hexColumnChars(bytes - 1) + digitsPerByte();
}

int HexView::hexColumnX(int column) const {
    return layout_.hexX + hexColumnChars(column) * layout_.charWidth;
}

plumacode::hextools::TextCell HexView::textCell(qint64 offset) const {
    const qint64 from = std::max<qint64>(0, offset - 3);
    const QByteArray bytes = buffer_.read(from, offset - from + 4);
    const auto cells = table_ ? plumacode::hextools::tableCells(*table_, bytes, offset - from, 1)
                              : plumacode::hextools::textCells(display_.encoding, bytes, offset - from, 1);
    return cells.empty() ? plumacode::hextools::TextCell{} : cells.front();
}

void HexView::updateScrollBar() {
    QScrollBar* v = verticalScrollBar();
    const qint64 max = std::max<qint64>(0, rows() - visibleRows());
    v->setRange(0, int(std::min<qint64>(max, std::numeric_limits<int>::max())));
    v->setPageStep(visibleRows());
    QScrollBar* h = horizontalScrollBar();
    h->setRange(0, std::max(0, layout_.width - viewport()->width()));
    h->setPageStep(viewport()->width());
    h->setSingleStep(layout_.charWidth);
}

QRect HexView::byteRect(qint64 offset, Pane pane) const {
    const qint64 row = offset / perRow_ - firstRow();
    const int column = int(offset % perRow_);
    const int y = int(row) * layout_.lineHeight;
    const int dx = -horizontalScrollBar()->value();
    if (pane == Pane::Hex) return QRect(hexColumnX(column) + dx, y, digitsPerByte() * layout_.charWidth, layout_.lineHeight);
    return QRect(layout_.textX + column * layout_.charWidth + dx, y, layout_.charWidth, layout_.lineHeight);
}

std::optional<std::pair<qint64, HexView::Pane>> HexView::hitTest(QPoint point) const {
    const qint64 row = firstRow() + std::max(0, point.y()) / layout_.lineHeight;
    const int x = point.x() + horizontalScrollBar()->value();
    const int cw = layout_.charWidth;
    std::optional<std::pair<int, Pane>> hit;
    if (x >= layout_.hexX - cw / 2 && x < layout_.textX - cw) {
        // The byte whose two digits (and the space after them) are under x.
        int best = 0;
        for (int c = 0; c < perRow_; ++c)
            if (hexColumnX(c) <= x) best = c;
        hit = {best, Pane::Hex};
    } else if (x >= layout_.textX - cw) {
        hit = {std::clamp((x - layout_.textX) / cw, 0, perRow_ - 1), Pane::Text};
    }
    if (!hit) return std::nullopt;
    const qint64 last = readOnly_ ? std::max<qint64>(0, buffer_.size() - 1) : buffer_.size();
    return std::pair{std::min(row * perRow_ + hit->first, last), hit->second};
}

void HexView::ensureVisible() {
    const qint64 row = caret_ / perRow_;
    QScrollBar* v = verticalScrollBar();
    if (row < firstRow()) v->setValue(int(row));
    else if (row >= firstRow() + visibleRows()) v->setValue(int(row - visibleRows() + 1));
    const QRect r = byteRect(caret_, pane_).translated(horizontalScrollBar()->value(), 0);
    QScrollBar* h = horizontalScrollBar();
    if (r.left() < h->value()) h->setValue(r.left() - layout_.charWidth);
    else if (r.right() > h->value() + viewport()->width()) h->setValue(r.right() - viewport()->width() + layout_.charWidth);
}

QSize HexView::sizeHint() const {
    return {layout_.width + verticalScrollBar()->sizeHint().width(), 20 * layout_.lineHeight};
}

void HexView::resizeEvent(QResizeEvent* event) {
    QAbstractScrollArea::resizeEvent(event);
    relayout();
}

void HexView::scrollContentsBy(int, int) {
    // Moved by the scroll bar, the keys or the caret: whole rows again.
    if (!settingSmooth_) endSmoothScroll();
    viewport()->update();
}

void HexView::setSmoothScrolling(bool on) {
    smoothScrolling_ = on;
    if (!on) endSmoothScroll();
}

void HexView::scrollByPixels(double pixels) {
    QScrollBar* bar = verticalScrollBar();
    const int lineHeight = layout_.lineHeight;
    double offset = offset_ + pixels;
    int row = bar->value();
    while (offset >= lineHeight && row < bar->maximum()) {
        ++row;
        offset -= lineHeight;
    }
    while (offset < 0 && row > 0) {
        --row;
        offset += lineHeight;
    }
    // At either end, nothing past it.
    if (offset < 0 || row >= bar->maximum()) offset = 0;
    offset_ = std::min(offset, double(lineHeight - 1));
    settingSmooth_ = true;
    bar->setValue(row);
    settingSmooth_ = false;
    applyScrollOffset();
    viewport()->update();
}

void HexView::applyScrollOffset() {
    // As the editor and the large file view: the viewport a row taller, moved up.
    const int top = int(std::lround(offset_));
    setViewportMargins(0, -top, 0, offset_ > 0 ? -(layout_.lineHeight - top) : 0);
    if (offset_ > 0)
        for (QWidget* w : findChildren<QWidget*>(Qt::FindDirectChildrenOnly))
            if (w->objectName().startsWith(QLatin1String("qt_scrollarea_"))) w->raise();
}

void HexView::endSmoothScroll() {
    if (offset_ == 0) return;
    offset_ = 0;
    applyScrollOffset();
}

void HexView::wheelEvent(QWheelEvent* event) {
    if (smoothScrolling_ && !event->pixelDelta().isNull() && std::abs(event->angleDelta().y()) >= std::abs(event->angleDelta().x()) &&
        !(event->modifiers() & Qt::ControlModifier)) {
        scrollByPixels(-event->pixelDelta().y());
        event->accept();
        return;
    }
    endSmoothScroll();
    QAbstractScrollArea::wheelEvent(event);
}

// --- Painting -----------------------------------------------------------------------------

void HexView::paintEvent(QPaintEvent*) {
    QPainter p(viewport());
    p.setFont(font_);
    const auto& e = theme_.editor;
    const int lh = layout_.lineHeight;
    const int cw = layout_.charWidth;
    const int dx = -horizontalScrollBar()->value();
    p.fillRect(viewport()->rect(), color(e.background));
    // The offsets' column, as the code editor's line numbers.
    p.fillRect(QRect(0, 0, layout_.hexX - cw + dx, viewport()->height()), color(e.lineNumberBackground));

    const auto [selStart, selEnd] = selection();
    const qint64 first = firstRow();
    const int count = visibleRows() + 1;
    const QByteArray bytes = buffer_.read(first * perRow_, qint64(count) * perRow_);
    // HX-18: the text column's characters, with 3 bytes more each side for UTF-8.
    const qint64 before = std::min<qint64>(3, first * perRow_);
    const QByteArray around = buffer_.read(first * perRow_ - before, qint64(count) * perRow_ + before + 3);
    const std::vector<plumacode::hextools::TextCell> cells =
        table_ ? plumacode::hextools::tableCells(*table_, around, before, qsizetype(count) * perRow_)
               : plumacode::hextools::textCells(display_.encoding, around, before, qsizetype(count) * perRow_);
    // HX-16: the regions on screen (a file can have thousands).
    QList<const Region*> shownRegions;
    {
        const qint64 from = first * perRow_;
        const qint64 to = from + qint64(count) * perRow_;
        for (const Region& g : std::as_const(regions_)) {
            if (g.start >= to) break;
            if (g.start + g.length > from) shownRegions.append(&g);
        }
    }
    // HX-12: the other's bytes, to tint those that differ.
    const QByteArray theirs = partner_ ? partner_->buffer_.read(first * perRow_, qint64(count) * perRow_) : QByteArray();
    const qint64 theirSize = partner_ ? partner_->buffer_.size() : 0;
    QColor differs = color(e.diffModified);
    differs.setAlpha(80);
    QColor onlyHere = color(e.diffAdded);
    onlyHere.setAlpha(80);
    QColor deleted = color(e.diffDeleted);
    deleted.setAlpha(80);
    // HX-25: the run the first byte shown is in; and where the other has bytes this one has
    // not, a bar before the byte they would come before.
    size_t run = alignment_ ? runAt(first * perRow_) : 0;
    std::vector<qint64> gaps;
    if (alignment_) {
        const qint64 from = first * perRow_;
        const qint64 to = from + qint64(count) * perRow_;
        for (size_t i = run; i < alignment_->size(); ++i) {
            const auto& g = (*alignment_)[i];
            if (runStart(g) > to) break;
            if (runLength(g) == 0 && g.kind != plumacode::hextools::DiffRun::Equal && runStart(g) >= from) gaps.push_back(runStart(g));
        }
    }
    const bool focused = hasFocus();
    const QColor caretColor = color(e.caret);
    QColor dim = color(e.foreground);
    dim.setAlphaF(0.45f);
    QColor editedTint = color(e.diffModified);
    editedTint.setAlpha(40);
    // HX-35: zero, printable ASCII, white space and control, above 0x7F.
    auto syntax = [&](plumacode::Token token, QColor fallback) {
        const auto& style = theme_.syntax[size_t(token)];
        return style.hasColor ? color(style.color) : fallback;
    };
    const std::array<QColor, 4> classColour{dim, syntax(plumacode::Token::String, color(e.foreground)),
                                            syntax(plumacode::Token::Keyword, color(e.diffModified)),
                                            syntax(plumacode::Token::Number, color(e.diffDeleted))};

    for (int r = 0; r < count; ++r) {
        const qint64 row = first + r;
        if (row >= rows()) break;
        const int y = r * lh;
        const qint64 rowStart = row * perRow_;
        if (caret_ / perRow_ == row && !hasSelection())
            p.fillRect(QRect(layout_.hexX - cw + dx, y, layout_.width, lh), color(e.currentLine));
        p.setPen(color(e.lineNumber));
        p.drawText(layout_.offsetX + dx, y + layout_.ascent, offsetText(rowStart));
        for (int c = 0; c < perRow_; ++c) {
            const qint64 offset = rowStart + c;
            if (offset >= buffer_.size()) break;
            const uchar byte = uchar(bytes[qsizetype(r * perRow_ + c)]);
            const QRect hex = byteRect(offset, Pane::Hex);
            const QRect text = byteRect(offset, Pane::Text);
            // HX-16: the structure's parts, lightly; the later ones (smaller, inside) over them.
            for (const Region* g : std::as_const(shownRegions)) {
                if (g->start > offset) break;
                if (offset < g->start + g->length) {
                    QColor tint = color(g->rgb);
                    tint.setAlpha(55);
                    const QRect band = offset + 1 < g->start + g->length && c + 1 < perRow_
                                           ? QRect(hex.left(), y, hexColumnX(c + 1) - hexColumnX(c), lh)
                                           : hex;
                    p.fillRect(band, tint);
                    p.fillRect(text, tint);
                }
            }
            // HX-17: under the differences and the selection.
            for (const auto& b : std::as_const(bookmarks_)) {
                if (b.start > offset) break;
                if (offset < b.start + b.length) {
                    QColor tint = color(plumacode::hextools::bookmarkColour(b.colour));
                    tint.setAlpha(110);
                    const QRect band = offset + 1 < b.start + b.length && c + 1 < perRow_
                                           ? QRect(hex.left(), y, hexColumnX(c + 1) - hexColumnX(c), lh)
                                           : hex;
                    p.fillRect(band, tint);
                    p.fillRect(text, tint);
                }
            }
            if (alignment_) {
                // HX-25: by the run the byte is in.
                while (run < alignment_->size() && runStart((*alignment_)[run]) + runLength((*alignment_)[run]) <= offset) ++run;
                if (run < alignment_->size()) {
                    const auto kind = (*alignment_)[run].kind;
                    if (kind != plumacode::hextools::DiffRun::Equal) {
                        const QColor tint = kind == plumacode::hextools::DiffRun::Changed ? differs : first_ ? deleted : onlyHere;
                        p.fillRect(hex, tint);
                        p.fillRect(text, tint);
                    }
                }
            } else if (partner_) {
                const qsizetype i = qsizetype(r * perRow_ + c);
                const bool beyond = offset >= theirSize;
                if (beyond || theirs[i] != bytes[i]) {
                    const QColor tint = beyond ? onlyHere : differs;
                    p.fillRect(hex, tint);
                    p.fillRect(text, tint);
                }
            }
            if (offset >= selStart && offset < selEnd) {
                // Over the space after the digits too, unless it is the last one selected.
                const QRect band = offset + 1 < selEnd && c + 1 < perRow_ ? QRect(hex.left(), y, hexColumnX(c + 1) - hexColumnX(c), lh) : hex;
                p.fillRect(band, color(e.selection));
                p.fillRect(text, color(e.selection));
            }
            // HX-04, HX-36: what was typed or pasted since opening or saving, in the colour of
            // changed lines, on a light band of it.
            const bool edited = buffer_.isEdited(offset);
            if (edited && !(offset >= selStart && offset < selEnd)) {
                p.fillRect(hex, editedTint);
                p.fillRect(text, editedTint);
            }
            QColor pen = color(e.foreground);
            if (edited) pen = color(e.diffModified);
            else if (display_.byteClasses) pen = classColour[byteClass(byte)];
            p.setPen(pen);
            if (!buffer_.isComplete() && !buffer_.isAvailable(offset)) {
                // HX-21: still on its way from the server.
                p.setPen(dim);
                p.drawText(hex.left(), y + layout_.ascent, display_.binary ? QStringLiteral("········") : QStringLiteral("··"));
                continue;
            }
            p.drawText(hex.left(), y + layout_.ascent, byteDigits(byte, display_.binary));
            const size_t cell = size_t(r) * size_t(perRow_) + size_t(c);
            const plumacode::hextools::TextCell none{QStringLiteral("."), false};
            const plumacode::hextools::TextCell& t = cell < cells.size() ? cells[cell] : none;
            if (!t.printable && !edited && !display_.byteClasses) p.setPen(dim);
            if (!t.text.isEmpty()) p.drawText(text.left(), y + layout_.ascent, t.text);
        }
    }

    for (const qint64 at : gaps) {
        const QRect h = byteRect(at, Pane::Hex);
        const QRect t = byteRect(at, Pane::Text);
        const QColor bar = color(first_ ? e.diffAdded : e.diffDeleted);
        p.fillRect(QRect(h.left() - 2, h.top(), 2, h.height()), bar);
        p.fillRect(QRect(t.left() - 1, t.top(), 2, t.height()), bar);
    }

    // The caret: a block on the digit or character in its column, a frame in the other one.
    // Inserting, a bar before the byte.
    const QRect inHex = byteRect(caret_, Pane::Hex);
    const QRect inText = byteRect(caret_, Pane::Text);
    const QRect active = pane_ == Pane::Hex ? QRect(inHex.left() + nibble_ * cw, inHex.top(), cw, lh) : inText;
    const QRect other = pane_ == Pane::Hex ? inText : inHex;
    p.setPen(caretColor);
    p.setBrush(Qt::NoBrush);
    p.drawRect(other.adjusted(0, 0, -1, -1));
    if (!focused) {
        p.drawRect(active.adjusted(0, 0, -1, -1));
    } else if (overwrite_) {
        p.fillRect(active, caretColor);
        const uchar byte = caret_ < buffer_.size() ? buffer_.at(caret_) : 0;
        if (caret_ < buffer_.size()) {
            const QString ch = pane_ == Pane::Hex ? byteDigits(byte, display_.binary).mid(nibble_, 1) : textCell(caret_).text;
            p.setPen(color(e.background));
            p.drawText(active.left(), active.top() + layout_.ascent, ch);
        }
    } else {
        p.fillRect(QRect(active.left(), active.top(), std::max(2, cw / 4), lh), caretColor);
    }
}

// --- Editing ------------------------------------------------------------------------------

bool HexView::editable() const {
    return !readOnly_ && buffer_.isComplete();
}

// --- HX-21 --------------------------------------------------------------------------------

void HexView::whenComplete(std::function<void()> then) {
    if (buffer_.isComplete()) {
        if (then) then();
        return;
    }
    if (fetchAll_) fetchAll_(std::move(then));
}

void HexView::bytesArrived() {
    viewport()->update();
    emit bytesReceived();
}

bool HexView::completeWith(QByteArray whole) {
    if (!buffer_.completeWith(std::move(whole))) return false;
    viewport()->update();
    emit bufferCompleted();
    emit caretMoved();
    return true;
}

void HexView::edited(qint64 caret) {
    caret_ = std::clamp<qint64>(caret, 0, buffer_.size());
    anchor_ = -1;
    relayout();  // the offsets may need more digits, the rows grew
    ensureVisible();
    viewport()->update();
    emit contentChanged();
    if (buffer_.isModified() != wasModified_) {
        wasModified_ = buffer_.isModified();
        emit modifiedChanged();
    }
    emit caretMoved();
}

bool HexView::readyToEdit() {
    // HX-21: a file on a server is edited once it is all here: trying starts reading the rest.
    if (!readOnly_ && !buffer_.isComplete()) {
        whenComplete({});
        QApplication::beep();
    }
    return editable();
}

void HexView::typeHexDigit(int digit) {
    if (!readyToEdit()) return;
    if (hasSelection()) {
        const auto [start, end] = selection();
        if (!overwrite_) {
            buffer_.closeStep();
            buffer_.remove(start, end - start);
        }
        caret_ = start;
        anchor_ = -1;
        nibble_ = 0;
    }
    const qint64 at = caret_;
    // A hex digit is half a byte; in binary (HX-37) a digit is one bit, the highest first.
    const int last = digitsPerByte() - 1;
    const int shift = display_.binary ? 7 - nibble_ : (nibble_ == 0 ? 4 : 0);
    const uchar mask = uchar((display_.binary ? 1 : 15) << shift);
    if (overwrite_ || nibble_ > 0) {
        const uchar old = at < buffer_.size() ? buffer_.at(at) : 0;
        const uchar byte = uchar((old & ~mask) | (digit << shift));
        buffer_.overwrite(at, QByteArrayView(reinterpret_cast<const char*>(&byte), 1), kMergeHex);
    } else {
        const char byte = char(digit << shift);
        buffer_.insert(at, QByteArrayView(&byte, 1), kMergeHex);
    }
    const bool done = nibble_ == last;
    const int next = done ? 0 : nibble_ + 1;
    nibble_ = next;
    edited(done ? at + 1 : at);
    nibble_ = next;
}

void HexView::typeBytes(const QByteArray& bytes) {
    if (bytes.isEmpty() || !readyToEdit()) return;
    qint64 at = caret_;
    if (hasSelection()) {
        const auto [start, end] = selection();
        buffer_.closeStep();
        buffer_.replace(start, end - start, bytes, kMergeText);
        at = start;
    } else if (overwrite_) {
        if (nibble_ > 0) buffer_.closeStep();
        buffer_.overwrite(at, bytes, kMergeText);
    } else {
        buffer_.insert(at, bytes, kMergeText);
    }
    nibble_ = 0;
    edited(at + bytes.size());
}

void HexView::deleteSelection() {
    if (!editable() || !hasSelection()) return;
    const auto [start, end] = selection();
    buffer_.closeStep();
    buffer_.remove(start, end - start);
    buffer_.closeStep();
    nibble_ = 0;
    edited(start);
}

void HexView::undo() {
    const std::optional<plumacode::ByteBuffer::Step> step = buffer_.undo();
    if (!step) return;
    nibble_ = 0;
    edited(step->position);
    if (step->inserted > 0) select(step->position, step->position + step->inserted);
}

void HexView::redo() {
    const std::optional<plumacode::ByteBuffer::Step> step = buffer_.redo();
    if (!step) return;
    nibble_ = 0;
    edited(step->position + step->inserted);
}

QString HexView::hexText(QByteArrayView bytes) {
    QString out;
    out.reserve(bytes.size() * 3);
    static const char digits[] = "0123456789ABCDEF";
    for (qsizetype i = 0; i < bytes.size(); ++i) {
        if (i > 0) out += QLatin1Char(' ');
        const uchar b = uchar(bytes[i]);
        out += QLatin1Char(digits[b >> 4]);
        out += QLatin1Char(digits[b & 15]);
    }
    return out;
}

std::optional<QByteArray> HexView::parseHex(const QString& text) {
    QByteArray out;
    int high = -1;
    for (qsizetype i = 0; i < text.size(); ++i) {
        const QChar c = text[i];
        // "0x" before a byte, and spaces, commas, colons or dashes between them.
        if (c == u'0' && i + 1 < text.size() && (text[i + 1] == u'x' || text[i + 1] == u'X') && high < 0) {
            ++i;
            continue;
        }
        if (c.isSpace() || c == u',' || c == u':' || c == u'-' || c == u';') {
            if (high >= 0) return std::nullopt;  // half a byte
            continue;
        }
        const int d = hexDigit(c);
        if (d < 0) return std::nullopt;
        if (high < 0) {
            high = d;
        } else {
            out.append(char((high << 4) | d));
            high = -1;
        }
    }
    if (high >= 0 || out.isEmpty()) return std::nullopt;
    return out;
}

void HexView::copy() {
    if (!hasSelection()) return;
    const auto [start, end] = selection();
    if (!buffer_.isAvailable(start, end - start)) {
        whenComplete([this] { copy(); });  // HX-21: the rest of it from the server first
        return;
    }
    const QByteArray bytes = buffer_.read(start, end - start);
    auto* mime = new QMimeData;
    // As text, in the text column's encoding (ASCII: UTF-8 when it is, else a character a byte).
    mime->setText(pane_ == Pane::Hex ? hexText(bytes) : decodeText(bytes));
    mime->setData(kBytesMime, bytes);
    QApplication::clipboard()->setMimeData(mime);
}

void HexView::cut() {
    if (!editable() || !hasSelection()) return;
    copy();
    deleteSelection();
}

void HexView::paste() {
    if (!readyToEdit()) return;
    const QMimeData* mime = QApplication::clipboard()->mimeData();
    if (!mime) return;
    QByteArray bytes;
    if (mime->hasFormat(kBytesMime)) {
        bytes = mime->data(kBytesMime);
    } else if (mime->hasText()) {
        const QString text = mime->text();
        const std::optional<QByteArray> hex = pane_ == Pane::Hex ? parseHex(text) : std::nullopt;
        if (hex) bytes = *hex;
        else if (const auto encoded = encodeText(text)) bytes = *encoded;
        else bytes = text.toUtf8();
    }
    if (bytes.isEmpty()) return;
    buffer_.closeStep();
    typeBytes(bytes);
    buffer_.closeStep();
}

void HexView::selectAll() {
    if (buffer_.isEmpty()) return;
    setCaret(buffer_.size() - 1, 0);
}

bool HexView::find(const QByteArray& pattern, bool forward, bool ignoreCase, const QByteArray& mask) {
    if (pattern.isEmpty()) return false;
    const auto [start, end] = selection();
    const qint64 from = forward ? (hasSelection() ? start + 1 : caret_) : (hasSelection() ? start : caret_);
    std::optional<qint64> found = buffer_.find(pattern, from, forward, ignoreCase, mask);
    if (!found) found = buffer_.find(pattern, forward ? 0 : buffer_.size(), forward, ignoreCase, mask);  // around
    if (!found) return false;
    select(*found, *found + pattern.size());
    return true;
}

bool HexView::replaceAll(const std::vector<qint64>& positions, qint64 length, const QByteArray& bytes) {
    if (!editable() || positions.empty()) return false;
    buffer_.closeStep();
    buffer_.replaceAll(positions, length, bytes);
    buffer_.closeStep();
    nibble_ = 0;
    edited(positions.front());
    return true;
}

bool HexView::replaceRange(qint64 start, qint64 remove, const QByteArray& bytes, bool select) {
    if (!editable()) return false;
    start = std::clamp<qint64>(start, 0, buffer_.size());
    remove = std::clamp<qint64>(remove, 0, buffer_.size() - start);
    const qint64 keep = caret_;
    buffer_.closeStep();
    buffer_.replace(start, remove, bytes);
    buffer_.closeStep();
    nibble_ = 0;
    edited(select ? start + bytes.size() : keep);
    if (select && !bytes.isEmpty()) this->select(start, start + bytes.size());
    return true;
}

// --- Keys and mouse -----------------------------------------------------------------------

bool HexView::focusNextPrevChild(bool) {
    return false;  // Tab goes from column to column
}

void HexView::moveCaret(qint64 offset, bool extend) {
    const qint64 last = readOnly_ ? std::max<qint64>(0, buffer_.size() - 1) : buffer_.size();
    offset = std::clamp<qint64>(offset, 0, last);
    if (extend) {
        if (anchor_ < 0) anchor_ = caret_;
    } else {
        anchor_ = -1;
    }
    caret_ = offset;
    nibble_ = 0;
    buffer_.closeStep();
    ensureVisible();
    viewport()->update();
    emit caretMoved();
}

void HexView::keyPressEvent(QKeyEvent* event) {
    const bool extend = event->modifiers() & Qt::ShiftModifier;
    const bool control = event->modifiers() & Qt::ControlModifier;
    const qint64 row = caret_ - caret_ % perRow_;
    const qint64 page = qint64(perRow_) * std::max(1, visibleRows() - 1);
    switch (event->key()) {
    case Qt::Key_Left: moveCaret(caret_ - 1, extend); return;
    case Qt::Key_Right: moveCaret(caret_ + 1, extend); return;
    case Qt::Key_Up: moveCaret(control ? 0 : caret_ >= perRow_ ? caret_ - perRow_ : caret_, extend); return;
    case Qt::Key_Down: moveCaret(control ? buffer_.size() : caret_ + perRow_ <= buffer_.size() ? caret_ + perRow_ : caret_, extend); return;
    case Qt::Key_PageUp: moveCaret(std::max<qint64>(caret_ % perRow_, caret_ - page), extend); return;
    case Qt::Key_PageDown: moveCaret(caret_ + page <= buffer_.size() ? caret_ + page : caret_, extend); return;
    case Qt::Key_Home: moveCaret(control ? 0 : row, extend); return;
    case Qt::Key_End: moveCaret(control ? buffer_.size() : std::min(row + perRow_ - 1, buffer_.size()), extend); return;
    case Qt::Key_Tab:
    case Qt::Key_Backtab: setPane(pane_ == Pane::Hex ? Pane::Text : Pane::Hex); return;
    case Qt::Key_Insert:
        if (event->modifiers() == Qt::NoModifier) setOverwriteMode(!overwrite_);
        return;
    case Qt::Key_Escape:
        if (hasSelection()) {
            moveCaret(caret_, false);
            return;
        }
        event->ignore();
        return;
    case Qt::Key_Delete:
        if (!readyToEdit()) return;
        if (hasSelection()) {
            deleteSelection();
        } else if (caret_ < buffer_.size()) {
            buffer_.closeStep();
            buffer_.remove(caret_, 1);
            nibble_ = 0;
            edited(caret_);
        }
        return;
    case Qt::Key_Backspace:
        if (!readyToEdit()) return;
        if (hasSelection()) {
            deleteSelection();
        } else if (caret_ > 0) {
            buffer_.closeStep();
            buffer_.remove(caret_ - 1, 1);
            nibble_ = 0;
            edited(caret_ - 1);
        }
        return;
    default: break;
    }
    const QString text = event->text();
    if (text.isEmpty() || (event->modifiers() & (Qt::ControlModifier | Qt::MetaModifier)) || !text.at(0).isPrint()) {
        event->ignore();
        return;
    }
    if (pane_ == Pane::Hex) {
        const int d = hexDigit(text.at(0));
        if (d >= 0 && text.size() == 1 && (!display_.binary || d < 2)) typeHexDigit(d);
        return;  // other characters do nothing in the hex column
    }
    typeText(text);
}

void HexView::typeText(const QString& text) {
    // HX-18: in the text column's encoding; a character it has no byte for does nothing.
    const std::optional<QByteArray> bytes = encodeText(text);
    if (bytes) typeBytes(*bytes);
    else QApplication::beep();
}

void HexView::inputMethodEvent(QInputMethodEvent* event) {
    // Composed characters (dead keys, accents) in the text column.
    const QString text = event->commitString();
    if (!text.isEmpty() && pane_ == Pane::Text) typeText(text);
    event->accept();
}

void HexView::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) return QAbstractScrollArea::mousePressEvent(event);
    const auto hit = hitTest(event->position().toPoint());
    if (!hit) return;
    if (pane_ != hit->second) {
        pane_ = hit->second;
        nibble_ = 0;
    }
    moveCaret(hit->first, event->modifiers() & Qt::ShiftModifier);
    dragging_ = true;
}

void HexView::mouseMoveEvent(QMouseEvent* event) {
    if (!dragging_ || !(event->buttons() & Qt::LeftButton)) {
        dragging_ = false;
        return;
    }
    QPoint point = event->position().toPoint();
    // Above or below the view, it scrolls.
    if (point.y() < 0) verticalScrollBar()->setValue(verticalScrollBar()->value() - 1);
    else if (point.y() > viewport()->height()) verticalScrollBar()->setValue(verticalScrollBar()->value() + 1);
    point.setY(std::clamp(point.y(), 0, viewport()->height() - 1));
    if (const auto hit = hitTest(point)) moveCaret(hit->first, true);
}

void HexView::focusInEvent(QFocusEvent* event) {
    QAbstractScrollArea::focusInEvent(event);
    viewport()->update();
}

void HexView::focusOutEvent(QFocusEvent* event) {
    QAbstractScrollArea::focusOutEvent(event);
    buffer_.closeStep();
    viewport()->update();
}

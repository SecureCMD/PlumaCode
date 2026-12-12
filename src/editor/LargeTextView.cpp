// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "editor/LargeTextView.h"

#include <QApplication>
#include <QClipboard>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPainter>
#include <QScrollBar>
#include <QToolButton>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

#include "core/SyntaxHighlighter.h"

namespace {

using plumacode::Token;

// What is copied to the clipboard at most.
constexpr qint64 kMaxCopy = qint64(256) << 20;

struct Unit {
    enum Kind : unsigned char { Char, Tab, LineEnd, Invalid, Control };
    int length = 1;   // bytes
    int columns = 1;  // for a tab: worked out where it is
    Kind kind = Char;
    char32_t code = 0;
};

bool wide(char32_t c) {
    return (c >= 0x1100 && c <= 0x115F) || (c >= 0x2E80 && c <= 0xA4CF && c != 0x303F) || (c >= 0xAC00 && c <= 0xD7A3) ||
           (c >= 0xF900 && c <= 0xFAFF) || (c >= 0xFE30 && c <= 0xFE4F) || (c >= 0xFF00 && c <= 0xFF60) ||
           (c >= 0xFFE0 && c <= 0xFFE6) || (c >= 0x1F300 && c <= 0x1F64F) || (c >= 0x1F900 && c <= 0x1F9FF) ||
           (c >= 0x20000 && c <= 0x3FFFD);
}

bool continuation(char c) {
    return (static_cast<unsigned char>(c) & 0xC0) == 0x80;
}

// The character at `p` (`available` bytes there): UTF-8, a line end (LF or CRLF), a tab, a
// control character (shown as ^X) or a byte that is not UTF-8 (shown as \xNN).
Unit unitAt(const char* p, qint64 available) {
    const auto c = static_cast<unsigned char>(p[0]);
    if (c == '\n') return {1, 0, Unit::LineEnd, '\n'};
    if (c == '\r') {
        if (available > 1 && p[1] == '\n') return {2, 0, Unit::LineEnd, '\n'};
        return {1, 2, Unit::Control, '\r'};
    }
    if (c == '\t') return {1, 0, Unit::Tab, '\t'};
    if (c < 0x20 || c == 0x7F) return {1, 2, Unit::Control, c};
    if (c < 0x80) return {1, 1, Unit::Char, c};
    const int n = c >= 0xF8 ? 0 : c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 0;
    if (n == 0 || n > available) return {1, 4, Unit::Invalid, c};
    char32_t code = c & (0x7F >> n);
    for (int i = 1; i < n; ++i) {
        if (!continuation(p[i])) return {1, 4, Unit::Invalid, c};
        code = (code << 6) | (static_cast<unsigned char>(p[i]) & 0x3F);
    }
    if ((n == 2 && code < 0x80) || (n == 3 && code < 0x800) || (n == 4 && (code < 0x10000 || code > 0x10FFFF)) ||
        (code >= 0xD800 && code <= 0xDFFF))
        return {1, 4, Unit::Invalid, c};
    return {n, wide(code) ? 2 : 1, Unit::Char, code};
}

// A row may wrap after these.
bool breakAfter(const Unit& u) {
    return u.kind == Unit::Tab || (u.kind == Unit::Char && (u.code == ' ' || u.code == ',' || u.code == ';' || u.code == ':' ||
                                                            u.code == '{' || u.code == '[' || u.code == '('));
}

// The buffer's bytes from `base`, read as far as needed.
class Reader {
public:
    Reader(const plumacode::ByteBuffer& buffer, qint64 base) : buffer_(buffer), base_(base) {}
    // At least `need` bytes from `position` if the buffer has them; how many there are.
    qint64 available(qint64 position, qint64 need) {
        const qint64 end = std::min(buffer_.size(), position + need);
        if (end > base_ + data_.size()) data_ += buffer_.read(base_ + data_.size(), std::max<qint64>(end - base_ - data_.size(), 64 * 1024));
        return std::max<qint64>(0, base_ + data_.size() - position);
    }
    const char* at(qint64 position) const { return data_.constData() + (position - base_); }

private:
    const plumacode::ByteBuffer& buffer_;
    qint64 base_;
    QByteArray data_;
};

// The display of a unit: the text drawn for it.
QString shown(const Unit& u, const char* p, double column, int tabWidth, int* columns) {
    switch (u.kind) {
    case Unit::Tab: {
        const int spaces = tabWidth - int(std::fmod(column, tabWidth));
        *columns = spaces;
        return QString(spaces, u' ');
    }
    case Unit::Control:
        *columns = 2;
        return QStringLiteral("^") + QChar(u.code == 0x7F ? u'?' : char16_t(u.code + 0x40));
    case Unit::Invalid:
        *columns = 4;
        return QStringLiteral("\\x") + QStringLiteral("%1").arg(uint(static_cast<unsigned char>(*p)), 2, 16, QLatin1Char('0')).toUpper();
    case Unit::LineEnd:
        *columns = 0;
        return {};
    case Unit::Char:
        break;
    }
    *columns = u.columns;
    return QString::fromUtf8(p, u.length);
}

}  // namespace

LargeTextView::LargeTextView(QWidget* parent) : QAbstractScrollArea(parent) {
    buffer_ = std::make_unique<plumacode::ByteBuffer>();
    lines_ = std::make_unique<plumacode::LineIndex>(*buffer_);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_InputMethodEnabled);
    viewport()->setCursor(Qt::IBeamCursor);
    setFrameShape(QFrame::NoFrame);
    connect(verticalScrollBar(), &QScrollBar::valueChanged, this, &LargeTextView::scrolledByBar);
    font_ = QFont(QStringLiteral("Menlo"));
    font_.setStyleHint(QFont::Monospace);
    setAppearance(theme_, {}, 12, 0);
    setAccessibleName(tr("Large file"));
}

LargeTextView::~LargeTextView() {
    lines_.reset();  // its thread first
}

bool LargeTextView::open(const QString& path, QString* error) {
    std::optional<plumacode::ByteBuffer> buffer = plumacode::ByteBuffer::fromFile(path, error, 0);
    if (!buffer) return false;
    lines_.reset();
    *buffer_ = std::move(*buffer);
    lines_ = std::make_unique<plumacode::LineIndex>(*buffer_);
    path_ = QFileInfo(path).absoluteFilePath();
    memory_ = {};
    undoBefore_ = {};
    const QByteArray start = buffer_->read(0, 64 * 1024);
    const qsizetype lf = start.indexOf('\n');
    lineEnding_ = lf > 0 && start[lf - 1] == '\r' ? QByteArray("\r\n") : QByteArray("\n");
    top_ = caret_ = anchor_ = 0;
    knownLines_.reset();
    startCount();
    updateScrollBar();
    viewport()->update();
    return true;
}

void LargeTextView::openBytes(const QByteArray& bytes, const QString& path) {
    lines_.reset();
    *buffer_ = plumacode::ByteBuffer(bytes);  // shares the bytes with memory_, never changed
    lines_ = std::make_unique<plumacode::LineIndex>(*buffer_);
    path_ = path.isEmpty() ? QString() : QFileInfo(path).absoluteFilePath();
    memory_ = bytes;
    undoBefore_ = {};
    const qsizetype lf = bytes.left(64 * 1024).indexOf('\n');
    lineEnding_ = lf > 0 && bytes[lf - 1] == '\r' ? QByteArray("\r\n") : QByteArray("\n");
    top_ = caret_ = anchor_ = 0;
    knownLines_.reset();
    startCount();
    updateScrollBar();
    viewport()->update();
}

void LargeTextView::close() {
    memory_ = {};
    undoBefore_ = {};
    lines_.reset();
    *buffer_ = plumacode::ByteBuffer();
    lines_ = std::make_unique<plumacode::LineIndex>(*buffer_);
    path_.clear();
    top_ = caret_ = anchor_ = 0;
    knownLines_.reset();
    if (countTimer_) killTimer(countTimer_);
    countTimer_ = 0;
    updateScrollBar();
    viewport()->update();
}

void LargeTextView::startCount() {
    if (path_.isEmpty() && memory_.isNull()) return;
    knownLines_.reset();
    if (!memory_.isNull()) lines_->count(memory_, json_);
    // The lines of the file the original is read from: after Save As that is still the old one
    // (path_ is the new one), and the counts must match the original's bytes.
    else lines_->count(buffer_->originalPath().isEmpty() ? path_ : buffer_->originalPath(), buffer_->originalSize(), json_);
    if (!countTimer_) countTimer_ = startTimer(200);
}

bool LargeTextView::save(const QString& path, QString* error, const std::function<bool(qint64)>& progress) {
    if (!buffer_->saveTo(path, error, progress)) return false;
    path_ = QFileInfo(path).absoluteFilePath();
    // When the file saved is the one the buffer reads from (saveTo decides by the canonical path:
    // through a link or in another case too), it reads the new bytes: their lines again. After
    // Save As elsewhere, the original and its lines are still the old file's.
    const QString original = buffer_->originalPath();
    if (!original.isEmpty() && QFileInfo(original).canonicalFilePath() == QFileInfo(path).canonicalFilePath()) startCount();
    emit modificationChanged();
    viewport()->update();
    return true;
}

void LargeTextView::markSaved() {
    buffer_->markSaved();
    emit modificationChanged();
}

void LargeTextView::setLanguage(const Language& language) {
    const bool wasJson = json_;
    language_ = language;
    json_ = language.lexer && std::strcmp(language.lexer, "json") == 0;
    if (json_ != wasJson && (!path_.isEmpty() || !memory_.isNull())) startCount();
    viewport()->update();
}

void LargeTextView::setAppearance(const plumacode::Theme& theme, const QString& fontFamily, double fontSize, int zoom) {
    theme_ = theme;
    if (!fontFamily.isEmpty()) font_.setFamily(fontFamily);
    font_.setPointSizeF(std::max(4.0, fontSize + zoom));
    const QFontMetricsF metrics(font_);
    charWidth_ = std::max(1.0, metrics.horizontalAdvance(u'M'));
    lineHeight_ = int(std::ceil(metrics.height()));
    ascent_ = int(std::ceil(metrics.ascent()));
    QPalette p = palette();
    p.setColor(QPalette::Base, QColor::fromRgb(theme_.editor.background));
    setPalette(p);
    resizeEvent(nullptr);
}

void LargeTextView::setTabWidth(int columns) {
    tabWidth_ = std::max(1, columns);
    viewport()->update();
}

void LargeTextView::setReadOnly(bool readOnly) {
    readOnly_ = readOnly;
}

// ---- Layout ----

LargeTextView::Origin LargeTextView::originFor(qint64 position) const {
    position = std::clamp<qint64>(position, 0, buffer_->size());
    if (position == 0) return {0, true};
    const qint64 from = std::max<qint64>(0, position - 2 * kAnchor);
    const QByteArray before = buffer_->read(from, position - from);
    const qsizetype newline = before.lastIndexOf('\n');
    if (newline >= 0) return {from + newline + 1, true};
    if (from == 0) return {0, true};
    // No line end in the 2 × kAnchor bytes before: the last multiple of kAnchor (at a
    // character) starts a row.
    qint64 anchor = position / kAnchor * kAnchor;
    while (anchor < position && continuation(before[anchor - from])) ++anchor;
    return {anchor, false};
}

std::vector<LargeTextView::Row> LargeTextView::layout(Origin origin, qint64 until, int more) const {
    std::vector<Row> rows;
    const qint64 size = buffer_->size();
    Reader text(*buffer_, origin.position);
    qint64 pos = origin.position;
    qint64 lastNewline = origin.lineStart ? origin.position - 1 : origin.position / kAnchor * kAnchor - kAnchor - 1;
    qint64 previous = pos - 1;  // where the unit before started
    Row row{pos, pos, pos, origin.lineStart, !origin.lineStart};
    double column = 0;
    qint64 breakPos = -1;
    int after = 0;  // rows that start at or after `until`
    auto push = [&](qint64 end, qint64 next, bool endsLine) {
        row.end = end;
        row.next = next;
        rows.push_back(row);
        if (row.start >= until) ++after;
        row = Row{next, next, next, endsLine};
        column = 0;
        breakPos = -1;
    };
    while (pos < size && after <= more) {
        // A multiple of kAnchor inside a long line starts a row (at its first character).
        const qint64 block = pos / kAnchor * kAnchor;
        if (previous < block && pos >= block && lastNewline < block - kAnchor && column > 0) {
            qint64 snapped = block;
            const qint64 avail = text.available(block, 4);
            while (snapped < pos && snapped - block < avail && continuation(*text.at(snapped))) ++snapped;
            if (pos >= snapped) {
                push(pos, pos, false);
                row.anchored = true;
                continue;
            }
        }
        const qint64 available = text.available(pos, 4);
        if (available <= 0) break;
        const Unit unit = unitAt(text.at(pos), available);
        if (unit.kind == Unit::LineEnd) {
            lastNewline = pos + unit.length - 1;
            previous = pos;
            push(pos, pos + unit.length, true);
            pos += unit.length;
            continue;
        }
        const double width = unit.kind == Unit::Tab ? tabWidth_ - std::fmod(column, tabWidth_) : unit.columns;
        if (column > 0 && column + width > columns_) {
            if (breakPos > row.start && breakPos <= pos) {
                // After the last space or comma; what follows goes to the next row.
                const qint64 at = breakPos;
                push(at, at, false);
                pos = at;
                previous = at - 1;
            } else {
                push(pos, pos, false);
            }
            continue;
        }
        column += width;
        previous = pos;
        pos += unit.length;
        if (breakAfter(unit)) breakPos = pos;
    }
    if (pos >= size && after <= more) {
        row.end = row.next = size;
        rows.push_back(row);
    }
    return rows;
}

LargeTextView::Row LargeTextView::rowContaining(qint64 position) const {
    position = std::clamp<qint64>(position, 0, buffer_->size());
    const std::vector<Row> rows = layout(originFor(position), position, 0);
    Row found = rows.empty() ? Row{} : rows.front();
    for (const Row& r : rows)
        if (r.start <= position) found = r;
    return found;
}

std::optional<LargeTextView::Row> LargeTextView::rowAbove(const Row& row) const {
    if (row.start <= 0) return std::nullopt;
    return rowContaining(row.start - 1);
}

std::optional<LargeTextView::Row> LargeTextView::rowBelow(const Row& row) const {
    const qint64 size = buffer_->size();
    // The last row: the end of the text, or after a line end at the end (an empty last line).
    if (row.start >= size || (row.next >= size && row.next == row.end)) return std::nullopt;
    return rowContaining(row.next);
}

double LargeTextView::columnOf(const Row& row, qint64 position) const {
    Reader text(*buffer_, row.start);
    double column = 0;
    for (qint64 pos = row.start; pos < std::min(position, row.end);) {
        const qint64 available = text.available(pos, 4);
        if (available <= 0) break;
        const Unit u = unitAt(text.at(pos), available);
        column += u.kind == Unit::Tab ? tabWidth_ - std::fmod(column, tabWidth_) : u.columns;
        pos += u.length;
    }
    return column;
}

qint64 LargeTextView::positionAtColumn(const Row& row, double column) const {
    Reader text(*buffer_, row.start);
    double at = 0;
    for (qint64 pos = row.start; pos < row.end;) {
        const qint64 available = text.available(pos, 4);
        if (available <= 0) break;
        const Unit u = unitAt(text.at(pos), available);
        const double width = u.kind == Unit::Tab ? tabWidth_ - std::fmod(at, tabWidth_) : u.columns;
        if (at + width / 2 > column) return pos;
        at += width;
        pos += u.length;
    }
    return row.end;
}

std::vector<LargeTextView::Row> LargeTextView::rowsShown() {
    std::vector<Row> rows = layout(originFor(top_), top_, visibleRows());
    rows.erase(rows.begin(), std::find_if(rows.begin(), rows.end(), [this](const Row& r) { return r.start >= top_; }));
    if (rows.size() > size_t(visibleRows())) rows.resize(size_t(visibleRows()));
    return rows;
}

int LargeTextView::visibleRows() const {
    return std::max(1, viewport()->height() / std::max(1, lineHeight_));
}

int LargeTextView::gutterWidth() const {
    const qint64 lines = knownLines_.value_or(std::max<qint64>(1, buffer_->size() / 40));
    const int digits = std::max(4, int(std::log10(double(std::max<qint64>(1, lines)))) + 1);
    return int(std::ceil(charWidth_ * (digits + 2)));
}

bool LargeTextView::inJsonString(qint64 position) const {
    // The line count knows it at each multiple of kAnchor of the original; from the one before,
    // its bytes up to here (in the same run of the original: no edit between them).
    qint64 at = 0;
    for (const plumacode::ByteBuffer::Span& span : buffer_->spans()) {
        if (position >= at + span.length) {
            at += span.length;
            continue;
        }
        if (span.added) return false;
        const qint64 original = span.start + (position - at);
        const qint64 anchor = original / kAnchor * kAnchor;
        if (anchor < span.start) return false;
        const std::optional<bool> known = lines_->inString(anchor);
        if (!known) return false;
        bool string = *known, escaped = false;
        const QByteArray bytes = buffer_->readOriginal(anchor, original - anchor);
        for (const char c : bytes) {
            if (string) {
                if (escaped) escaped = false;
                else if (c == '\\') escaped = true;
                else if (c == '"') string = false;
            } else if (c == '"') {
                string = true;
            }
        }
        return string;
    }
    return false;
}

// ---- Painting ----

void LargeTextView::paintEvent(QPaintEvent*) {
    QPainter painter(viewport());
    const plumacode::Theme::Editor& e = theme_.editor;
    painter.fillRect(viewport()->rect(), QColor::fromRgb(e.background));
    const int gutter = gutterWidth();
    painter.fillRect(QRect(0, 0, gutter, viewport()->height()), QColor::fromRgb(e.lineNumberBackground));
    painter.setFont(font_);

    const Origin origin = originFor(top_);
    std::vector<Row> rows = layout(origin, top_, visibleRows());
    // The first row's line, from the line count (unknown while it has not got there).
    std::optional<qint64> line = lines_->lineOf(top_);

    // Colours: from the start of each line (or a multiple of kAnchor) shown.
    std::vector<Token> tokens;
    qint64 tokensFrom = 0, tokensTo = 0;
    auto colour = [&](qint64 position) {
        // No tokens when there is no lexer; fewer than bytes if the lexer stopped short.
        if (position >= tokensFrom && position < tokensTo && size_t(position - tokensFrom) < tokens.size()) {
            const Token t = tokens[size_t(position - tokensFrom)];
            const plumacode::TextStyle& s = theme_.syntax[size_t(t)];
            return QColor::fromRgb(s.hasColor ? s.color : e.foreground);
        }
        return QColor::fromRgb(e.foreground);
    };
    auto colourSegment = [&](qint64 from, bool lineStart, qint64 to) {
        tokens.clear();
        tokensFrom = from;
        tokensTo = to;
        if (!language_.lexer || to <= from) return;
        QByteArray text = buffer_->read(from, to - from);
        bool quoted = false;
        if (json_ && !lineStart) {
            quoted = inJsonString(from);
            if (quoted) text.prepend('"');
        }
        tokens = plumacode::highlight(QByteArrayView(text), language_);
        if (quoted && !tokens.empty()) tokens.erase(tokens.begin());
    };

    const qint64 selFrom = std::min(anchor_, caret_), selTo = std::max(anchor_, caret_);
    const Row caretRow = rowContaining(caret_);
    int y = 0;
    size_t first = 0;
    while (first < rows.size() && rows[first].start < top_) ++first;
    // The segment coloured: from the start of the line, or the multiple of kAnchor, before the
    // top; another one at each line or multiple of kAnchor after it.
    qint64 segment = origin.position;
    bool segmentLineStart = origin.lineStart;
    for (size_t i = first; i < rows.size() && y < viewport()->height(); ++i) {
        const Row& r = rows[i];
        if (i > first && (r.startsLine || r.anchored)) {
            segment = r.start;
            segmentLineStart = r.startsLine;
        }
        if (segment != tokensFrom || r.start >= tokensTo) {
            // To the end of its last row shown.
            qint64 end = r.end;
            for (size_t j = i + 1; j < rows.size() && j < i + size_t(visibleRows()) && !rows[j].startsLine && !rows[j].anchored; ++j)
                end = rows[j].end;
            colourSegment(segment, segmentLineStart, std::max(end, r.end));
        }
        if (r.start == caretRow.start)
            painter.fillRect(QRect(gutter, y, viewport()->width() - gutter, lineHeight_), QColor::fromRgb(e.currentLine));
        // The line number, on the first row of a line.
        if (r.startsLine && line) {
            painter.setPen(QColor::fromRgb(e.lineNumber));
            painter.drawText(QRectF(0, y, gutter - charWidth_, lineHeight_), Qt::AlignRight | Qt::AlignVCenter,
                             QString::number(*line + 1));
        }
        // The text, in runs of one colour; the selection behind it.
        Reader text(*buffer_, r.start);
        double column = 0;
        QString run;
        QColor runColour;
        double runColumn = 0;
        auto flush = [&] {
            if (run.isEmpty()) return;
            painter.setPen(runColour);
            painter.drawText(QPointF(gutter + charWidth_ / 2 + runColumn * charWidth_, y + ascent_), run);
            run.clear();
        };
        for (qint64 pos = r.start; pos < r.end;) {
            const qint64 available = text.available(pos, 4);
            if (available <= 0) break;
            const Unit u = unitAt(text.at(pos), available);
            int columns = 0;
            const QString glyphs = shown(u, text.at(pos), column, tabWidth_, &columns);
            if (pos >= selFrom && pos < selTo)
                painter.fillRect(QRectF(gutter + charWidth_ / 2 + column * charWidth_, y, columns * charWidth_, lineHeight_),
                                 QColor::fromRgb(e.selection));
            const QColor c = (u.kind == Unit::Invalid || u.kind == Unit::Control) ? QColor::fromRgb(e.lineNumber) : colour(pos);
            const bool alone = u.kind != Unit::Char || u.columns != 1;
            if (c != runColour || alone) flush();
            if (run.isEmpty()) {
                runColour = c;
                runColumn = column;
            }
            run += glyphs;
            if (alone) flush();
            column += columns;
            pos += u.length;
        }
        flush();
        // The selection over the line end.
        if (r.next > r.end && r.end >= selFrom && r.end < selTo)
            painter.fillRect(QRectF(gutter + charWidth_ / 2 + column * charWidth_, y, charWidth_, lineHeight_), QColor::fromRgb(e.selection));
        // The caret.
        if (hasFocus() && caretShown_ && r.start == caretRow.start) {
            const double x = gutter + charWidth_ / 2 + columnOf(r, caret_) * charWidth_;
            painter.fillRect(QRectF(x, y, 2, lineHeight_), QColor::fromRgb(e.caret));
        }
        if (r.next > r.end && line) line = *line + 1;
        y += lineHeight_;
    }
}

void LargeTextView::resizeEvent(QResizeEvent*) {
    columns_ = std::max(10, int((viewport()->width() - gutterWidth() - charWidth_) / charWidth_));
    top_ = rowContaining(top_).start;
    updateScrollBar();
    if (findBar_) findBar_->move(viewport()->width() - findBar_->width() - 8, 4);
    viewport()->update();
}

// ---- Scrolling ----

void LargeTextView::updateScrollBar() {
    const qint64 size = buffer_->size();
    scrollScale_ = size / 2'000'000'000 + 1;
    settingBar_ = true;
    QScrollBar* bar = verticalScrollBar();
    bar->setRange(0, int(size / scrollScale_));
    bar->setPageStep(int(std::max<qint64>(1, qint64(visibleRows()) * columns_ / scrollScale_)));
    bar->setSingleStep(int(std::max<qint64>(1, columns_ / scrollScale_)));
    bar->setValue(int(top_ / scrollScale_));
    settingBar_ = false;
}

void LargeTextView::scrolledByBar(int value) {
    if (settingBar_) return;
    endSmoothScroll();
    top_ = rowContaining(qint64(value) * scrollScale_).start;
    viewport()->update();
}

void LargeTextView::scrollTo(qint64 position) {
    endSmoothScroll();
    top_ = rowContaining(position).start;
    updateScrollBar();
    viewport()->update();
}

void LargeTextView::setSmoothScrolling(bool on) {
    smoothScrolling_ = on;
    if (!on) endSmoothScroll();
}

void LargeTextView::scrollByPixels(double pixels) {
    double offset = offset_ + pixels;
    Row row = rowContaining(top_);
    while (offset >= lineHeight_) {
        const std::optional<Row> next = rowBelow(row);
        if (!next) {
            offset = 0;
            break;
        }
        row = *next;
        offset -= lineHeight_;
    }
    while (offset < 0) {
        const std::optional<Row> above = rowAbove(row);
        if (!above) {
            offset = 0;
            break;
        }
        row = *above;
        offset += lineHeight_;
    }
    offset_ = std::round(offset * 1000) / 1000;
    if (row.start != top_) {
        top_ = row.start;
        updateScrollBar();
    }
    applyScrollOffset();
    viewport()->update();
}

void LargeTextView::applyScrollOffset() {
    // As the editor (EditorView::applyScrollOffset): the viewport a row taller, moved up.
    const int top = int(std::lround(offset_));
    setViewportMargins(0, -top, 0, offset_ > 0 ? -(lineHeight_ - top) : 0);
    if (offset_ > 0)
        for (QWidget* w : findChildren<QWidget*>(Qt::FindDirectChildrenOnly))
            if (w->objectName().startsWith(QLatin1String("qt_scrollarea_"))) w->raise();
}

void LargeTextView::endSmoothScroll() {
    if (offset_ == 0) return;
    offset_ = 0;
    applyScrollOffset();
}

void LargeTextView::wheelEvent(QWheelEvent* event) {
    if (smoothScrolling_ && !event->pixelDelta().isNull() && std::abs(event->angleDelta().y()) >= std::abs(event->angleDelta().x()) &&
        !(event->modifiers() & Qt::ControlModifier)) {
        scrollByPixels(-event->pixelDelta().y());
        event->accept();
        return;
    }
    endSmoothScroll();
    const int rows = -event->angleDelta().y() / 40;
    Row row = rowContaining(top_);
    for (int i = 0; i < std::abs(rows); ++i) {
        const std::optional<Row> next = rows > 0 ? rowBelow(row) : rowAbove(row);
        if (!next) break;
        row = *next;
    }
    if (row.start != top_) {
        top_ = row.start;
        updateScrollBar();
        viewport()->update();
    }
    event->accept();
}

void LargeTextView::ensureCaretVisible() {
    endSmoothScroll();
    const Row caretRow = rowContaining(caret_);
    if (caretRow.start < top_) {
        top_ = caretRow.start;
    } else {
        const std::vector<Row> rows = rowsShown();
        const bool shown = !rows.empty() && caretRow.start <= rows.back().start;
        if (!shown) {
            // The caret's row last on screen.
            Row row = caretRow;
            for (int i = 1; i < visibleRows(); ++i) {
                const std::optional<Row> above = rowAbove(row);
                if (!above) break;
                row = *above;
            }
            top_ = row.start;
        }
    }
    updateScrollBar();
    viewport()->update();
}

// ---- Caret and selection ----

qint64 LargeTextView::nextCharacter(qint64 position) const {
    if (position >= buffer_->size()) return buffer_->size();
    const QByteArray bytes = buffer_->read(position, 4);
    return position + unitAt(bytes.constData(), bytes.size()).length;
}

qint64 LargeTextView::previousCharacter(qint64 position) const {
    if (position <= 0) return 0;
    const qint64 from = std::max<qint64>(0, position - 4);
    const QByteArray bytes = buffer_->read(from, position - from);
    qint64 at = bytes.size() - 1;
    if (bytes[at] == '\n' && at > 0 && bytes[at - 1] == '\r') return from + at - 1;
    while (at > 0 && continuation(bytes[at]) && bytes.size() - at < 4) --at;
    // Only if it is the start of a character that ends here.
    const Unit u = unitAt(bytes.constData() + at, bytes.size() - at);
    if (at + u.length != bytes.size()) at = bytes.size() - 1;
    return from + at;
}

qint64 LargeTextView::wordEdge(qint64 position, bool forward) const {
    auto word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || (static_cast<unsigned char>(c) & 0x80); };
    const qint64 size = buffer_->size();
    if (forward) {
        const QByteArray bytes = buffer_->read(position, std::min<qint64>(size - position, 4096));
        qint64 i = 0;
        while (i < bytes.size() && !word(bytes[i])) ++i;
        while (i < bytes.size() && word(bytes[i])) ++i;
        return position + std::max<qint64>(i, bytes.isEmpty() ? 0 : 1);
    }
    const qint64 from = std::max<qint64>(0, position - 4096);
    const QByteArray bytes = buffer_->read(from, position - from);
    qint64 i = bytes.size();
    while (i > 0 && !word(bytes[i - 1])) --i;
    while (i > 0 && word(bytes[i - 1])) --i;
    return from + std::min<qint64>(i, std::max<qint64>(0, bytes.size() - 1));
}

void LargeTextView::setSelection(qint64 anchor, qint64 caret) {
    anchor_ = std::clamp<qint64>(anchor, 0, buffer_->size());
    caret_ = std::clamp<qint64>(caret, 0, buffer_->size());
    stickyColumn_ = -1;
    restartBlink();
    ensureCaretVisible();
    emit caretMoved();
}

void LargeTextView::moveCaret(qint64 position, bool extend, bool keepColumn) {
    caret_ = std::clamp<qint64>(position, 0, buffer_->size());
    if (!extend) anchor_ = caret_;
    if (!keepColumn) stickyColumn_ = -1;
    buffer_->closeStep();
    restartBlink();
    ensureCaretVisible();
    emit caretMoved();
}

QByteArray LargeTextView::selectedText() const {
    const qint64 from = std::min(anchor_, caret_), to = std::max(anchor_, caret_);
    return buffer_->read(from, std::min(to - from, kMaxCopy));
}

void LargeTextView::selectAll() {
    anchor_ = 0;
    caret_ = buffer_->size();
    viewport()->update();
    emit caretMoved();
}

std::optional<qint64> LargeTextView::caretLine() const {
    const std::optional<qint64> line = lines_->lineOf(caret_);
    return line ? std::optional(*line + 1) : std::nullopt;
}

std::optional<qint64> LargeTextView::caretColumn() const {
    const Origin origin = originFor(caret_);
    if (!origin.lineStart) return std::nullopt;
    Reader text(*buffer_, origin.position);
    qint64 characters = 0;
    for (qint64 pos = origin.position; pos < caret_;) {
        const qint64 available = text.available(pos, 4);
        if (available <= 0) break;
        pos += unitAt(text.at(pos), available).length;
        ++characters;
    }
    return characters + 1;
}

std::optional<qint64> LargeTextView::lineCount() const {
    if (!lines_->isComplete()) return std::nullopt;
    const std::optional<qint64> last = lines_->lineOf(buffer_->size());
    return last ? std::optional(*last + 1) : std::nullopt;
}

bool LargeTextView::goToLine(qint64 line) {
    const std::optional<qint64> start = lines_->startOf(line - 1);
    if (!start) return false;
    anchor_ = caret_ = *start;
    top_ = rowContaining(*start).start;
    // A few rows above it, as the code editor does.
    for (int i = 0; i < visibleRows() / 3; ++i) {
        const std::optional<Row> above = rowAbove(rowContaining(top_));
        if (!above) break;
        top_ = above->start;
    }
    updateScrollBar();
    viewport()->update();
    emit caretMoved();
    return true;
}

// ---- Editing ----

void LargeTextView::replace(qint64 from, qint64 to, QByteArrayView with, int merge) {
    if (readOnly_) return;
    const bool wasModified = buffer_->isModified();
    buffer_->replace(from, to - from, with, merge);
    // What was above the top moved the top.
    if (from < top_) top_ = std::max(from, top_ + (qint64(with.size()) - (to - from)));
    afterChange(from + with.size());
    if (wasModified != buffer_->isModified()) emit modificationChanged();
}

void LargeTextView::afterChange(qint64 caret) {
    top_ = rowContaining(std::min(top_, buffer_->size())).start;
    caret_ = anchor_ = std::clamp<qint64>(caret, 0, buffer_->size());
    stickyColumn_ = -1;
    emit contentChanged();
    restartBlink();
    ensureCaretVisible();
    emit caretMoved();
}

void LargeTextView::insertText(QByteArrayView utf8, bool typing) {
    const qint64 from = std::min(anchor_, caret_), to = std::max(anchor_, caret_);
    replace(from, to, utf8, typing && from == to ? 1 : 0);
}

bool LargeTextView::canUndo() const {
    return buffer_->canUndo() || undoBefore_;
}

void LargeTextView::undo() {
    if (readOnly_) return;
    if (!buffer_->canUndo() && undoBefore_) {
        const std::function<void()> before = undoBefore_;  // may close this
        before();
        return;
    }
    const bool wasModified = buffer_->isModified();
    if (const auto step = buffer_->undo()) afterChange(step->position + step->inserted);
    if (wasModified != buffer_->isModified()) emit modificationChanged();
}

void LargeTextView::redo() {
    if (readOnly_) return;
    const bool wasModified = buffer_->isModified();
    if (const auto step = buffer_->redo()) afterChange(step->position + step->inserted);
    if (wasModified != buffer_->isModified()) emit modificationChanged();
}

void LargeTextView::copy() {
    if (anchor_ == caret_) return;
    QApplication::clipboard()->setText(QString::fromUtf8(selectedText()));
}

void LargeTextView::cut() {
    if (anchor_ == caret_ || readOnly_) return;
    copy();
    insertText({});
}

void LargeTextView::paste() {
    const QByteArray text = QApplication::clipboard()->text().toUtf8();
    if (!text.isEmpty()) insertText(text);
}

// ---- Find ----

bool LargeTextView::find(const QByteArray& text, bool forward, bool ignoreCase) {
    if (text.isEmpty()) return false;
    const qint64 from = forward ? std::max(anchor_, caret_) : std::min(anchor_, caret_);
    std::optional<qint64> at = buffer_->find(text, from, forward, ignoreCase);
    if (!at) at = buffer_->find(text, forward ? 0 : buffer_->size(), forward, ignoreCase);  // round the end
    if (!at) return false;
    setSelection(*at, *at + text.size());
    return true;
}

void LargeTextView::showFindBar() {
    openBar(false);
}

void LargeTextView::findAgain(bool forward) {
    if (!findField_ || goingTo_ || findField_->text().isEmpty()) return showFindBar();
    find(findField_->text().toUtf8(), forward, !findCase_->isChecked());
}

void LargeTextView::showGoToBar() {
    openBar(true);
}

void LargeTextView::openBar(bool goTo) {
    if (!findBar_) {
        findBar_ = new QWidget(viewport());
        findBar_->setAutoFillBackground(true);
        auto* row = new QHBoxLayout(findBar_);
        row->setContentsMargins(6, 4, 6, 4);
        findField_ = new QLineEdit(findBar_);
        findField_->setMinimumWidth(220);
        findCase_ = new QToolButton(findBar_);
        findCase_->setText(QStringLiteral("Aa"));
        findCase_->setCheckable(true);
        findCase_->setToolTip(tr("Match Case"));
        auto* close = new QToolButton(findBar_);
        close->setText(QStringLiteral("✕"));
        close->setToolTip(tr("Close"));
        row->addWidget(findField_);
        row->addWidget(findCase_);
        row->addWidget(close);
        connect(findField_, &QLineEdit::returnPressed, this, [this] {
            bool done = false;
            if (goingTo_) {
                bool number = false;
                const qint64 line = findField_->text().trimmed().toLongLong(&number);
                done = number && goToLine(line);
                if (done) {
                    findBar_->hide();
                    setFocus();
                } else if (number && !lines_->isComplete()) {
                    findField_->setPlaceholderText(tr("Counting lines… %1%").arg(int(lines_->progress() * 100)));
                    findField_->clear();
                    return;
                }
            } else {
                done = find(findField_->text().toUtf8(), !(QApplication::keyboardModifiers() & Qt::ShiftModifier),
                            !findCase_->isChecked());
            }
            findField_->setStyleSheet(done || findField_->text().isEmpty() ? QString() : QStringLiteral("color: #d00"));
        });
        connect(close, &QToolButton::clicked, this, [this] {
            findBar_->hide();
            setFocus();
        });
    }
    goingTo_ = goTo;
    findCase_->setVisible(!goTo);
    findField_->setStyleSheet({});
    findField_->setPlaceholderText(goTo ? tr("Line number") : tr("Find"));
    findField_->setAccessibleName(goTo ? tr("Go to Line") : tr("Find"));
    if (goTo) findField_->clear();
    else if (anchor_ != caret_ && std::abs(caret_ - anchor_) < 200) findField_->setText(QString::fromUtf8(selectedText()));
    findBar_->adjustSize();
    findBar_->move(viewport()->width() - findBar_->width() - 8, 4);
    findBar_->show();
    findField_->setFocus();
    findField_->selectAll();
}

// ---- Input ----

void LargeTextView::keyPressEvent(QKeyEvent* event) {
    if (event->key() != Qt::Key_Shift && event->key() != Qt::Key_Control && event->key() != Qt::Key_Meta && event->key() != Qt::Key_Alt)
        endSmoothScroll();
    const Qt::KeyboardModifiers mods = event->modifiers();
    const bool shift = mods & Qt::ShiftModifier;
#ifdef Q_OS_MACOS
    const bool line = mods & Qt::ControlModifier;  // Cmd: to the row's or document's ends
    const bool word = mods & Qt::AltModifier;
#else
    const bool line = false;
    const bool word = mods & Qt::ControlModifier;
#endif
    const bool document = (mods & Qt::ControlModifier) != 0;
    if (event == QKeySequence::Undo) return undo();
    if (event == QKeySequence::Redo) return redo();
    if (event == QKeySequence::Copy) return copy();
    if (event == QKeySequence::Cut) return cut();
    if (event == QKeySequence::Paste) return paste();
    if (event == QKeySequence::SelectAll) return selectAll();
    if (event == QKeySequence::Find) return showFindBar();
    if (event == QKeySequence::FindNext || event == QKeySequence::FindPrevious) return findAgain(event == QKeySequence::FindNext);
    const bool hasSelection = anchor_ != caret_;
    const qint64 selFrom = std::min(anchor_, caret_), selTo = std::max(anchor_, caret_);
    switch (event->key()) {
    case Qt::Key_Left:
        if (line) return moveCaret(rowContaining(caret_).start, shift);
        if (hasSelection && !shift) return moveCaret(selFrom, false);
        return moveCaret(word ? wordEdge(caret_, false) : previousCharacter(caret_), shift);
    case Qt::Key_Right:
        if (line) return moveCaret(rowContaining(caret_).end, shift);
        if (hasSelection && !shift) return moveCaret(selTo, false);
        return moveCaret(word ? wordEdge(caret_, true) : nextCharacter(caret_), shift);
    case Qt::Key_Up:
    case Qt::Key_Down: {
        const bool down = event->key() == Qt::Key_Down;
        if (line) return moveCaret(down ? buffer_->size() : 0, shift);
        const Row row = rowContaining(caret_);
        if (stickyColumn_ < 0) stickyColumn_ = columnOf(row, caret_);
        const std::optional<Row> to = down ? rowBelow(row) : rowAbove(row);
        if (!to) return moveCaret(down ? buffer_->size() : 0, shift, true);
        return moveCaret(positionAtColumn(*to, stickyColumn_), shift, true);
    }
    case Qt::Key_Home:
        return moveCaret(document ? 0 : rowContaining(caret_).start, shift);
    case Qt::Key_End:
        return moveCaret(document ? buffer_->size() : rowContaining(caret_).end, shift);
    case Qt::Key_PageUp:
    case Qt::Key_PageDown: {
        const bool down = event->key() == Qt::Key_PageDown;
        Row row = rowContaining(caret_);
        Row top = rowContaining(top_);
        if (stickyColumn_ < 0) stickyColumn_ = columnOf(row, caret_);
        for (int i = 0; i + 1 < visibleRows(); ++i) {
            const std::optional<Row> r = down ? rowBelow(row) : rowAbove(row);
            const std::optional<Row> t = down ? rowBelow(top) : rowAbove(top);
            if (!r) break;
            row = *r;
            if (t) top = *t;
        }
        top_ = top.start;
        return moveCaret(positionAtColumn(row, stickyColumn_), shift, true);
    }
    case Qt::Key_Backspace:
        if (hasSelection) return insertText({});
        if (caret_ > 0) replace(previousCharacter(caret_), caret_, {}, 2);
        return;
    case Qt::Key_Delete:
        if (hasSelection) return insertText({});
        if (caret_ < buffer_->size()) replace(caret_, nextCharacter(caret_), {}, 3);
        return;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        return insertText(lineEnding_);
    case Qt::Key_Tab:
        return insertText(indent_);
    case Qt::Key_Escape:
        if (findBar_ && findBar_->isVisible()) findBar_->hide();
        return;
    default:
        break;
    }
    const QString text = event->text();
    if (!text.isEmpty() && text.front().isPrint() && !(mods & Qt::ControlModifier)) {
        insertText(text.toUtf8(), true);
        return;
    }
    QAbstractScrollArea::keyPressEvent(event);
}

void LargeTextView::inputMethodEvent(QInputMethodEvent* event) {
    if (!event->commitString().isEmpty()) insertText(event->commitString().toUtf8(), true);
    event->accept();
}

qint64 LargeTextView::positionAt(QPoint point) {
    const std::vector<Row> rows = rowsShown();
    if (rows.empty()) return 0;
    const int index = std::clamp(point.y() / std::max(1, lineHeight_), 0, int(rows.size()) - 1);
    if (point.y() >= int(rows.size()) * lineHeight_ && rows.back().next >= buffer_->size()) return buffer_->size();
    const double column = (point.x() - gutterWidth() - charWidth_ / 2) / charWidth_;
    return positionAtColumn(rows[size_t(index)], std::max(0.0, column));
}

void LargeTextView::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) return QAbstractScrollArea::mousePressEvent(event);
    setFocus();
    selecting_ = true;
    moveCaret(positionAt(event->position().toPoint()), event->modifiers() & Qt::ShiftModifier);
}

void LargeTextView::mouseMoveEvent(QMouseEvent* event) {
    if (!selecting_ || !(event->buttons() & Qt::LeftButton)) return;
    caret_ = positionAt(event->position().toPoint());
    viewport()->update();
    emit caretMoved();
}

void LargeTextView::mouseDoubleClickEvent(QMouseEvent* event) {
    const qint64 at = positionAt(event->position().toPoint());
    const qint64 start = wordEdge(nextCharacter(at), false);
    setSelection(start, wordEdge(start, true));
}

void LargeTextView::focusInEvent(QFocusEvent* event) {
    restartBlink();
    QAbstractScrollArea::focusInEvent(event);
}

void LargeTextView::focusOutEvent(QFocusEvent* event) {
    if (blinkTimer_) killTimer(blinkTimer_);
    blinkTimer_ = 0;
    selecting_ = false;
    viewport()->update();
    QAbstractScrollArea::focusOutEvent(event);
}

void LargeTextView::restartBlink() {
    caretShown_ = true;
    if (blinkTimer_) killTimer(blinkTimer_);
    const int interval = QApplication::cursorFlashTime() / 2;
    blinkTimer_ = interval > 0 && hasFocus() ? startTimer(interval) : 0;
    viewport()->update();
}

void LargeTextView::timerEvent(QTimerEvent* event) {
    if (event->timerId() == blinkTimer_) {
        caretShown_ = !caretShown_;
        viewport()->update();
    } else if (event->timerId() == countTimer_) {
        if (lines_->isComplete()) {
            killTimer(countTimer_);
            countTimer_ = 0;
            knownLines_ = lineCount();
            resizeEvent(nullptr);  // the gutter's width
            emit linesCounted();
        }
        viewport()->update();
    }
}

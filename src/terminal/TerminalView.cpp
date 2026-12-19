// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "terminal/TerminalView.h"

#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QUrl>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QHBoxLayout>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QRegularExpression>
#include <QScrollBar>
#include <QTimer>
#include <QToolButton>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

#include <vterm_keycodes.h>

#include "core/Theme.h"

namespace plumacode {

namespace {

constexpr int kPadding = 4;  // pixels around the cells

// The modifier the user presses as Control: on macOS, Qt calls it Meta (Command is Control).
#if defined(Q_OS_MACOS)
constexpr Qt::KeyboardModifier kControl = Qt::MetaModifier;
constexpr Qt::KeyboardModifier kCommand = Qt::ControlModifier;
#else
constexpr Qt::KeyboardModifier kControl = Qt::ControlModifier;
#endif

int specialKey(int key) {
    switch (key) {
    case Qt::Key_Return:
    case Qt::Key_Enter:
        return VTERM_KEY_ENTER;
    case Qt::Key_Tab:
    case Qt::Key_Backtab:
        return VTERM_KEY_TAB;
    case Qt::Key_Backspace:
        return VTERM_KEY_BACKSPACE;
    case Qt::Key_Escape:
        return VTERM_KEY_ESCAPE;
    case Qt::Key_Up:
        return VTERM_KEY_UP;
    case Qt::Key_Down:
        return VTERM_KEY_DOWN;
    case Qt::Key_Left:
        return VTERM_KEY_LEFT;
    case Qt::Key_Right:
        return VTERM_KEY_RIGHT;
    case Qt::Key_Insert:
        return VTERM_KEY_INS;
    case Qt::Key_Delete:
        return VTERM_KEY_DEL;
    case Qt::Key_Home:
        return VTERM_KEY_HOME;
    case Qt::Key_End:
        return VTERM_KEY_END;
    case Qt::Key_PageUp:
        return VTERM_KEY_PAGEUP;
    case Qt::Key_PageDown:
        return VTERM_KEY_PAGEDOWN;
    default:
        break;
    }
    if (key >= Qt::Key_F1 && key <= Qt::Key_F35) return VTERM_KEY_FUNCTION(key - Qt::Key_F1 + 1);
    return VTERM_KEY_NONE;
}

QColor rgb(quint32 c) {
    return QColor::fromRgb(QRgb(0xFF000000 | c));
}

}  // namespace

TerminalView::TerminalView(TerminalSession* session, QWidget* parent) : QAbstractScrollArea(parent), session_(session) {
    setFrameShape(QFrame::NoFrame);
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_InputMethodEnabled);
    viewport()->setAttribute(Qt::WA_OpaquePaintEvent);
    viewport()->setCursor(Qt::IBeamCursor);
    viewport()->setMouseTracking(true);  // TM-04: links under the mouse
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    font_ = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    if (session_) {
        connect(session_, &TerminalSession::changed, this, &TerminalView::sessionChanged);
        connect(session_, &TerminalSession::scrolledBack, this, &TerminalView::linesScrolledBack);
        connect(session_, &TerminalSession::titleChanged, this, [this] { emit titleChanged(session_->title()); });
    }
    setAppearance(Theme{}, {}, 0);
}

void TerminalView::setAppearance(const Theme& theme, const QString& fontFamily, double fontSize) {
    QFont font = fontFamily.isEmpty() ? QFontDatabase::systemFont(QFontDatabase::FixedFont) : QFont(fontFamily);
    font.setStyleHint(QFont::TypeWriter);
    if (fontSize > 0) font.setPointSizeF(fontSize);
    font.setKerning(false);
    font_ = font;
    const QFontMetricsF metrics(font_);
    cellWidth_ = std::max(1.0, metrics.horizontalAdvance(QLatin1Char('M')));
    cellHeight_ = std::max(1.0, std::ceil(metrics.lineSpacing()));
    ascent_ = metrics.ascent();
    foreground_ = theme.terminalForeground();
    background_ = theme.terminalBackground();
    cursor_ = theme.terminalCursor();
    selection_ = theme.terminalSelection();
    if (session_) session_->setColours(foreground_, background_, theme.terminalAnsi());
    QPalette p = palette();
    p.setColor(QPalette::Base, rgb(background_));
    p.setColor(QPalette::Window, rgb(background_));
    viewport()->setPalette(p);
    relayout();
    viewport()->update();
}

int TerminalView::topRow() const {
    return session_ ? session_->scrollbackLines() - back_ : 0;
}

TerminalView::Point TerminalView::pointAt(const QPoint& at, bool cell) const {
    const int rows = session_ ? session_->rows() : 1;
    const int columns = session_ ? session_->columns() : 1;
    const int row = std::clamp(int(std::floor((at.y() - kPadding) / cellHeight_)), 0, rows - 1);
    // A selection's end goes between cells (the nearer edge); the mouse, to a program, is in one.
    const double x = (at.x() - kPadding) / cellWidth_;
    const int column = cell ? std::clamp(int(std::floor(x)), 0, columns - 1) : std::clamp(int(std::lround(x)), 0, columns);
    return {topRow() + row, column};
}

void TerminalView::relayout() {
    if (!session_) return;
    const int rows = std::max(1, int((viewport()->height() - 2 * kPadding) / cellHeight_));
    const int columns = std::max(2, int((viewport()->width() - 2 * kPadding) / cellWidth_));
    session_->resize(rows, columns);
    updateScrollBar();
}

void TerminalView::updateScrollBar() {
    if (!session_) return;
    settingBar_ = true;
    QScrollBar* bar = verticalScrollBar();
    const int lines = session_->scrollbackLines();
    back_ = std::clamp(back_, 0, lines);
    bar->setRange(0, lines);
    bar->setPageStep(session_->rows());
    bar->setSingleStep(1);
    bar->setValue(lines - back_);
    settingBar_ = false;
}

void TerminalView::scrollContentsBy(int, int) {
    if (settingBar_ || !session_) return;
    back_ = session_->scrollbackLines() - verticalScrollBar()->value();
    viewport()->update();
}

void TerminalView::scrollToBottom() {
    if (back_ == 0) return;
    back_ = 0;
    updateScrollBar();
    viewport()->update();
}

void TerminalView::sessionChanged() {
    updateScrollBar();
    viewport()->update();
    // New output: the matches again, once it settles.
    if (findVisible() && !findText().isEmpty() && findTimer_) findTimer_->start();
}

void TerminalView::linesScrolledBack(int lines) {
    // Looking back: the same text stays in view.
    if (back_ > 0) back_ += lines;
    // At the scrollback's limit the oldest lines go: what is selected moves up with the text.
    if (session_ && session_->scrollbackLines() >= TerminalSession::kScrollback && hasSelection()) {
        selectionStart_.row -= lines;
        selectionEnd_.row -= lines;
    }
    // And so do the matches found (those that went, with them).
    if (session_ && session_->scrollbackLines() >= TerminalSession::kScrollback && !matches_.empty()) {
        const Match was = current_ >= 0 ? matches_[size_t(current_)] : Match{};
        std::erase_if(matches_, [lines](Match& m) { return (m.row -= lines) < 0; });
        if (current_ >= 0) {
            current_ = was.row - lines < 0 ? -1 : int(std::find_if(matches_.begin(), matches_.end(), [&](const Match& m) {
                                                         return m.row == was.row - lines && m.column == was.column;
                                                     }) - matches_.begin());
            if (current_ >= int(matches_.size())) current_ = -1;
        }
        updateFindCount();
    }
    updateScrollBar();
}

void TerminalView::resizeEvent(QResizeEvent* event) {
    QAbstractScrollArea::resizeEvent(event);
    relayout();
    placeFindBar();
}

void TerminalView::paintEvent(QPaintEvent*) {
    QPainter p(viewport());
    p.fillRect(viewport()->rect(), rgb(background_));
    if (!session_) return;
    const int rows = session_->rows();
    const int top = topRow();
    const int scrollback = session_->scrollbackLines();
    Point from = std::min(selectionStart_, selectionEnd_);
    Point to = std::max(selectionStart_, selectionEnd_);
    const bool selected = hasSelection();
    QFont bold = font_;
    bold.setBold(true);
    QFont italic = font_;
    italic.setItalic(true);
    QFont boldItalic = bold;
    boldItalic.setItalic(true);

    // TM-04: the matches found, half the selection's colour (the current one is selected).
    const bool finding = findVisible() && !matches_.empty();
    const quint32 matchColour = [this] {
        quint32 c = 0;
        for (int shift : {16, 8, 0}) c |= ((((selection_ >> shift) & 0xFF) + ((background_ >> shift) & 0xFF)) / 2) << shift;
        return c;
    }();
    auto firstMatch = std::lower_bound(matches_.begin(), matches_.end(), top, [](const Match& m, int row) { return m.row < row; });

    for (int vr = 0; vr < rows; ++vr) {
        const int row = top + vr;
        const TerminalSession::Line line = session_->line(row - scrollback);
        const double y = kPadding + vr * cellHeight_;
        const int count = int(line.size());
        while (finding && firstMatch != matches_.end() && firstMatch->row < row) ++firstMatch;
        auto inAMatch = [&](int c) {
            for (auto m = firstMatch; finding && m != matches_.end() && m->row == row; ++m)
                if (c >= m->column && c < m->end) return true;
            return false;
        };
        // Backgrounds, then the text over them.
        auto colours = [&](int c, quint32* fg, quint32* bg) {
            const TerminalSession::Cell& cell = line[size_t(c)];
            quint32 f = (cell.flags & TerminalSession::DefaultFg) ? foreground_ : cell.fg;
            quint32 b = (cell.flags & TerminalSession::DefaultBg) ? background_ : cell.bg;
            if (cell.flags & TerminalSession::Reverse) std::swap(f, b);
            if (finding && inAMatch(c)) b = matchColour;
            if (selected) {
                const Point at{row, c};
                if (!(at < from) && at < to) b = selection_;
            }
            *fg = f;
            *bg = b;
        };
        for (int c = 0; c < count;) {
            quint32 fg = 0, bg = 0;
            colours(c, &fg, &bg);
            int end = c + 1;
            for (; end < count; ++end) {
                quint32 f2 = 0, b2 = 0;
                colours(end, &f2, &b2);
                if (b2 != bg) break;
            }
            if (bg != background_) p.fillRect(QRectF(kPadding + c * cellWidth_, y, (end - c) * cellWidth_, cellHeight_), rgb(bg));
            c = end;
        }
        // The selection over the blanks past the end of the line.
        if (selected) {
            const int columns = session_->columns();
            for (int c = count; c < columns; ++c) {
                const Point at{row, c};
                if (!(at < from) && at < to) p.fillRect(QRectF(kPadding + c * cellWidth_, y, cellWidth_, cellHeight_), rgb(selection_));
            }
        }
        for (int c = 0; c < count;) {
            const TerminalSession::Cell& cell = line[size_t(c)];
            if (cell.ch == 0 || cell.ch == U' ' || cell.isWideTail() || (cell.flags & TerminalSession::Conceal)) {
                ++c;
                continue;
            }
            quint32 fg = 0, bg = 0;
            colours(c, &fg, &bg);
            const quint16 style = cell.flags & (TerminalSession::Bold | TerminalSession::Italic | TerminalSession::Underline | TerminalSession::Strike);
            // A run of plain ASCII in one style is drawn at once; anything else cell by cell, so
            // that a fallback font's other widths do not move what follows.
            QString text;
            int end = c;
            if (cell.ch < 0x80 && !(cell.flags & TerminalSession::Wide)) {
                for (; end < count; ++end) {
                    const TerminalSession::Cell& next = line[size_t(end)];
                    if (next.ch >= 0x80 || next.ch == 0 || next.isWideTail() || (next.flags & TerminalSession::Wide)) break;
                    quint32 f2 = 0, b2 = 0;
                    colours(end, &f2, &b2);
                    const quint16 s2 = next.flags & (TerminalSession::Bold | TerminalSession::Italic | TerminalSession::Underline | TerminalSession::Strike);
                    if (f2 != fg || s2 != style) break;
                    text += QChar(char16_t(next.ch));
                }
            } else {
                text = QString::fromUcs4(&cell.ch, 1);
                end = c + 1;
            }
            const bool b = style & TerminalSession::Bold;
            const bool i = style & TerminalSession::Italic;
            QFont f = b && i ? boldItalic : b ? bold : i ? italic : font_;
            f.setUnderline(style & TerminalSession::Underline);
            f.setStrikeOut(style & TerminalSession::Strike);
            p.setFont(f);
            p.setPen(rgb(fg));
            p.drawText(QPointF(kPadding + c * cellWidth_, y + ascent_), text);
            c = end;
        }
    }

    // TM-04: the link under the mouse, underlined.
    if (hovered_ && hovered_->row >= top && hovered_->row < top + rows) {
        const double y = kPadding + (hovered_->row - top + 1) * cellHeight_ - 1;
        p.setPen(QPen(rgb(foreground_), 1));
        p.drawLine(QPointF(kPadding + hovered_->column * cellWidth_, y), QPointF(kPadding + hovered_->end * cellWidth_, y));
    }

    // The cursor, on the screen (not while looking back past it).
    const int cursorRow = session_->cursorRow() + back_;
    if (session_->cursorVisible() && session_->isRunning() && cursorRow >= 0 && cursorRow < rows) {
        const QRectF cell(kPadding + session_->cursorColumn() * cellWidth_, kPadding + cursorRow * cellHeight_, cellWidth_, cellHeight_);
        if (!hasFocus()) {
            p.setPen(rgb(cursor_));
            p.setBrush(Qt::NoBrush);
            p.drawRect(cell.adjusted(0.5, 0.5, -0.5, -0.5));
        } else if (session_->cursorShape() == TerminalSession::CursorShape::Bar) {
            p.fillRect(QRectF(cell.left(), cell.top(), 2, cell.height()), rgb(cursor_));
        } else if (session_->cursorShape() == TerminalSession::CursorShape::Underline) {
            p.fillRect(QRectF(cell.left(), cell.bottom() - 2, cell.width(), 2), rgb(cursor_));
        } else {
            p.fillRect(cell, rgb(cursor_));
            const TerminalSession::Line line = session_->line(session_->cursorRow());
            const int column = session_->cursorColumn();
            if (column < int(line.size()) && line[size_t(column)].ch > U' ' && !line[size_t(column)].isWideTail()) {
                p.setFont(font_);
                p.setPen(rgb(background_));
                p.drawText(QPointF(cell.left(), cell.top() + ascent_), QString::fromUcs4(&line[size_t(column)].ch, 1));
            }
        }
    }
}

// ---- Keys ----

bool TerminalView::forTheShell(const QKeyEvent* event) const {
    const Qt::KeyboardModifiers mods = event->modifiers() & ~Qt::KeypadModifier;
    const int key = event->key();
    if (appKeys_.contains(QKeySequence(event->keyCombination()))) return false;
#if defined(Q_OS_MACOS)
    // Command goes to the window (its shortcuts; copy and paste here); Control and Option to
    // the shell.
    if (mods & kCommand) return key == Qt::Key_C || key == Qt::Key_V;
    return true;
#else
    // Ctrl+Shift goes to the window (Ctrl+Shift+C and V copy and paste here), and so do the
    // keys that go from tab to tab.
    if ((mods & Qt::ControlModifier) && (mods & Qt::ShiftModifier)) return key == Qt::Key_C || key == Qt::Key_V;
    if ((mods & Qt::ControlModifier) && (key == Qt::Key_Tab || key == Qt::Key_Backtab || key == Qt::Key_PageUp || key == Qt::Key_PageDown))
        return false;
    return true;
#endif
}

void TerminalView::setAppKeys(const QList<QKeySequence>& keys) {
    appKeys_ = keys;
}

bool TerminalView::event(QEvent* event) {
    if (event->type() == QEvent::ShortcutOverride) {
        auto* key = static_cast<QKeyEvent*>(event);
        if (forTheShell(key)) {
            event->accept();
            return true;
        }
    }
    // Tab and Shift+Tab go to the shell, not to the next widget.
    if (event->type() == QEvent::KeyPress) {
        auto* key = static_cast<QKeyEvent*>(event);
        if (key->key() == Qt::Key_Tab || key->key() == Qt::Key_Backtab) {
            keyPressEvent(key);
            return true;
        }
    }
    return QAbstractScrollArea::event(event);
}

void TerminalView::keyPressEvent(QKeyEvent* event) {
    if (!session_) return;
    const Qt::KeyboardModifiers mods = event->modifiers() & ~Qt::KeypadModifier;
    const int key = event->key();
    // TM-04: Command (Control) alone: a link under the mouse.
    if (key == Qt::Key_Control || key == Qt::Key_Meta) {
        hoverLink(mouseAt_, event->modifiers());
        return;
    }
    // Copy, paste.
#if defined(Q_OS_MACOS)
    const bool copyKeys = (mods & kCommand) && key == Qt::Key_C;
    const bool pasteKeys = (mods & kCommand) && key == Qt::Key_V;
#else
    const bool copyKeys = (mods & Qt::ControlModifier) && (mods & Qt::ShiftModifier) && key == Qt::Key_C;
    const bool pasteKeys = ((mods & Qt::ControlModifier) && (mods & Qt::ShiftModifier) && key == Qt::Key_V) ||
                           (mods == Qt::ShiftModifier && key == Qt::Key_Insert);
#endif
    if (copyKeys) {
        copy();
        return;
    }
    if (pasteKeys) {
        paste();
        return;
    }
    // Shift+Page Up/Down: the scrollback.
    if (mods == Qt::ShiftModifier && (key == Qt::Key_PageUp || key == Qt::Key_PageDown)) {
        QScrollBar* bar = verticalScrollBar();
        bar->setValue(bar->value() + (key == Qt::Key_PageUp ? -1 : 1) * std::max(1, session_->rows() - 1));
        return;
    }
#if defined(Q_OS_MACOS)
    if (mods & kCommand) {
        event->ignore();  // the window's
        return;
    }
#endif
    if (key == Qt::Key_Shift || key == Qt::Key_Control || key == Qt::Key_Meta || key == Qt::Key_Alt || key == Qt::Key_AltGr ||
        key == Qt::Key_CapsLock)
        return;

    int vmods = 0;
    if (mods & Qt::ShiftModifier) vmods |= VTERM_MOD_SHIFT;
    if (mods & kControl) vmods |= VTERM_MOD_CTRL;
#if !defined(Q_OS_MACOS)
    // On macOS Option types characters (@, #, | on many keyboards): it is not Alt there.
    if (mods & Qt::AltModifier) vmods |= VTERM_MOD_ALT;
#else
    const bool option = mods & Qt::AltModifier;
#endif
    scrollToBottom();
    selectionStart_ = selectionEnd_ = {};
    selecting_ = false;

    if (const int special = specialKey(key); special != VTERM_KEY_NONE) {
#if defined(Q_OS_MACOS)
        // Option with an arrow: a word, as Terminal.app does (Esc b, Esc f).
        if (option && (key == Qt::Key_Left || key == Qt::Key_Right)) {
            session_->sendBytes(key == Qt::Key_Left ? QByteArrayLiteral("\x1b" "b") : QByteArrayLiteral("\x1b" "f"));
            return;
        }
        if (option) vmods |= VTERM_MOD_ALT;
#endif
        // Enter, Backspace and Escape as every terminal sends them: Shift and Control make libvterm
        // send CSI u sequences that shells take for text. Tab keeps Shift (Shift+Tab).
        if (special == VTERM_KEY_ENTER || special == VTERM_KEY_BACKSPACE || special == VTERM_KEY_ESCAPE)
            vmods &= ~(VTERM_MOD_SHIFT | VTERM_MOD_CTRL);
        else if (special == VTERM_KEY_TAB)
            vmods &= ~VTERM_MOD_CTRL;
        session_->sendKey(special, vmods);
        return;
    }
#if defined(Q_OS_WIN)
    // TW-01: Windows reports AltGr as Control+Alt: a character the layout types with it (@, #,
    // € on a Spanish keyboard) is that character, not a control code.
    if ((mods & Qt::ControlModifier) && (mods & Qt::AltModifier)) {
        const QString typed = event->text();
        if (!typed.isEmpty() && typed.at(0).isPrint()) {
            session_->sendText(typed);
            return;
        }
    }
#endif
    // Control with a letter or one of @[\]^_ and space: its control code, as a byte (libvterm
    // would send some of them, Ctrl+[ among them, as CSI u sequences shells do not read).
    if (mods & kControl) {
        int byte = -1;
        if (key >= Qt::Key_A && key <= Qt::Key_Z) byte = 1 + (key - Qt::Key_A);
        else if (key == Qt::Key_Space || key == Qt::Key_At || key == Qt::Key_2) byte = 0;
        else if (key == Qt::Key_BracketLeft) byte = 0x1b;
        else if (key == Qt::Key_Backslash) byte = 0x1c;
        else if (key == Qt::Key_BracketRight) byte = 0x1d;
        else if (key == Qt::Key_AsciiCircum || key == Qt::Key_6) byte = 0x1e;
        else if (key == Qt::Key_Underscore || key == Qt::Key_Minus) byte = 0x1f;
        if (byte >= 0) {
            QByteArray bytes;
            if (vmods & VTERM_MOD_ALT) bytes += '\x1b';
            bytes += char(byte);
            session_->sendBytes(bytes);
            return;
        }
    }
    QString text = event->text();
    text.remove(QRegularExpression(QStringLiteral("[\\x00-\\x1f\\x7f]")));
    if (!text.isEmpty()) session_->sendText(text, vmods & VTERM_MOD_ALT);
}

void TerminalView::inputMethodEvent(QInputMethodEvent* event) {
    if (session_ && !event->commitString().isEmpty()) {
        scrollToBottom();
        session_->sendText(event->commitString());
    }
    event->accept();
}

QVariant TerminalView::inputMethodQuery(Qt::InputMethodQuery query) const {
    if (query == Qt::ImCursorRectangle && session_) {
        const QRectF cell(kPadding + session_->cursorColumn() * cellWidth_, kPadding + (session_->cursorRow() + back_) * cellHeight_,
                          cellWidth_, cellHeight_);
        return cell.toRect().translated(viewport()->pos());
    }
    if (query == Qt::ImEnabled) return true;
    if (query == Qt::ImFont) return font_;
    return QAbstractScrollArea::inputMethodQuery(query);
}

// ---- Selection, copying and pasting ----

QString TerminalView::selectedText() const {
    if (!session_ || !hasSelection()) return {};
    const Point from = std::min(selectionStart_, selectionEnd_);
    const Point to = std::max(selectionStart_, selectionEnd_);
    const int scrollback = session_->scrollbackLines();
    return session_->text(from.row - scrollback, from.column, to.row - scrollback, to.column);
}

void TerminalView::selectAll() {
    if (!session_) return;
    selectionStart_ = {0, 0};
    selectionEnd_ = {session_->scrollbackLines() + session_->rows() - 1, session_->columns()};
    viewport()->update();
}

void TerminalView::copy() {
    const QString text = selectedText();
    if (!text.isEmpty()) QGuiApplication::clipboard()->setText(text);
}

void TerminalView::paste() {
    if (!session_) return;
    const QString text = QGuiApplication::clipboard()->text();
    if (text.isEmpty()) return;
    scrollToBottom();
    session_->paste(text);
}

// ---- The mouse ----

int TerminalView::mouseModifiers(Qt::KeyboardModifiers mods) const {
    int m = 0;
    if (mods & Qt::ShiftModifier) m |= VTERM_MOD_SHIFT;
    if (mods & Qt::AltModifier) m |= VTERM_MOD_ALT;
    if (mods & kControl) m |= VTERM_MOD_CTRL;
    return m;
}

bool TerminalView::reportsMouse(const QMouseEvent* event) const {
    // Shift selects even where the program takes the mouse, as other terminals do.
    return session_ && session_->mouseReported() && !(event->modifiers() & Qt::ShiftModifier);
}

void TerminalView::mousePressEvent(QMouseEvent* event) {
    setFocus(Qt::MouseFocusReason);
    if (!session_) return;
    // TM-04: Command-click (Control-click) on a file name or an address opens it.
    if (event->button() == Qt::LeftButton && linkModifier(event->modifiers())) {
        const Point at = pointAt(event->position().toPoint(), true);
        if (const std::optional<Link> link = linkAt(at.row, at.column)) {
            openLink(*link);
            return;
        }
    }
    if (reportsMouse(event)) {
        const Point at = pointAt(event->position().toPoint(), true);
        const int button = event->button() == Qt::LeftButton ? 1 : event->button() == Qt::MiddleButton ? 2 : event->button() == Qt::RightButton ? 3 : 0;
        if (button) {
            session_->mouseMove(at.row - topRow(), std::min(at.column, session_->columns() - 1), mouseModifiers(event->modifiers()));
            session_->mouseButton(button, true, mouseModifiers(event->modifiers()));
            mouseSent_ = true;
        }
        return;
    }
    if (event->button() == Qt::RightButton) {
        // Not exec(): its loop would run with the view, which goes if the shell ends meanwhile.
        auto* menu = new QMenu(this);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        QAction* copyAction = menu->addAction(tr("Copy"), this, &TerminalView::copy);
        copyAction->setEnabled(hasSelection());
        menu->addAction(tr("Paste"), this, &TerminalView::paste);
        menu->addSeparator();
        menu->addAction(tr("Select All"), this, &TerminalView::selectAll);
        menu->addAction(tr("Find…"), this, &TerminalView::showFind);
        if (menuExtras_) {
            menu->addSeparator();
            menuExtras_(menu);
        }
        menu->popup(event->globalPosition().toPoint());
        return;
    }
    if (event->button() == Qt::MiddleButton) {
        // X11 and Wayland: the primary selection.
        const QString text = QGuiApplication::clipboard()->text(QClipboard::Selection);
        if (!text.isEmpty()) session_->paste(text);
        return;
    }
    if (event->button() != Qt::LeftButton) return;
    const Point at = pointAt(event->position().toPoint());
    if (event->modifiers() & Qt::ShiftModifier && hasSelection()) {
        selectionEnd_ = at;
    } else {
        selectionStart_ = selectionEnd_ = at;
    }
    selecting_ = true;
    viewport()->update();
}

void TerminalView::mouseMoveEvent(QMouseEvent* event) {
    if (!session_) return;
    mouseAt_ = event->position().toPoint();
    // Only moving (the viewport tracks the mouse for the links): what it always did, nothing.
    if (event->buttons() == Qt::NoButton && !mouseSent_) {
        hoverLink(mouseAt_, event->modifiers());
        return;
    }
    if (mouseSent_ || (reportsMouse(event) && session_->mouseMode() >= 3)) {
        const Point at = pointAt(event->position().toPoint(), true);
        session_->mouseMove(at.row - topRow(), std::min(at.column, session_->columns() - 1), mouseModifiers(event->modifiers()));
        return;
    }
    if (!selecting_) return;
    // Past the top or the bottom: the scrollback moves.
    const int y = int(event->position().y());
    if (y < 0) verticalScrollBar()->setValue(verticalScrollBar()->value() - 1);
    else if (y > viewport()->height()) verticalScrollBar()->setValue(verticalScrollBar()->value() + 1);
    selectionEnd_ = pointAt(event->position().toPoint());
    viewport()->update();
}

void TerminalView::mouseReleaseEvent(QMouseEvent* event) {
    if (!session_) return;
    if (mouseSent_) {
        const int button = event->button() == Qt::LeftButton ? 1 : event->button() == Qt::MiddleButton ? 2 : event->button() == Qt::RightButton ? 3 : 0;
        if (button) session_->mouseButton(button, false, mouseModifiers(event->modifiers()));
        mouseSent_ = event->buttons() != Qt::NoButton;
        return;
    }
    if (!selecting_) return;
    selecting_ = false;
    if (selectionStart_ == selectionEnd_) {
        viewport()->update();
        return;
    }
    if (QGuiApplication::clipboard()->supportsSelection()) QGuiApplication::clipboard()->setText(selectedText(), QClipboard::Selection);
}

void TerminalView::mouseDoubleClickEvent(QMouseEvent* event) {
    if (!session_ || reportsMouse(event) || event->button() != Qt::LeftButton) {
        mousePressEvent(event);
        return;
    }
    // A word: what is not a blank around the click.
    const Point at = pointAt(event->position().toPoint());
    const TerminalSession::Line line = session_->line(at.row - session_->scrollbackLines());
    auto word = [&](int c) {
        if (c < 0 || c >= int(line.size())) return false;
        const char32_t ch = line[size_t(c)].ch;
        return ch != 0 && ch != U' ' && ch != U'\t';
    };
    int from = std::min(at.column, int(line.size()) - 1);
    if (!word(from)) return;
    int to = from;
    while (word(from - 1)) --from;
    while (word(to + 1)) ++to;
    selectionStart_ = {at.row, from};
    selectionEnd_ = {at.row, to + 1};
    selecting_ = false;
    viewport()->update();
    if (QGuiApplication::clipboard()->supportsSelection()) QGuiApplication::clipboard()->setText(selectedText(), QClipboard::Selection);
}

void TerminalView::wheelEvent(QWheelEvent* event) {
    if (!session_) return;
    event->accept();
    // Lines: a trackpad's pixels, or three a notch.
    double lines = 0;
    if (!event->pixelDelta().isNull()) lines = -event->pixelDelta().y() / cellHeight_;
    else lines = -event->angleDelta().y() / 120.0 * QApplication::wheelScrollLines();
    wheelRest_ += lines;
    const int whole = int(wheelRest_);
    wheelRest_ -= whole;
    if (whole == 0) return;
    if (session_->mouseReported() && !(event->modifiers() & Qt::ShiftModifier)) {
        // To the program, as buttons 4 and 5.
        const Point at = pointAt(event->position().toPoint(), true);
        session_->mouseMove(at.row - topRow(), at.column, 0);
        // Presses only: xterm sends no release for the wheel.
        for (int i = 0; i < std::abs(whole); ++i) session_->mouseButton(whole < 0 ? 4 : 5, true, 0);
        return;
    }
    if (session_->altScreen()) {
        // A full-screen program without the mouse (less, man): its arrows.
        for (int i = 0; i < std::abs(whole); ++i) session_->sendKey(whole < 0 ? VTERM_KEY_UP : VTERM_KEY_DOWN, 0);
        return;
    }
    verticalScrollBar()->setValue(verticalScrollBar()->value() + whole);
}

void TerminalView::focusInEvent(QFocusEvent* event) {
    QAbstractScrollArea::focusInEvent(event);
    if (session_) session_->focusChanged(true);
    viewport()->update();
}

void TerminalView::focusOutEvent(QFocusEvent* event) {
    QAbstractScrollArea::focusOutEvent(event);
    if (session_) session_->focusChanged(false);
    viewport()->update();
}

// ---- Find (TM-04) ----

namespace {

// A line's text, and the column of each of its UTF-16 units (a wide character's two cells are one
// character; an empty cell, a space). The last entry is the line's width, for a match's end.
QString lineText(const TerminalSession::Line& line, std::vector<int>& columns) {
    QString text;
    columns.clear();
    for (int c = 0; c < int(line.size()); ++c) {
        const TerminalSession::Cell& cell = line[size_t(c)];
        if (cell.isWideTail()) continue;
        const char32_t ch = cell.ch == 0 ? U' ' : cell.ch;
        const QString unit = QString::fromUcs4(&ch, 1);
        text += unit;
        for (qsizetype i = 0; i < unit.size(); ++i) columns.push_back(c);
    }
    columns.push_back(int(line.size()));
    return text;
}

}  // namespace

void TerminalView::buildFindBar() {
    if (findBar_) return;
    auto* bar = new QFrame(this);
    bar->setObjectName(QStringLiteral("terminalFindBar"));
    bar->setFrameShape(QFrame::StyledPanel);
    bar->setAutoFillBackground(true);
    bar->setCursor(Qt::ArrowCursor);
    auto* layout = new QHBoxLayout(bar);
    layout->setContentsMargins(4, 3, 4, 3);
    layout->setSpacing(2);
    findField_ = new QLineEdit(bar);
    findField_->setObjectName(QStringLiteral("terminalFindField"));
    findField_->setPlaceholderText(tr("Find"));
    findField_->setMinimumWidth(160);
    findField_->setClearButtonEnabled(true);
    findCount_ = new QLabel(bar);
    findCount_->setMinimumWidth(QFontMetrics(findCount_->font()).horizontalAdvance(tr("No results")) + 8);
    auto button = [bar](const QString& text, const QString& tip, bool checkable) {
        auto* b = new QToolButton(bar);
        b->setText(text);
        b->setToolTip(tip);
        b->setCheckable(checkable);
        b->setAutoRaise(true);
        b->setFocusPolicy(Qt::NoFocus);
        return b;
    };
    matchCase_ = button(QStringLiteral("Aa"), tr("Match Case"), true);
    regex_ = button(QStringLiteral(".*"), tr("Regular Expression"), true);
    QToolButton* up = button(QStringLiteral("↑"), tr("Previous Match, Older (Enter)"), false);
    QToolButton* down = button(QStringLiteral("↓"), tr("Next Match, Newer (Shift+Enter)"), false);
    QToolButton* close = button(QStringLiteral("✕"), tr("Close (Escape)"), false);
    layout->addWidget(findField_, 1);
    layout->addWidget(findCount_);
    for (QToolButton* b : {matchCase_, regex_, up, down, close}) layout->addWidget(b);
    findTimer_ = new QTimer(this);
    findTimer_->setSingleShot(true);
    findTimer_->setInterval(250);
    connect(findTimer_, &QTimer::timeout, this, [this] { updateMatches(true); });
    connect(findField_, &QLineEdit::textChanged, this, [this] {
        updateMatches(false);
        showMatch();
    });
    for (QToolButton* b : {matchCase_, regex_})
        connect(b, &QToolButton::toggled, this, [this] {
            updateMatches(false);
            showMatch();
        });
    connect(up, &QToolButton::clicked, this, [this] { findNext(true); });
    connect(down, &QToolButton::clicked, this, [this] { findNext(false); });
    connect(close, &QToolButton::clicked, this, &TerminalView::hideFind);
    findField_->installEventFilter(this);
    findBar_ = bar;
    bar->hide();
}

void TerminalView::placeFindBar() {
    if (!findBar_ || !findBar_->isVisible()) return;
    const QSize hint = findBar_->sizeHint();
    const QRect area = viewport()->geometry();
    const int width = std::min(hint.width() + 80, area.width() - 8);
    findBar_->setGeometry(area.right() - width - 4, area.top() + 4, width, hint.height());
    findBar_->raise();
}

void TerminalView::showFind() {
    buildFindBar();
    // One line selected: that is what to find.
    if (hasSelection() && selectionStart_.row == selectionEnd_.row) {
        const QString selected = selectedText();
        if (!selected.trimmed().isEmpty()) {
            const QSignalBlocker block(findField_);
            findField_->setText(selected);
        }
    }
    findBar_->show();
    placeFindBar();
    findField_->setFocus(Qt::ShortcutFocusReason);
    findField_->selectAll();
    updateMatches(true);
    if (current_ < 0) showMatch();
    viewport()->update();
}

void TerminalView::hideFind() {
    if (!findBar_) return;
    findBar_->hide();
    if (findTimer_) findTimer_->stop();
    matches_.clear();
    current_ = -1;
    setFocus(Qt::OtherFocusReason);
    viewport()->update();
}

bool TerminalView::findVisible() const {
    return findBar_ && findBar_->isVisible();
}

QString TerminalView::findText() const {
    return findField_ ? findField_->text() : QString();
}

void TerminalView::updateMatches(bool keepPlace) {
    const Match was = current_ >= 0 && current_ < int(matches_.size()) ? matches_[size_t(current_)] : Match{-1, 0, 0};
    matches_.clear();
    current_ = -1;
    badPattern_ = false;
    const QString text = findText();
    if (!session_ || text.isEmpty()) {
        updateFindCount();
        viewport()->update();
        return;
    }
    QRegularExpression pattern(regex_->isChecked() ? text : QRegularExpression::escape(text),
                               matchCase_->isChecked() ? QRegularExpression::NoPatternOption : QRegularExpression::CaseInsensitiveOption);
    if (!pattern.isValid()) {
        badPattern_ = true;
        updateFindCount();
        viewport()->update();
        return;
    }
    const int scrollback = session_->scrollbackLines();
    const int total = scrollback + session_->rows();
    std::vector<int> columns;
    for (int row = 0; row < total; ++row) {
        const QString line = lineText(session_->line(row - scrollback), columns);
        for (auto it = pattern.globalMatch(line); it.hasNext();) {
            const QRegularExpressionMatch m = it.next();
            if (m.capturedLength() == 0) continue;
            matches_.push_back({row, columns[size_t(m.capturedStart())], columns[size_t(m.capturedEnd())]});
        }
    }
    if (keepPlace && was.row >= 0) {
        // The same match, else the first one after where it was.
        auto at = std::lower_bound(matches_.begin(), matches_.end(), was, [](const Match& a, const Match& b) {
            return std::pair(a.row, a.column) < std::pair(b.row, b.column);
        });
        if (at != matches_.end()) current_ = int(at - matches_.begin());
        else if (!matches_.empty()) current_ = int(matches_.size()) - 1;
    }
    updateFindCount();
    viewport()->update();
}

void TerminalView::showMatch() {
    // Without a current one, the newest.
    if (current_ < 0 && !matches_.empty()) current_ = int(matches_.size()) - 1;
    updateFindCount();
    if (current_ < 0 || !session_) {
        viewport()->update();
        return;
    }
    const Match& m = matches_[size_t(current_)];
    selectionStart_ = {m.row, m.column};
    selectionEnd_ = {m.row, m.end};
    selecting_ = false;
    // In view: in the middle, if it was not.
    const int rows = session_->rows();
    const int scrollback = session_->scrollbackLines();
    if (m.row < topRow() || m.row >= topRow() + rows) {
        back_ = std::clamp(scrollback - (m.row - rows / 2), 0, scrollback);
        updateScrollBar();
    }
    viewport()->update();
}

bool TerminalView::findNext(bool up) {
    if (!findVisible()) showFind();
    if (matches_.empty()) updateMatches(true);
    if (matches_.empty()) {
        updateFindCount();
        return false;
    }
    const int n = int(matches_.size());
    if (current_ < 0) current_ = up ? n - 1 : 0;
    else current_ = (current_ + (up ? n - 1 : 1)) % n;
    showMatch();
    return true;
}

void TerminalView::updateFindCount() {
    if (!findCount_) return;
    if (badPattern_) findCount_->setText(tr("Not valid"));
    else if (findText().isEmpty()) findCount_->clear();
    else if (matches_.empty()) findCount_->setText(tr("No results"));
    else if (current_ < 0) findCount_->setText(tr("%n match(es)", nullptr, int(matches_.size())));
    else findCount_->setText(tr("%1 of %2").arg(current_ + 1).arg(matches_.size()));
}

bool TerminalView::eventFilter(QObject* watched, QEvent* event) {
    if (watched == findField_ && event->type() == QEvent::KeyPress) {
        auto* key = static_cast<QKeyEvent*>(event);
        if (key->key() == Qt::Key_Escape) {
            hideFind();
            return true;
        }
        if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
            findNext(!(key->modifiers() & Qt::ShiftModifier));
            return true;
        }
    }
    return QAbstractScrollArea::eventFilter(watched, event);
}

// ---- Links (TM-04) ----

bool TerminalView::linkModifier(Qt::KeyboardModifiers modifiers) {
#if defined(Q_OS_MACOS)
    return modifiers & kCommand;
#else
    return modifiers & Qt::ControlModifier;
#endif
}

std::optional<TerminalView::Link> TerminalView::linkAt(int row, int column) const {
    if (!session_) return std::nullopt;
    const int scrollback = session_->scrollbackLines();
    if (row < 0 || row >= scrollback + session_->rows()) return std::nullopt;
    std::vector<int> columns;
    const QString text = lineText(session_->line(row - scrollback), columns);
    // The character at the column (the first of a wide one's two cells).
    qsizetype at = -1;
    for (qsizetype i = 0; i + 1 < qsizetype(columns.size()); ++i)
        if (columns[size_t(i)] <= column) at = i;
    if (at < 0 || at >= text.size() || text[at].isSpace()) return std::nullopt;
    auto columnOf = [&columns](qsizetype index) { return columns[size_t(index)]; };

    // A web address.
    static const QRegularExpression url(QStringLiteral(R"((?:https?|file)://[^\s<>"'`]+)"));
    for (auto it = url.globalMatch(text); it.hasNext();) {
        const QRegularExpressionMatch m = it.next();
        qsizetype end = m.capturedEnd();
        // Not the punctuation after it, nor a closing bracket it did not open.
        while (end > m.capturedStart() && QStringLiteral(".,;:!?'\")]}>").contains(text[end - 1])) {
            const QChar c = text[end - 1];
            const QString inside = text.mid(m.capturedStart(), end - m.capturedStart());
            if (c == u')' && inside.count(u'(') >= inside.count(u')')) break;
            --end;
        }
        if (at >= m.capturedStart() && at < end)
            return Link{row, columnOf(m.capturedStart()), columnOf(end), {}, 0, 0, text.mid(m.capturedStart(), end - m.capturedStart())};
    }

    // A file name: what is around the click up to a blank, a quote or a bracket.
    static const QString stops = QStringLiteral("\"'`<>()[]{},;|");
    qsizetype start = at;
    while (start > 0 && !text[start - 1].isSpace() && !stops.contains(text[start - 1])) --start;
    qsizetype end = at;
    while (end < text.size() && !text[end].isSpace() && !stops.contains(text[end])) ++end;
    if (start >= end) return std::nullopt;
    QString word = text.mid(start, end - start);
    // Its line and column: "name:12:5", "name:12", with a colon or a full stop after them.
    static const QRegularExpression suffix(QStringLiteral(R"(^(.+?)(?::(\d+)(?::(\d+))?)?[:.]?$)"));
    const QRegularExpressionMatch parts = suffix.match(word);
    if (!parts.hasMatch()) return std::nullopt;
    QString name = parts.captured(1);
    int line = parts.captured(2).toInt();
    int lineColumn = parts.captured(3).toInt();
    // "name(12,5)" (MSVC, C#), and Python's 'File "name", line 12'.
    if (line == 0) {
        static const QRegularExpression msvc(QStringLiteral(R"(^\((\d+)(?:,(\d+))?\))"));
        static const QRegularExpression python(QStringLiteral(R"(^", line (\d+))"));
        const QString after = text.mid(end);
        if (const QRegularExpressionMatch m = msvc.match(after); m.hasMatch()) {
            line = m.captured(1).toInt();
            lineColumn = m.captured(2).toInt();
        } else if (const QRegularExpressionMatch p = python.match(after); p.hasMatch()) {
            line = p.captured(1).toInt();
        }
    }
    // Where it is: from the home folder, from where the shell is, or git's a/ and b/ of a diff.
    QStringList candidates;
    if (name.startsWith(QLatin1String("~/"))) {
        candidates << QDir::homePath() + name.mid(1);
    } else if (QDir::isAbsolutePath(name)) {
        candidates << name;
    } else {
        const QDir here(session_->currentDirectory());
        candidates << here.absoluteFilePath(name);
        if (name.startsWith(QLatin1String("a/")) || name.startsWith(QLatin1String("b/"))) candidates << here.absoluteFilePath(name.mid(2));
    }
    for (const QString& candidate : std::as_const(candidates)) {
        const QFileInfo info(candidate);
        if (!info.isFile()) continue;
        return Link{row, columnOf(start), columnOf(end), QDir::cleanPath(info.absoluteFilePath()), line, lineColumn, {}};
    }
    return std::nullopt;
}

void TerminalView::openLink(const Link& link) {
    if (!link.url.isEmpty()) QDesktopServices::openUrl(QUrl(link.url));
    else emit openFile(link.path, link.line, link.lineColumn);
}

void TerminalView::hoverLink(const QPoint& at, Qt::KeyboardModifiers modifiers) {
    std::optional<Link> link;
    if (linkModifier(modifiers) && viewport()->rect().contains(at)) {
        const Point cell = pointAt(at, true);
        link = linkAt(cell.row, cell.column);
    }
    const bool changed = link.has_value() != hovered_.has_value() ||
                         (link && (link->row != hovered_->row || link->column != hovered_->column || link->end != hovered_->end));
    hovered_ = link;
    if (!changed) return;
    viewport()->setCursor(hovered_ ? Qt::PointingHandCursor : Qt::IBeamCursor);
    viewport()->update();
}

void TerminalView::keyReleaseEvent(QKeyEvent* event) {
    // The modifier let go (or pressed, as keyPressEvent passes the modifier keys by): the link.
    hoverLink(mouseAt_, event->modifiers());
    QAbstractScrollArea::keyReleaseEvent(event);
}

void TerminalView::leaveEvent(QEvent* event) {
    mouseAt_ = {-1, -1};
    hoverLink(mouseAt_, Qt::NoModifier);
    QAbstractScrollArea::leaveEvent(event);
}

}  // namespace plumacode

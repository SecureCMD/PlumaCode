// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "terminal/TerminalView.h"

#include <QApplication>
#include <QClipboard>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QRegularExpression>
#include <QScrollBar>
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

std::array<quint32, 16> TerminalView::ansiColours(bool dark) {
    if (dark)
        return {0x000000, 0xCD3131, 0x0DBC79, 0xE5E510, 0x2472C8, 0xBC3FBC, 0x11A8CD, 0xE5E5E5,
                0x666666, 0xF14C4C, 0x23D18B, 0xF5F543, 0x3B8EEA, 0xD670D6, 0x29B8DB, 0xE5E5E5};
    return {0x000000, 0xCD3131, 0x00BC00, 0x949800, 0x0451A5, 0xBC05BC, 0x0598BC, 0x555555,
            0x666666, 0xCD3131, 0x14CE14, 0xB5BA00, 0x0451A5, 0xBC05BC, 0x0598BC, 0xA5A5A5};
}

TerminalView::TerminalView(TerminalSession* session, QWidget* parent) : QAbstractScrollArea(parent), session_(session) {
    setFrameShape(QFrame::NoFrame);
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_InputMethodEnabled);
    viewport()->setAttribute(Qt::WA_OpaquePaintEvent);
    viewport()->setCursor(Qt::IBeamCursor);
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
    foreground_ = theme.editor.foreground;
    background_ = theme.editor.background;
    cursor_ = theme.editor.caret;
    selection_ = theme.editor.selection;
    if (session_) session_->setColours(foreground_, background_, ansiColours(theme.dark));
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
}

void TerminalView::linesScrolledBack(int lines) {
    // Looking back: the same text stays in view.
    if (back_ > 0) back_ += lines;
    // At the scrollback's limit the oldest lines go: what is selected moves up with the text.
    if (session_ && session_->scrollbackLines() >= TerminalSession::kScrollback && hasSelection()) {
        selectionStart_.row -= lines;
        selectionEnd_.row -= lines;
    }
    updateScrollBar();
}

void TerminalView::resizeEvent(QResizeEvent* event) {
    QAbstractScrollArea::resizeEvent(event);
    relayout();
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

    for (int vr = 0; vr < rows; ++vr) {
        const int row = top + vr;
        const TerminalSession::Line line = session_->line(row - scrollback);
        const double y = kPadding + vr * cellHeight_;
        const int count = int(line.size());
        // Backgrounds, then the text over them.
        auto colours = [&](int c, quint32* fg, quint32* bg) {
            const TerminalSession::Cell& cell = line[size_t(c)];
            quint32 f = (cell.flags & TerminalSession::DefaultFg) ? foreground_ : cell.fg;
            quint32 b = (cell.flags & TerminalSession::DefaultBg) ? background_ : cell.bg;
            if (cell.flags & TerminalSession::Reverse) std::swap(f, b);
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

}  // namespace plumacode

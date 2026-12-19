// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "terminal/TerminalSession.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QProcessEnvironment>

#include <algorithm>

#include <vterm.h>

#include "core/ProcessEnvironment.h"
#include "fs/Paths.h"
#include "remote/RemotePath.h"
#include "terminal/Pty.h"
#include "terminal/RemotePty.h"

namespace plumacode {

struct TerminalCallbacks {
    static TerminalSession* self(void* user) { return static_cast<TerminalSession*>(user); }

    static TerminalSession::Cell convert(const TerminalSession* s, const VTermScreenCell& in) {
        TerminalSession::Cell c;
        c.ch = in.chars[0] == uint32_t(-1) ? char32_t(0xFFFFFFFF) : char32_t(in.chars[0]);
        quint16 f = 0;
        if (in.attrs.bold) f |= TerminalSession::Bold;
        if (in.attrs.italic) f |= TerminalSession::Italic;
        if (in.attrs.underline) f |= TerminalSession::Underline;
        if (in.attrs.reverse) f |= TerminalSession::Reverse;
        if (in.attrs.strike) f |= TerminalSession::Strike;
        if (in.attrs.conceal) f |= TerminalSession::Conceal;
        if (in.width > 1) f |= TerminalSession::Wide;
        VTermColor fg = in.fg;
        VTermColor bg = in.bg;
        if (VTERM_COLOR_IS_DEFAULT_FG(&fg)) {
            f |= TerminalSession::DefaultFg;
        } else {
            vterm_screen_convert_color_to_rgb(s->screen_, &fg);
            c.fg = (quint32(fg.rgb.red) << 16) | (quint32(fg.rgb.green) << 8) | fg.rgb.blue;
        }
        if (VTERM_COLOR_IS_DEFAULT_BG(&bg)) {
            f |= TerminalSession::DefaultBg;
        } else {
            vterm_screen_convert_color_to_rgb(s->screen_, &bg);
            c.bg = (quint32(bg.rgb.red) << 16) | (quint32(bg.rgb.green) << 8) | bg.rgb.blue;
        }
        c.flags = f;
        return c;
    }

    static VTermScreenCell back(const TerminalSession::Cell& in) {
        VTermScreenCell c{};
        c.chars[0] = in.isWideTail() ? uint32_t(-1) : uint32_t(in.ch);
        c.width = (in.flags & TerminalSession::Wide) ? 2 : 1;
        c.attrs.bold = (in.flags & TerminalSession::Bold) ? 1 : 0;
        c.attrs.italic = (in.flags & TerminalSession::Italic) ? 1 : 0;
        c.attrs.underline = (in.flags & TerminalSession::Underline) ? 1 : 0;
        c.attrs.reverse = (in.flags & TerminalSession::Reverse) ? 1 : 0;
        c.attrs.strike = (in.flags & TerminalSession::Strike) ? 1 : 0;
        c.attrs.conceal = (in.flags & TerminalSession::Conceal) ? 1 : 0;
        if (in.flags & TerminalSession::DefaultFg) {
            c.fg.type = VTERM_COLOR_DEFAULT_FG;
        } else {
            vterm_color_rgb(&c.fg, uint8_t(in.fg >> 16), uint8_t(in.fg >> 8), uint8_t(in.fg));
        }
        if (in.flags & TerminalSession::DefaultBg) {
            c.bg.type = VTERM_COLOR_DEFAULT_BG;
        } else {
            vterm_color_rgb(&c.bg, uint8_t(in.bg >> 16), uint8_t(in.bg >> 8), uint8_t(in.bg));
        }
        return c;
    }

    static int damage(VTermRect, void*) { return 1; }

    static int moveCursor(VTermPos pos, VTermPos, int visible, void* user) {
        TerminalSession* s = self(user);
        s->cursorRow_ = pos.row;
        s->cursorColumn_ = pos.col;
        s->cursorVisible_ = visible != 0;
        return 1;
    }

    static int termProp(VTermProp prop, VTermValue* value, void* user) {
        TerminalSession* s = self(user);
        switch (prop) {
        case VTERM_PROP_CURSORVISIBLE:
            s->cursorVisible_ = value->boolean != 0;
            break;
        case VTERM_PROP_CURSORSHAPE:
            s->cursorShape_ = value->number == VTERM_PROP_CURSORSHAPE_UNDERLINE  ? TerminalSession::CursorShape::Underline
                              : value->number == VTERM_PROP_CURSORSHAPE_BAR_LEFT ? TerminalSession::CursorShape::Bar
                                                                                 : TerminalSession::CursorShape::Block;
            break;
        case VTERM_PROP_ALTSCREEN:
            s->altScreen_ = value->boolean != 0;
            break;
        case VTERM_PROP_MOUSE:
            s->mouseMode_ = value->number;
            break;
        case VTERM_PROP_TITLE: {
            const VTermStringFragment& f = value->string;
            if (f.initial) s->titleBuffer_.clear();
            s->titleBuffer_ += QString::fromUtf8(f.str, qsizetype(f.len));
            if (f.final) {
                const QString title = s->titleBuffer_.left(200);
                s->titleBuffer_.clear();
                if (title != s->title_) {
                    s->title_ = title;
                    emit s->titleChanged();
                }
            }
            break;
        }
        default:
            break;
        }
        return 1;
    }

    static int bell(void* user) {
        emit self(user)->bell();
        return 1;
    }

    static int pushLine(int cols, const VTermScreenCell* cells, void* user) {
        TerminalSession* s = self(user);
        int length = cols;
        // The blanks at its end are not kept.
        while (length > 0 && (cells[length - 1].chars[0] == 0 || cells[length - 1].chars[0] == ' ') &&
               VTERM_COLOR_IS_DEFAULT_BG(&cells[length - 1].bg) && !cells[length - 1].attrs.reverse)
            --length;
        TerminalSession::Line line;
        line.reserve(size_t(length));
        for (int i = 0; i < length; ++i) line.push_back(convert(s, cells[i]));
        s->scrollback_.push_back(std::move(line));
        if (int(s->scrollback_.size()) > TerminalSession::kScrollback) s->scrollback_.pop_front();
        ++s->pushedLines_;
        return 1;
    }

    static int popLine(int cols, VTermScreenCell* cells, void* user) {
        TerminalSession* s = self(user);
        if (s->scrollback_.empty()) return 0;
        const TerminalSession::Line line = std::move(s->scrollback_.back());
        s->scrollback_.pop_back();
        ++s->poppedLines_;
        TerminalSession::Cell blank;
        blank.flags = TerminalSession::DefaultFg | TerminalSession::DefaultBg;
        for (int i = 0; i < cols; ++i) cells[i] = back(i < int(line.size()) ? line[size_t(i)] : blank);
        return 1;
    }

    static int clearScrollback(void* user) {
        self(user)->scrollback_.clear();
        return 1;
    }

    static void output(const char* bytes, size_t length, void* user) {
        TerminalSession* s = self(user);
        if (s->pty_) s->pty_->write(QByteArray(bytes, qsizetype(length)));
    }

    static const VTermScreenCallbacks* screen() {
        static const VTermScreenCallbacks callbacks = {
            &TerminalCallbacks::damage,
            nullptr,  // moverect: the damage covers it
            &TerminalCallbacks::moveCursor,
            &TerminalCallbacks::termProp,
            &TerminalCallbacks::bell,
            nullptr,  // resize
            &TerminalCallbacks::pushLine,
            &TerminalCallbacks::popLine,
            &TerminalCallbacks::clearScrollback,
        };
        return &callbacks;
    }
};

TerminalSession::TerminalSession(QObject* parent) : QObject(parent) {
    vt_ = vterm_new(rows_, columns_);
    vterm_set_utf8(vt_, 1);
    vterm_output_set_callback(vt_, &TerminalCallbacks::output, this);
    screen_ = vterm_obtain_screen(vt_);
    vterm_screen_set_callbacks(screen_, TerminalCallbacks::screen(), this);
    vterm_screen_set_damage_merge(screen_, VTERM_DAMAGE_SCROLL);
    vterm_screen_enable_altscreen(screen_, 1);
    vterm_screen_enable_reflow(screen_, true);
    vterm_screen_reset(screen_, 1);
}

TerminalSession::~TerminalSession() {
    delete pty_;  // hangs the shell up
    pty_ = nullptr;
    vterm_free(vt_);
}

bool TerminalSession::start(const QString& directory, QString* error) {
    // TM-05: a folder on a server: the shell there, through its agent.
    if (paths::isRemote(directory)) {
        const QStringList env = {QStringLiteral("TERM=xterm-256color"), QStringLiteral("COLORTERM=truecolor"),
                                 QStringLiteral("TERM_PROGRAM=PlumaCode"),
                                 QStringLiteral("TERM_PROGRAM_VERSION=") + QCoreApplication::applicationVersion()};
        directory_ = directory;
        const auto where = remote::parse(paths::absolute(directory));
        shellName_ = where ? where->destination : QStringLiteral("ssh");
        auto* pty = new RemotePty(this);
        pty_ = pty;
        connect(pty, &PtyBase::output, this, &TerminalSession::feed);
        connect(pty, &PtyBase::finished, this, &TerminalSession::finished);
        if (!pty->start(directory, env, rows_, columns_, error)) {
            delete pty_;
            pty_ = nullptr;
            return false;
        }
        return true;
    }
    const QString shell = Pty::userShell();
    return startProgram(shell, Pty::shellArguments(shell), directory, error);
}

bool TerminalSession::startProgram(const QString& program, const QStringList& arguments, const QString& directory, QString* error) {
    QProcessEnvironment env = plumacode::systemEnvironment();
    env.insert(QStringLiteral("TERM"), QStringLiteral("xterm-256color"));
    env.insert(QStringLiteral("COLORTERM"), QStringLiteral("truecolor"));
    env.insert(QStringLiteral("TERM_PROGRAM"), QStringLiteral("PlumaCode"));
    env.insert(QStringLiteral("TERM_PROGRAM_VERSION"), QCoreApplication::applicationVersion());
    // Started from the Dock or a desktop menu, there may be no language: UTF-8 then.
    if (!env.contains(QStringLiteral("LANG")) && !env.contains(QStringLiteral("LC_ALL")) && !env.contains(QStringLiteral("LC_CTYPE")))
        env.insert(QStringLiteral("LANG"), QStringLiteral("en_US.UTF-8"));
    // Variables of the app's own that a shell should not inherit.
    for (const QString& name : {QStringLiteral("PLUMACODE_ASKPASS_SOCKET"), QStringLiteral("PLUMACODE_ASKPASS_TOKEN"),
                                QStringLiteral("PLUMACODE_ASKPASS_DESTINATION")})
        env.remove(name);
    directory_ = QFileInfo(directory).isDir() ? directory : QDir::homePath();
    env.insert(QStringLiteral("PWD"), directory_);
    shellName_ = QFileInfo(program).fileName();
    auto* pty = new Pty(this);
    pty_ = pty;
    connect(pty, &PtyBase::output, this, &TerminalSession::feed);
    connect(pty, &PtyBase::finished, this, &TerminalSession::finished);
    if (!pty->start(program, arguments, directory_, env.toStringList(), rows_, columns_, error)) {
        delete pty_;
        pty_ = nullptr;
        return false;
    }
    return true;
}

bool TerminalSession::isRunning() const {
    return pty_ && pty_->isRunning();
}

QString TerminalSession::foregroundProgram() const {
    return pty_ ? pty_->foregroundProgram() : QString();
}

QString TerminalSession::currentDirectory() const {
    const QString now = pty_ ? pty_->currentDirectory() : QString();
    return now.isEmpty() ? directory_ : now;
}

bool TerminalSession::busy() const {
    return pty_ && pty_->othersInFront();
}

QString TerminalSession::title() const {
    return title_.isEmpty() ? shellName_ : title_;
}

void TerminalSession::feed(const QByteArray& bytes) {
    pushedLines_ = 0;
    vterm_input_write(vt_, bytes.constData(), size_t(bytes.size()));
    vterm_screen_flush_damage(screen_);
    if (pushedLines_ > 0) emit scrolledBack(pushedLines_);
    emit changed();
}

void TerminalSession::resize(int rows, int columns) {
    rows = std::clamp(rows, 1, 1000);
    columns = std::clamp(columns, 2, 1000);
    if (rows == rows_ && columns == columns_) return;
    rows_ = rows;
    columns_ = columns;
    pushedLines_ = 0;
    poppedLines_ = 0;
    vterm_set_size(vt_, rows, columns);
    vterm_screen_flush_damage(screen_);
    if (pty_) pty_->resize(rows, columns);
    // Reflowed: lines went into the scrollback or came back from it.
    if (pushedLines_ != poppedLines_) emit scrolledBack(pushedLines_ - poppedLines_);
    emit changed();
}

void TerminalSession::setColours(quint32 foreground, quint32 background, const std::array<quint32, 16>& ansi) {
    VTermState* state = vterm_obtain_state(vt_);
    auto colour = [](quint32 rgb) {
        VTermColor c;
        vterm_color_rgb(&c, uint8_t(rgb >> 16), uint8_t(rgb >> 8), uint8_t(rgb));
        return c;
    };
    VTermColor fg = colour(foreground);
    VTermColor bg = colour(background);
    vterm_state_set_default_colors(state, &fg, &bg);
    for (int i = 0; i < 16; ++i) {
        VTermColor c = colour(ansi[size_t(i)]);
        vterm_state_set_palette_color(state, i, &c);
    }
    emit changed();
}

TerminalSession::Line TerminalSession::line(int row) const {
    if (row < 0) {
        const int at = int(scrollback_.size()) + row;
        return at >= 0 ? scrollback_[size_t(at)] : Line();
    }
    Line line;
    if (row >= rows_) return line;
    line.reserve(size_t(columns_));
    for (int c = 0; c < columns_; ++c) {
        VTermScreenCell cell;
        vterm_screen_get_cell(screen_, VTermPos{row, c}, &cell);
        line.push_back(TerminalCallbacks::convert(this, cell));
    }
    return line;
}

QString TerminalSession::text(int from, int fromColumn, int to, int toColumn) const {
    QStringList lines;
    for (int row = from; row <= to; ++row) {
        const Line cells = line(row);
        const int begin = row == from ? fromColumn : 0;
        const int end = row == to ? std::min(toColumn, int(cells.size())) : int(cells.size());
        QString text;
        for (int c = std::max(0, begin); c < end; ++c) {
            const Cell& cell = cells[size_t(c)];
            if (cell.isWideTail()) continue;
            if (cell.ch == 0) text += u' ';
            else text += QString::fromUcs4(&cell.ch, 1);
        }
        while (text.endsWith(u' ')) text.chop(1);
        lines << text;
    }
    return lines.join(u'\n');
}

void TerminalSession::sendText(const QString& text, int modifiers) {
    for (const char32_t c : text.toUcs4()) vterm_keyboard_unichar(vt_, uint32_t(c), VTermModifier(modifiers));
}

void TerminalSession::sendKey(int vtermKey, int modifiers) {
    vterm_keyboard_key(vt_, VTermKey(vtermKey), VTermModifier(modifiers));
}

void TerminalSession::paste(const QString& text) {
    QString t = text;
    t.replace(QStringLiteral("\r\n"), QStringLiteral("\r"));
    t.replace(u'\n', u'\r');
    vterm_keyboard_start_paste(vt_);
    if (pty_) pty_->write(t.toUtf8());
    vterm_keyboard_end_paste(vt_);
}

void TerminalSession::sendBytes(const QByteArray& bytes) {
    if (pty_) pty_->write(bytes);
}

void TerminalSession::mouseMove(int row, int column, int modifiers) {
    vterm_mouse_move(vt_, row, column, VTermModifier(modifiers));
}

void TerminalSession::mouseButton(int button, bool pressed, int modifiers) {
    vterm_mouse_button(vt_, button, pressed, VTermModifier(modifiers));
}

void TerminalSession::focusChanged(bool in) {
    VTermState* state = vterm_obtain_state(vt_);
    if (in) vterm_state_focus_in(state);
    else vterm_state_focus_out(state);
}

void TerminalSession::notify() {
    emit changed();
}

}  // namespace plumacode

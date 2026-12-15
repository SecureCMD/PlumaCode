// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// TM-01, TM-03: one terminal: the shell on a pseudo-terminal (Pty) and what it shows, read by
// libvterm into a screen of cells, plus the lines that went off its top (the scrollback). It
// lives apart from the widget that shows it (TerminalView), so the terminal can move between
// panels and tabs while its shell goes on (TM-02).

#pragma once

#include <QObject>
#include <QString>

#include <array>
#include <cstdint>
#include <deque>
#include <vector>

struct VTerm;
struct VTermScreen;

namespace plumacode {

class PtyBase;

class TerminalSession : public QObject {
    Q_OBJECT

public:
    // One cell, as the view paints it (a few bytes: the scrollback keeps thousands of lines).
    struct Cell {
        char32_t ch = 0;  // 0: empty; the second half of a wide character: 0xFFFFFFFF
        quint32 fg = 0;   // 0xRRGGBB
        quint32 bg = 0;
        quint16 flags = 0;
        bool isWideTail() const { return ch == 0xFFFFFFFF; }
    };
    enum Flag : quint16 {
        Bold = 1,
        Italic = 2,
        Underline = 4,
        Reverse = 8,
        Strike = 16,
        DefaultFg = 32,  // the theme's text colour (fg not used)
        DefaultBg = 64,  // the theme's background
        Wide = 128,      // takes two columns
        Conceal = 256,
    };
    using Line = std::vector<Cell>;
    static constexpr int kScrollback = 5000;  // lines kept above the screen

    explicit TerminalSession(QObject* parent = nullptr);
    ~TerminalSession() override;

    // The user's shell, as a login shell, in `directory`.
    bool start(const QString& directory, QString* error = nullptr);
    // Any program (tests).
    bool startProgram(const QString& program, const QStringList& arguments, const QString& directory, QString* error = nullptr);
    bool isRunning() const;
    // TM-04: what runs in front now ("zsh", "vim"), to ask before closing over it.
    QString foregroundProgram() const;
    bool busy() const;  // the shell ran something that is still in front
    QString directory() const { return directory_; }
    // TM-04: where the program in front, or the shell, is now (after a cd); else directory().
    QString currentDirectory() const;
    QString shellName() const { return shellName_; }  // "zsh"
    QString title() const;  // what the shell or the program asked for, else the shell's name

    int rows() const { return rows_; }
    int columns() const { return columns_; }
    void resize(int rows, int columns);

    // The 16 ANSI colours and the default ones, from the theme.
    void setColours(quint32 foreground, quint32 background, const std::array<quint32, 16>& ansi);

    // Lines: negative rows are the scrollback (-1 the last that went off the top), 0 to
    // rows() - 1 the screen.
    int scrollbackLines() const { return int(scrollback_.size()); }
    Line line(int row) const;
    // The text of lines `from` to `to` (inclusive; columns `fromColumn` of the first to
    // `toColumn` of the last, exclusive), lines joined with \n and their trailing spaces cut.
    QString text(int from, int fromColumn, int to, int toColumn) const;
    QString screenText() const { return text(0, 0, rows_ - 1, columns_); }

    int cursorRow() const { return cursorRow_; }
    int cursorColumn() const { return cursorColumn_; }
    bool cursorVisible() const { return cursorVisible_; }
    enum class CursorShape { Block, Underline, Bar };
    CursorShape cursorShape() const { return cursorShape_; }
    bool altScreen() const { return altScreen_; }
    // What the program asked for: clicks (and drags, moves) sent to it rather than selecting.
    bool mouseReported() const { return mouseMode_ != 0; }
    int mouseMode() const { return mouseMode_; }

    // Input. `modifiers`: 1 Shift, 2 Alt, 4 Ctrl (libvterm's).
    void sendText(const QString& text, int modifiers = 0);
    void sendKey(int vtermKey, int modifiers = 0);
    void paste(const QString& text);  // bracketed when the program asked for it
    void sendBytes(const QByteArray& bytes);
    void mouseMove(int row, int column, int modifiers);
    void mouseButton(int button, bool pressed, int modifiers);
    void focusChanged(bool in);

signals:
    // Something on the screen changed (painted at most once a frame by the view).
    void changed();
    void titleChanged();
    // Lines went into the scrollback (a view looking at it stays on the same text).
    void scrolledBack(int lines);
    void bell();
    void finished(int exitCode);

private:
    friend struct TerminalCallbacks;  // libvterm's, in the .cpp

    void feed(const QByteArray& bytes);
    void notify();

    PtyBase* pty_ = nullptr;  // here (Pty) or on a server (RemotePty, TM-05)
    VTerm* vt_ = nullptr;
    VTermScreen* screen_ = nullptr;
    int rows_ = 24;
    int columns_ = 80;
    std::deque<Line> scrollback_;
    int cursorRow_ = 0;
    int cursorColumn_ = 0;
    bool cursorVisible_ = true;
    CursorShape cursorShape_ = CursorShape::Block;
    bool altScreen_ = false;
    int mouseMode_ = 0;
    QString title_;
    QString titleBuffer_;
    QString shellName_;
    QString directory_;
    bool notifyPending_ = false;
    int pushedLines_ = 0;
    int poppedLines_ = 0;
};

}  // namespace plumacode

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// TM-01..TM-04: shows a TerminalSession and types into it: the screen in the editor's font and
// the theme's colours, the scrollback with the wheel, selecting and copying with the mouse,
// pasting, and the keys as a terminal sends them. Moving the view (a panel, a tab) does not
// touch the session.

#pragma once

#include <QAbstractScrollArea>
#include <QKeySequence>
#include <QPointer>

#include <array>
#include <functional>
#include <optional>
#include <vector>

#include "terminal/TerminalSession.h"

class QLabel;
class QLineEdit;
class QMenu;
class QTimer;
class QToolButton;

namespace plumacode {

struct Theme;

class TerminalView : public QAbstractScrollArea {
    Q_OBJECT

public:
    explicit TerminalView(TerminalSession* session, QWidget* parent = nullptr);

    TerminalSession* session() const { return session_; }
    void setAppearance(const Theme& theme, const QString& fontFamily, double fontSize);

    // The cell size in pixels, and the cell at a point of the viewport.
    QSizeF cellSize() const { return {cellWidth_, cellHeight_}; }
    // Lines scrolled back into the scrollback (0: the screen as the program sees it).
    int scrolledBack() const { return back_; }
    void scrollToBottom();

    bool hasSelection() const { return selecting_ || selectionStart_ != selectionEnd_; }
    QString selectedText() const;
    void selectAll();
    void copy();
    void paste();

    // TM-04: finding text in the scrollback and on the screen. The bar opens with the selection
    // (of one line) to find; the newest match is found first, and "next" goes up, to older output.
    void showFind();
    void hideFind();
    bool findVisible() const;
    QString findText() const;
    // The next match up (older) or down (newer), selected and scrolled into view; false: none.
    bool findNext(bool up = true);
    int matchCount() const { return int(matches_.size()); }
    int currentMatch() const { return current_; }  // -1: none

    // Keys that stay the window's though the shell would take them (the terminal's commands).
    void setAppKeys(const QList<QKeySequence>& keys);
    // TM-02: what the context menu offers besides copying and pasting (where the terminal goes).
    void setMenuExtras(std::function<void(QMenu*)> extras) { menuExtras_ = std::move(extras); }

    // TM-04: a file name with its line (`src/main.cpp:12:5`, `main.cpp(12,5)`, Python's
    // `File "x.py", line 12`) or a web address at a cell of the whole text (rows from the top
    // of the scrollback). A file only if it is there (relative to where the shell is now).
    struct Link {
        int row = 0;
        int column = 0;
        int end = 0;  // past the last column
        QString path;  // a file, absolute
        int line = 0;  // 0: none
        int lineColumn = 0;
        QString url;  // or a web address
    };
    std::optional<Link> linkAt(int row, int column) const;
    // Opens it: a file in the editor (openFile), an address in the browser.
    void openLink(const Link& link);

signals:
    void titleChanged(const QString& title);
    void openFile(const QString& path, int line, int column);

protected:
    bool event(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void inputMethodEvent(QInputMethodEvent* event) override;
    QVariant inputMethodQuery(Qt::InputMethodQuery query) const override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void keyReleaseEvent(QKeyEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    void scrollContentsBy(int dx, int dy) override;

private:
    // A cell of the whole text: row from the top of the scrollback, column.
    struct Point {
        int row = 0;
        int column = 0;
        auto operator<=>(const Point&) const = default;
    };
    Point pointAt(const QPoint& viewport, bool cell = false) const;
    int topRow() const;  // the row of the scrollback at the top of the view
    void relayout();
    void updateScrollBar();
    void sessionChanged();
    void linesScrolledBack(int lines);
    bool reportsMouse(const QMouseEvent* event) const;
    int mouseModifiers(Qt::KeyboardModifiers modifiers) const;
    // The keys the shell gets rather than the window's shortcuts.
    bool forTheShell(const QKeyEvent* event) const;
    // TM-04: find.
    struct Match {
        int row = 0;  // from the top of the scrollback, as Point
        int column = 0;
        int end = 0;  // past the last column
    };
    // The modifier that makes text a link under the mouse (Command on macOS, Control elsewhere).
    static bool linkModifier(Qt::KeyboardModifiers modifiers);
    void hoverLink(const QPoint& at, Qt::KeyboardModifiers modifiers);
    void buildFindBar();
    void placeFindBar();
    // Finds every match again; `keepPlace`: the current one stays current (else the newest).
    void updateMatches(bool keepPlace);
    void showMatch();
    void updateFindCount();

    QPointer<TerminalSession> session_;
    QFont font_;
    double cellWidth_ = 8;
    double cellHeight_ = 16;
    double ascent_ = 12;
    quint32 foreground_ = 0x000000;
    quint32 background_ = 0xFFFFFF;
    quint32 cursor_ = 0x000000;
    quint32 selection_ = 0xADD6FF;
    int back_ = 0;
    bool settingBar_ = false;
    Point selectionStart_;
    Point selectionEnd_;
    bool selecting_ = false;
    bool mouseSent_ = false;  // a press went to the program: so does its release
    double wheelRest_ = 0;
    QList<QKeySequence> appKeys_;
    std::function<void(QMenu*)> menuExtras_;
    QWidget* findBar_ = nullptr;
    QLineEdit* findField_ = nullptr;
    QLabel* findCount_ = nullptr;
    QToolButton* matchCase_ = nullptr;
    QToolButton* regex_ = nullptr;
    QTimer* findTimer_ = nullptr;  // the matches again, a moment after new output
    std::vector<Match> matches_;  // in order
    int current_ = -1;
    bool badPattern_ = false;
    std::optional<Link> hovered_;  // underlined, with the modifier held
    QPoint mouseAt_{-1, -1};
};

}  // namespace plumacode

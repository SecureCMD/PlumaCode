// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// TM-02: the terminals of a window, and where each one lives: the Terminal panel (docked at
// the bottom, left, right or top, or floating; its terminals as tabs) or a tab among the
// documents. A terminal moves from one to the other with its shell running: the view is moved,
// its session (a child of the view) goes with it.

#pragma once

#include <QHash>
#include <QKeySequence>
#include <QObject>
#include <QPointer>

#include <functional>

class QDockWidget;
class QMainWindow;
class QTabWidget;
class QWidget;

class QMenu;

namespace plumacode {

struct Theme;
class TerminalView;

class Terminals : public QObject {
    Q_OBJECT

public:
    explicit Terminals(QMainWindow* window);

    // What the window does for a terminal among its documents.
    struct Host {
        std::function<QString()> directory;                           // where a new shell starts
        std::function<void(QWidget* view, const QString& title)> addTab;  // into the current group, made current
        std::function<void(QWidget* view)> removeTab;                  // out of its group (not deleted)
        std::function<void(QWidget* view, const QString& title)> retitle;
        std::function<void()> focusEditor;                             // the current document
        std::function<void(QWidget* view)> showTab;                    // made current in its group
        std::function<void(const QString& path, int line, int column)> openFile;  // TM-04: a link
    };
    void setHost(Host host) { host_ = std::move(host); }

    // A new terminal, in the panel, shown and with the focus.
    TerminalView* newTerminal();
    // Alt+F12: the panel shown and its terminal focused (a new one if there is none); from the
    // terminal, the panel hidden and the document focused.
    void toggle();
    // The panel at one side of the window, shown (with a terminal in it) if `show`.
    void moveTo(Qt::DockWidgetArea area, bool show = true);
    // Where the panel goes when it is made (the side it was on last time).
    void setDefaultArea(Qt::DockWidgetArea area) { defaultArea_ = area; }
    bool hasDock() const { return dock_ != nullptr; }
    // The current terminal (the focused one, else the panel's) among the documents.
    void moveToTab(TerminalView* view = nullptr);
    // A terminal among the documents back into the panel.
    void moveToPanel(TerminalView* view);
    // TM-02: where it can go, for a context menu: the panel at each side, or among the
    // documents. Where it is now is not offered.
    void addMoveActions(QMenu* menu, TerminalView* view);
    // Those alone, at `global` (a tab's context menu).
    void showMoveMenu(TerminalView* view, const QPoint& global);
    // TK-01: a task: its command typed into the terminal it ran in last time (what is still at
    // work there stopped first, as with Control+C), or into a new one in the panel, named after
    // it. The terminal is shown; the focus stays where it is. The terminal, or none if no shell
    // could start.
    TerminalView* runTask(const QString& name, const QString& command, const QString& directory);
    // The terminal a task ran in, while it is open.
    TerminalView* taskTerminal(const QString& name) const;
    // Its shell hung up and its view gone, wherever it is.
    void close(TerminalView* view);

    void setAppearance(const Theme& theme, const QString& fontFamily, double fontSize);
    void setAppKeys(const QList<QKeySequence>& keys);

    QDockWidget* dock();
    QTabWidget* panelTabs() const { return tabs_; }
    QList<TerminalView*> views() const;
    TerminalView* current() const;
    bool inPanel(const TerminalView* view) const;
    static TerminalView* terminalOf(QWidget* widget);

private:
    TerminalView* create(const QString& directory = {});
    void reveal(TerminalView* view);
    void typeCommand(TerminalView* view, const QString& command, int tries = 0);
    void finished(TerminalView* view);

    QMainWindow* window_;
    Host host_;
    QDockWidget* dock_ = nullptr;
    QTabWidget* tabs_ = nullptr;
    QList<QPointer<TerminalView>> views_;
    QPointer<TerminalView> lastFocused_;
    QHash<QString, QPointer<TerminalView>> tasks_;  // TK-01: each task's terminal, by name
    // The look of new terminals.
    std::function<void(TerminalView*)> style_;
    QList<QKeySequence> appKeys_;
    Qt::DockWidgetArea defaultArea_ = Qt::BottomDockWidgetArea;
};

}  // namespace plumacode

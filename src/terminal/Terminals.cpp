// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "terminal/Terminals.h"

#include <QApplication>
#include <QDir>
#include <QDockWidget>
#include <QFileInfo>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>

#include "core/Theme.h"
#include "terminal/TerminalSession.h"
#include "terminal/TerminalView.h"

namespace plumacode {

Terminals::Terminals(QMainWindow* window) : QObject(window), window_(window) {
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget*, QWidget* now) {
        if (TerminalView* view = terminalOf(now)) lastFocused_ = view;
    });
}

TerminalView* Terminals::terminalOf(QWidget* widget) {
    for (QWidget* w = widget; w; w = w->parentWidget())
        if (auto* view = qobject_cast<TerminalView*>(w)) return view;
    return nullptr;
}

QDockWidget* Terminals::dock() {
    if (dock_) return dock_;
    dock_ = new QDockWidget(tr("Terminal"), window_);
    dock_->setObjectName(QStringLiteral("terminalPanel"));
    dock_->setAllowedAreas(Qt::AllDockWidgetAreas);
    tabs_ = new QTabWidget(dock_);
    tabs_->setObjectName(QStringLiteral("terminalTabs"));
    tabs_->setDocumentMode(true);
    tabs_->setTabsClosable(true);
    tabs_->setMovable(true);
    auto* add = new QToolButton(tabs_);
    add->setObjectName(QStringLiteral("newTerminalButton"));
    add->setText(QStringLiteral("+"));
    add->setToolTip(tr("New Terminal"));
    add->setAutoRaise(true);
    tabs_->setCornerWidget(add, Qt::TopRightCorner);
    connect(add, &QToolButton::clicked, this, [this] { newTerminal(); });
    // TM-02: a tab's own menu, where its terminal can go.
    tabs_->tabBar()->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(tabs_->tabBar(), &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        const int index = tabs_->tabBar()->tabAt(pos);
        if (auto* view = qobject_cast<TerminalView*>(tabs_->widget(index))) showMoveMenu(view, tabs_->tabBar()->mapToGlobal(pos));
    });
    connect(tabs_, &QTabWidget::tabCloseRequested, this, [this](int index) {
        if (auto* view = qobject_cast<TerminalView*>(tabs_->widget(index))) close(view);
    });
    dock_->setWidget(tabs_);
    window_->addDockWidget(defaultArea_, dock_);
    dock_->hide();
    return dock_;
}

TerminalView* Terminals::create(const QString& directoryWanted) {
    auto* session = new TerminalSession;
    auto* view = new TerminalView(session);
    session->setParent(view);  // goes where the view goes, and with it
    if (style_) style_(view);
    view->setAppKeys(appKeys_);
    view->setMenuExtras([this, view](QMenu* menu) { addMoveActions(menu, view); });
    connect(view, &TerminalView::openFile, this, [this](const QString& path, int line, int column) {
        if (host_.openFile) host_.openFile(path, line, column);
    });
    const QString directory = !directoryWanted.isEmpty() ? directoryWanted : host_.directory ? host_.directory() : QDir::homePath();
    QString error;
    if (!session->start(directory, &error)) {
        QMessageBox::warning(window_, tr("Terminal"), tr("The shell could not start: %1").arg(error));
        delete view;
        return nullptr;
    }
    views_.append(view);
    QPointer<TerminalView> guard(view);
    connect(session, &TerminalSession::finished, this, [this, guard] {
        if (guard) finished(guard);
    });
    connect(view, &TerminalView::titleChanged, this, [this, guard](const QString& title) {
        if (!guard) return;
        // TK-01: a task's terminal keeps the task's name, whatever its shell calls it.
        const QString task = guard->property("plumacodeTask").toString();
        const QString text = task.isEmpty() ? title : task;
        if (inPanel(guard)) tabs_->setTabText(tabs_->indexOf(guard), text);
        else if (host_.retitle) host_.retitle(guard, text);
    });
    return view;
}

TerminalView* Terminals::newTerminal() {
    dock();
    TerminalView* view = create();
    if (!view) return nullptr;
    tabs_->addTab(view, view->session()->title());
    tabs_->setCurrentWidget(view);
    dock_->show();
    dock_->raise();
    view->setFocus();
    lastFocused_ = view;
    return view;
}

void Terminals::toggle() {
    dock();
    TerminalView* focused = terminalOf(QApplication::focusWidget());
    if (focused && inPanel(focused) && dock_->isVisible()) {
        dock_->hide();
        if (host_.focusEditor) host_.focusEditor();
        return;
    }
    if (tabs_->count() == 0) {
        newTerminal();
        return;
    }
    dock_->show();
    dock_->raise();
    if (QWidget* w = tabs_->currentWidget()) w->setFocus();
}

void Terminals::moveTo(Qt::DockWidgetArea area, bool show) {
    dock();
    const bool visible = dock_->isVisible();
    if (dock_->isFloating()) dock_->setFloating(false);
    window_->removeDockWidget(dock_);
    window_->addDockWidget(area, dock_);
    if (!show) {
        dock_->setVisible(visible);
        return;
    }
    if (tabs_->count() == 0) {
        newTerminal();
        return;
    }
    dock_->show();
    if (QWidget* w = tabs_->currentWidget()) w->setFocus();
}

void Terminals::moveToTab(TerminalView* view) {
    dock();
    if (!view) {
        // The panel's: the one with the focus if it is there, else the one it shows. One already
        // among the documents (the last focused, say) has nowhere to go.
        view = terminalOf(QApplication::focusWidget());
        if (!inPanel(view)) view = qobject_cast<TerminalView*>(tabs_->currentWidget());
    }
    if (!view) view = create();
    if (!view || !host_.addTab) return;
    const QString title = view->session() ? view->session()->title() : tr("Terminal");
    if (const int index = tabs_->indexOf(view); index >= 0) tabs_->removeTab(index);
    else if (!views_.contains(view)) return;
    host_.addTab(view, title);
    view->show();
    view->setFocus();
    if (tabs_->count() == 0) dock_->hide();
}

void Terminals::moveToPanel(TerminalView* view) {
    dock();
    if (!view || inPanel(view)) return;
    if (host_.removeTab) host_.removeTab(view);
    tabs_->addTab(view, view->session() ? view->session()->title() : tr("Terminal"));
    tabs_->setCurrentWidget(view);
    view->show();
    dock_->show();
    dock_->raise();
    view->setFocus();
}

TerminalView* Terminals::runTask(const QString& name, const QString& command, const QString& directory) {
    dock();
    QPointer<TerminalView> view = tasks_.value(name);
    if (view && !views_.contains(view)) view = nullptr;  // closed, or its shell ended
    QPointer<QWidget> focus = QApplication::focusWidget();
    if (!view) {
        view = create(directory);
        if (!view) return nullptr;
        view->setProperty("plumacodeTask", name);
        tasks_.insert(name, view);
        tabs_->addTab(view, name);
    }
    reveal(view);
    typeCommand(view, command);
    if (focus) focus->setFocus();
    return view;
}

TerminalView* Terminals::taskTerminal(const QString& name) const {
    TerminalView* view = tasks_.value(name);
    return view && views_.contains(view) ? view : nullptr;
}

void Terminals::reveal(TerminalView* view) {
    if (inPanel(view)) {
        tabs_->setCurrentWidget(view);
        dock_->show();
        dock_->raise();
    } else if (host_.showTab) {
        host_.showTab(view);
    }
}

void Terminals::typeCommand(TerminalView* view, const QString& command, int tries) {
    TerminalSession* session = view->session();
    if (!session || !session->isRunning()) return;
    if (tries <= 0 && tries > -100 && session->screenText().trimmed().isEmpty()) {
        // A new shell, its prompt not shown yet: typed now, the command would be echoed ahead
        // of it, and a shell without line editing (sh) would print its output after the prompt,
        // on the command's line. Waited for, up to 5 s.
        QPointer<TerminalView> guard(view);
        QTimer::singleShot(50, this, [this, guard, command, tries] {
            if (guard) typeCommand(guard, command, tries - 1);
        });
        return;
    }
    if (tries < 0) tries = 0;
    if (session->busy()) {
        // Still at work (a server, the last run): stopped, as with Control+C, and the command
        // typed once the shell is back at its prompt. A program that does not stop is left as
        // it is, after a second Control+C.
        if (tries == 0 || tries == 40) session->sendBytes(QByteArrayLiteral("\x03"));
        if (tries >= 80) return;
        QPointer<TerminalView> guard(view);
        QTimer::singleShot(50, this, [this, guard, command, tries] {
            if (guard) typeCommand(guard, command, tries + 1);
        });
        return;
    }
    session->sendText(command + u'\r');
}

void Terminals::addMoveActions(QMenu* menu, TerminalView* view) {
    QPointer<TerminalView> guard(view);
    const bool panel = inPanel(view);
    const Qt::DockWidgetArea area = dock_ ? window_->dockWidgetArea(dock_) : defaultArea_;
    const std::pair<Qt::DockWidgetArea, QString> sides[] = {
        {Qt::BottomDockWidgetArea, tr("Move to Bottom Panel")},
        {Qt::LeftDockWidgetArea, tr("Move to Left Panel")},
        {Qt::RightDockWidgetArea, tr("Move to Right Panel")},
        {Qt::TopDockWidgetArea, tr("Move to Top Panel")},
    };
    for (const auto& [side, text] : sides) {
        QAction* action = menu->addAction(text, this, [this, guard, side] {
            if (!guard) return;
            if (!inPanel(guard)) moveToPanel(guard);
            moveTo(side);
            guard->setFocus();
        });
        // Where it is already (a floating panel is at no side).
        action->setEnabled(!(panel && side == area && !dock_->isFloating()));
    }
    menu->addSeparator();
    QAction* toTab = menu->addAction(tr("Move to Editor Tabs"), this, [this, guard] {
        if (guard) moveToTab(guard);
    });
    toTab->setEnabled(panel);
}

void Terminals::showMoveMenu(TerminalView* view, const QPoint& global) {
    // Not exec(): its loop would run with the view, which goes if the shell ends meanwhile.
    auto* menu = new QMenu(window_);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    addMoveActions(menu, view);
    menu->popup(global);
}

void Terminals::close(TerminalView* view) {
    if (!view) return;
    // TM-04: a program still at work in it (a build, an editor): asked first. The shell
    // itself waiting at its prompt is not asked about.
    TerminalSession* session = view->session();
    if (session && session->isRunning() && session->busy()) {
        const QString running = session->foregroundProgram();
        QPointer<TerminalView> guard(view);
        const auto answer = QMessageBox::question(window_, tr("Close Terminal"),
                                                  tr("%1 is still running in this terminal. Close it anyway?").arg(running),
                                                  QMessageBox::Close | QMessageBox::Cancel, QMessageBox::Cancel);
        // The shell may have ended meanwhile, and its terminal gone with it.
        if (!guard || answer != QMessageBox::Close) return;
    }
    finished(view);
}

void Terminals::finished(TerminalView* view) {
    if (!views_.contains(view)) return;  // already gone
    views_.removeAll(view);
    if (lastFocused_ == view) lastFocused_ = nullptr;
    if (const int index = tabs_ ? tabs_->indexOf(view) : -1; index >= 0) {
        tabs_->removeTab(index);
        if (tabs_->count() == 0) {
            dock_->hide();
            if (host_.focusEditor) host_.focusEditor();
        } else if (QWidget* w = tabs_->currentWidget()) {
            w->setFocus();
        }
    } else if (host_.removeTab) {
        host_.removeTab(view);
    }
    view->hide();
    view->deleteLater();
}

void Terminals::setAppearance(const Theme& theme, const QString& fontFamily, double fontSize) {
    style_ = [theme, fontFamily, fontSize](TerminalView* view) { view->setAppearance(theme, fontFamily, fontSize); };
    for (TerminalView* view : views()) style_(view);
}

void Terminals::setAppKeys(const QList<QKeySequence>& keys) {
    appKeys_ = keys;
    for (TerminalView* view : views()) view->setAppKeys(keys);
}

QList<TerminalView*> Terminals::views() const {
    QList<TerminalView*> list;
    for (const QPointer<TerminalView>& v : views_)
        if (v) list.append(v);
    return list;
}

TerminalView* Terminals::current() const {
    if (TerminalView* focused = terminalOf(QApplication::focusWidget())) return focused;
    if (lastFocused_) return lastFocused_;
    return tabs_ ? qobject_cast<TerminalView*>(tabs_->currentWidget()) : nullptr;
}

bool Terminals::inPanel(const TerminalView* view) const {
    return tabs_ && view && tabs_->indexOf(const_cast<TerminalView*>(view)) >= 0;
}

}  // namespace plumacode

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "app/WindowManager.h"

#include <QCoreApplication>
#include <QDir>
#include <QEvent>

#include "app/RecoveryStore.h"
#include "app/SessionStore.h"
#include "app/SettingsStore.h"
#include "fs/Paths.h"
#include "ui/DocumentTab.h"
#include "ui/MainWindow.h"

WindowManager::WindowManager(QObject* parent) : QObject(parent) {}

WindowManager::~WindowManager() {
    // Windows it made that are still around (closed ones wait for a deferred delete that
    // does not come once the event loop has ended) go before the stores they use: closing
    // their documents removes the crash recovery copies.
    for (const QPointer<MainWindow>& window : std::as_const(owned_))
        if (window) delete window.data();
}

void WindowManager::setSession(SessionStore* session) {
    session_ = session;
    for (MainWindow* window : windows()) {
        window->setSession(session);
        if (session) session->watch(window);
    }
}

void WindowManager::setRecovery(RecoveryStore* recovery) {
    recovery_ = recovery;
    if (recovery)
        for (MainWindow* window : windows()) recovery->watch(window);
}

MainWindow* WindowManager::newWindow() {
    auto* window = new MainWindow;
    window->setAttribute(Qt::WA_DeleteOnClose);
    owned_.append(window);
    // A little below and to the right of the active one, as big.
    if (MainWindow* from = activeWindow(); from && from->isVisible()) {
        window->resize(from->size());
        window->move(from->pos() + QPoint(30, 30));
    }
    add(window);
    return window;
}

void WindowManager::add(MainWindow* window) {
    windows_.append(window);
    active_ = window;
    used_.prepend(window);
    window->setManager(this);
    if (session_) {
        window->setSession(session_);
        session_->watch(window);
    }
    if (recovery_) recovery_->watch(window);
    connect(window, &MainWindow::newWindowRequested, this, [this] {
        MainWindow* made = newWindow();
        made->show();
        made->raise();
        made->activateWindow();
        made->showStartScreen();  // WS-10
    });
    connect(window, &MainWindow::quitRequested, this, &WindowManager::quit);
    connect(window, &MainWindow::closed, this, [this, window] {
        windows_.removeAll(window);
        if (active_ == window) active_ = windows_.isEmpty() ? nullptr : windows_.last();
    });
    // By null-ness: comparing pointers would look at windows being destroyed.
    connect(window, &QObject::destroyed, this, [this] {
        windows_.removeIf([](const QPointer<MainWindow>& w) { return w.isNull(); });
    });
    emit windowAdded(window);
}

QList<MainWindow*> WindowManager::windows() const {
    QList<MainWindow*> list;
    for (const QPointer<MainWindow>& window : windows_)
        if (window) list.append(window);
    return list;
}

MainWindow* WindowManager::activeWindow() const {
    if (active_) return active_;
    const QList<MainWindow*> list = windows();
    return list.isEmpty() ? nullptr : list.last();
}

namespace {

QString normalized(const QString& path) {
    return plumacode::paths::isRemote(path) ? plumacode::paths::absolute(path) : QDir::cleanPath(path);
}

}  // namespace

MainWindow* WindowManager::windowWithFolder(const QString& folder) const {
    const QString wanted = normalized(folder);
    for (MainWindow* window : windows())
        if (!window->folder().isEmpty() && normalized(window->folder()) == wanted) return window;
    return nullptr;
}

MainWindow* WindowManager::windowWithFile(const QString& path) const {
    const QString wanted = normalized(path);
    for (MainWindow* window : windows())
        for (DocumentTab* tab : window->documents())
            if (!tab->isUntitled() && normalized(tab->path()) == wanted) return window;
    return nullptr;
}

MainWindow* WindowManager::windowContaining(const QString& path) const {
    const QString wanted = normalized(path);
    MainWindow* best = nullptr;
    qsizetype bestLength = -1;
    for (MainWindow* window : windows()) {
        if (window->folder().isEmpty()) continue;
        const QString folder = normalized(window->folder());
        const QString prefix = folder.endsWith(u'/') ? folder : folder + u'/';
        if (wanted.startsWith(prefix) && folder.size() > bestLength) {
            best = window;
            bestLength = folder.size();
        }
    }
    return best;
}

MainWindow* WindowManager::looseFilesWindow() const {
    if (MainWindow* active = activeWindow(); active && active->folder().isEmpty()) return active;
    for (const QPointer<MainWindow>& window : used_)
        if (window && windows_.contains(window) && window->folder().isEmpty()) return window;
    return nullptr;
}

MainWindow* WindowManager::windowForFile(const QString& path) {
    if (MainWindow* window = windowWithFile(path)) return window;
    if (MainWindow* window = windowContaining(path)) return window;
    if (MainWindow* window = looseFilesWindow()) return window;
    return newWindow();
}

bool WindowManager::quit() {
    if (!prepareQuit()) return false;
    QCoreApplication::quit();  // the windows close without asking
    return true;
}

bool WindowManager::prepareQuit() {
    if (quitting_) return true;
    const QList<MainWindow*> list = windows();
    if (list.isEmpty()) return true;
    const bool hotExit = session_ && list.first()->settings()->settings().hotExit;
    // JS-05: the large file view keeps no copy of its changes: asked about even so.
    if (hotExit)
        for (MainWindow* window : list)
            if (!window->confirmCloseLarge()) return false;
    if (!(hotExit && session_->save(list, true))) {
        for (MainWindow* window : list) {
            if (!window->confirmCloseAll()) return false;
        }
        if (session_) session_->save(list, false);  // the open files, for next time
    }
    quitting_ = true;
    for (MainWindow* window : list) window->setClosingForQuit();
    return true;
}

bool WindowManager::eventFilter(QObject* watched, QEvent* event) {
    switch (event->type()) {
    case QEvent::WindowActivate:
        if (auto* window = qobject_cast<MainWindow*>(watched); window && windows_.contains(window)) {
            active_ = window;
            used_.removeAll(window);
            used_.prepend(window);
        }
        break;
    case QEvent::Quit:
        // Quitting, from File > Quit or from the system (the Dock, logging out): the session
        // first. Cancelled, the application keeps running.
        if (watched == QCoreApplication::instance() && !quitting_ && !windows().isEmpty()) {
            event->setAccepted(prepareQuit());
            return !event->isAccepted();
        }
        break;
    default:
        break;
    }
    return QObject::eventFilter(watched, event);
}

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "app/FileOpenHandler.h"

#include <QDir>
#include <QFileInfo>
#include <QFileOpenEvent>
#include <QTimer>
#include <algorithm>
#include <utility>

#include "app/SingleInstance.h"
#include "app/UrlRequest.h"
#include "app/WindowManager.h"
#include "ui/DocumentTab.h"
#include "ui/MainWindow.h"

namespace {

void bringToFront(MainWindow* window) {
    // The request came from another application.
    if (window->isMinimized()) window->showNormal();
    window->show();
    window->raise();
    window->activateWindow();
}

}  // namespace

FileOpenHandler::FileOpenHandler(QObject* parent) : QObject(parent) {}

void FileOpenHandler::setWindow(MainWindow* window) {
    window_ = window;
    flush();
}

void FileOpenHandler::setManager(WindowManager* manager) {
    manager_ = manager;
    flush();
}

MainWindow* FileOpenHandler::target() const {
    if (manager_ && manager_->activeWindow()) return manager_->activeWindow();
    return window_;
}

void FileOpenHandler::flush() {
    if (!target()) return;
    for (const QUrl& url : std::exchange(pending_, {})) handle(url);
}

bool FileOpenHandler::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() != QEvent::FileOpen) return QObject::eventFilter(watched, event);
    const auto* request = static_cast<QFileOpenEvent*>(event);
    QUrl url = request->url();
    if (!request->file().isEmpty()) url = QUrl::fromLocalFile(request->file());
    if (!url.isLocalFile() && !UrlRequest::isPlumaUrl(url)) return false;  // not ours
    if (target()) handle(url);
    else pending_.append(url);
    return true;
}

void FileOpenHandler::handle(const QUrl& url) {
    if (url.isLocalFile()) {
        open({url.toLocalFile()});
        return;
    }
    const UrlRequest request = UrlRequest::parse(url);
    switch (request.action) {
    case UrlRequest::Action::Open:
        open(request.paths);
        break;
    case UrlRequest::Action::NewFile:
        if (MainWindow* window = target()) {
            bringToFront(window);
            // After the event that brought the URL: the dialog runs its own event loop.
            QTimer::singleShot(0, window, [window, dir = request.dir] {
                if (window->newFileIn(dir)) bringToFront(window);
            });
        }
        break;
    case UrlRequest::Action::None:
        break;  // not valid: ignored, as the design says
    }
}

void FileOpenHandler::open(const QStringList& paths) {
    MainWindow* window = target();
    if (!window) return;
    if (paths.isEmpty()) {
        bringToFront(window);
        return;
    }
    if (!manager_) {  // one window: everything goes there
        for (const QString& path : paths) {
            if (QFileInfo(path).isDir()) window->openFolder(path);
            else window->openFiles({path});
        }
        bringToFront(window);
        return;
    }
    // WS-03, WS-16: each path to its window; what has none goes to a new window, as in VS Code
    // (the active one if it is empty), the same one for every loose file of the request.
    MainWindow* last = nullptr;
    MainWindow* fresh = nullptr;
    auto freshWindow = [this, &fresh]() {
        if (!fresh) {
            MainWindow* active = manager_->activeWindow();
            fresh = active && active->isEmptyWorkspace() ? active : manager_->newWindow();
        }
        return fresh;
    };
    QList<std::pair<MainWindow*, QStringList>> files;  // in order, by window
    for (const QString& path : paths) {
        if (QFileInfo(path).isDir()) {
            // A folder: its window if it has one; else the active window if it is empty, or a
            // new one.
            const QString folder = QFileInfo(path).absoluteFilePath();
            MainWindow* folderWindow = manager_->windowWithFolder(folder);
            if (!folderWindow) {
                MainWindow* active = manager_->activeWindow();
                folderWindow = active && active->isEmptyWorkspace() && active != fresh ? active : manager_->newWindow();
                folderWindow->openFolder(path);
            }
            last = folderWindow;
            continue;
        }
        MainWindow* fileWindow = manager_->windowWithFile(path);
        if (!fileWindow) fileWindow = manager_->windowContaining(path);
        if (!fileWindow) fileWindow = freshWindow();
        auto it = std::find_if(files.begin(), files.end(), [fileWindow](const auto& e) { return e.first == fileWindow; });
        if (it == files.end()) files.append({fileWindow, {path}});
        else it->second.append(path);
        last = fileWindow;
    }
    for (const auto& [fileWindow, list] : files) fileWindow->openFiles(list);
    if (last) bringToFront(last);
}

QList<QPointer<QObject>> FileOpenHandler::openRequest(const OpenRequest& request) {
    if (manager_ && (request.newWindow || !manager_->activeWindow())) {
        // `plumacode -n`: everything in the new window.
        MainWindow* window = manager_->newWindow();
        for (const QString& path : request.paths) {
            if (QFileInfo(path).isDir()) window->openFolder(path);
            else window->openFiles({path});
        }
        bringToFront(window);
    } else {
        open(request.paths);
    }
    QList<QPointer<QObject>> tabs;
    const QList<MainWindow*> windows = manager_ ? manager_->windows() : QList<MainWindow*>{window_.data()};
    for (MainWindow* window : windows) {
        if (!window) continue;
        for (DocumentTab* tab : window->documents())
            if (request.paths.contains(tab->path())) tabs.append(tab);
    }
    return tabs;
}

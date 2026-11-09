// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "app/FileOpenHandler.h"

#include <QDir>
#include <QFileInfo>
#include <QFileOpenEvent>
#include <QTimer>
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
    QStringList files;
    for (const QString& path : paths) {
        if (!QFileInfo(path).isDir()) {
            files.append(path);
            continue;
        }
        // A folder: in the active window if it has none, otherwise in a new one (as Sublime).
        MainWindow* folderWindow = window;
        const QString folder = QFileInfo(path).absoluteFilePath();
        if (manager_ && !window->folder().isEmpty() && window->folder() != QDir::cleanPath(folder))
            folderWindow = manager_->newWindow();
        folderWindow->openFolder(path);
        bringToFront(folderWindow);
    }
    if (files.isEmpty()) return;
    window->openFiles(files);
    bringToFront(window);
}

QList<QPointer<QObject>> FileOpenHandler::openRequest(const OpenRequest& request) {
    if (manager_ && (request.newWindow || !manager_->activeWindow())) manager_->newWindow();
    open(request.paths);
    QList<QPointer<QObject>> tabs;
    const QList<MainWindow*> windows = manager_ ? manager_->windows() : QList<MainWindow*>{window_.data()};
    for (MainWindow* window : windows) {
        if (!window) continue;
        for (DocumentTab* tab : window->documents())
            if (request.paths.contains(tab->path())) tabs.append(tab);
    }
    return tabs;
}

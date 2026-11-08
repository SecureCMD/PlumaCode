// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "app/FileOpenHandler.h"

#include <QFileOpenEvent>
#include <utility>
#include <QUrl>

#include "app/WindowManager.h"
#include "ui/MainWindow.h"

FileOpenHandler::FileOpenHandler(QObject* parent) : QObject(parent) {}

void FileOpenHandler::setWindow(MainWindow* window) {
    window_ = window;
    if (target() && !pending_.isEmpty()) open(std::exchange(pending_, {}));
}

void FileOpenHandler::setManager(WindowManager* manager) {
    manager_ = manager;
    if (target() && !pending_.isEmpty()) open(std::exchange(pending_, {}));
}

MainWindow* FileOpenHandler::target() const {
    if (manager_ && manager_->activeWindow()) return manager_->activeWindow();
    return window_;
}

bool FileOpenHandler::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() != QEvent::FileOpen) return QObject::eventFilter(watched, event);
    const auto* open = static_cast<QFileOpenEvent*>(event);
    QString path = open->file();
    if (path.isEmpty() && open->url().isLocalFile()) path = open->url().toLocalFile();
    if (path.isEmpty()) return false;  // not a file (a custom URL scheme): not ours
    if (target()) this->open({path});
    else pending_.append(path);
    return true;
}

void FileOpenHandler::open(const QStringList& paths) {
    MainWindow* window = target();
    window->openFiles(paths);
    // Bring the window to the front: the request came from another application.
    if (window->isMinimized()) window->showNormal();
    window->show();
    window->raise();
    window->activateWindow();
}

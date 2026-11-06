// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "app/FileOpenHandler.h"

#include <QFileOpenEvent>
#include <utility>
#include <QUrl>

#include "ui/MainWindow.h"

FileOpenHandler::FileOpenHandler(QObject* parent) : QObject(parent) {}

void FileOpenHandler::setWindow(MainWindow* window) {
    window_ = window;
    if (window_ && !pending_.isEmpty()) open(std::exchange(pending_, {}));
}

bool FileOpenHandler::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() != QEvent::FileOpen) return QObject::eventFilter(watched, event);
    const auto* open = static_cast<QFileOpenEvent*>(event);
    QString path = open->file();
    if (path.isEmpty() && open->url().isLocalFile()) path = open->url().toLocalFile();
    if (path.isEmpty()) return false;  // not a file (a custom URL scheme): not ours
    if (window_) this->open({path});
    else pending_.append(path);
    return true;
}

void FileOpenHandler::open(const QStringList& paths) {
    window_->openFiles(paths);
    // Bring the window to the front: the request came from another application.
    if (window_->isMinimized()) window_->showNormal();
    window_->show();
    window_->raise();
    window_->activateWindow();
}

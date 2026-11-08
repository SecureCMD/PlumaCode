// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#pragma once

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QString>

#include <optional>

#include "ui/MainWindow.h"

// F-06, F-07: what PlumaCode remembers between runs, in <root>:
// - session.json: the window's size and place, its folder and side bar, its tabs (file, caret, scrolling, Markdown
//   mode) and, with hot exit, the unsaved text of each modified tab in unsaved/<n>.txt.
//   Written when the window closes.
// - recent.json: recently opened files and recently used palette commands. Written whenever
//   they change.
class SessionStore : public QObject {
    Q_OBJECT

public:
    explicit SessionStore(const QString& root, QObject* parent = nullptr);

    // <user data>/PlumaCode/Session, next to the crash recovery folder.
    static QString defaultRoot();
    QString root() const { return root_; }

    struct Session {
        QByteArray geometry;  // QWidget::saveGeometry()
        MainWindow::Workspace workspace;
        QList<MainWindow::SessionTab> tabs;
        int current = -1;
    };
    // The saved session, or nullopt if there is none (or it cannot be read).
    std::optional<Session> load() const;
    // Saves the window's session; with `withUnsaved`, its unsaved changes too. False if it could
    // not be written (the window then asks about unsaved changes as usual).
    bool save(const MainWindow* window, bool withUnsaved);

    // Gives the window the saved recent files and commands, and saves them when they change.
    void watch(MainWindow* window);

private:
    void saveRecent(const MainWindow* window);

    QString root_;
};

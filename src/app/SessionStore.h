// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>

#include <optional>

#include "ui/MainWindow.h"

// F-06, F-07: what PlumaCode remembers between runs, in <root>:
// - session.json: for each window, its size and place, its folder and side bar, its tabs (file, caret, scrolling, Markdown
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
    // WS-04: where a window's state is kept with its folder when the window closes:
    // <root>/Folders/<hash of the folder>, a session of its own.
    QString folderRoot(const QString& folder) const;

    struct Session {
        QByteArray geometry;  // QWidget::saveGeometry()
        MainWindow::Workspace workspace;
        QList<MainWindow::SessionTab> tabs;
        int current = -1;
    };
    // The saved session of each window (U-06), or none if there is none or it cannot be read.
    QList<Session> loadAll() const;
    // The first window's.
    std::optional<Session> load() const;
    // Saves the windows' sessions; with `withUnsaved`, their unsaved changes too. False if it
    // could not be written (the windows then ask about unsaved changes as usual).
    bool save(const QList<MainWindow*>& windows, bool withUnsaved);
    bool save(const MainWindow* window, bool withUnsaved);

    // Gives the window the saved recent files and commands, and saves them when they change.
    void watch(MainWindow* window);

private:
    void saveRecent(const MainWindow* window);

    QString root_;
    QList<QPointer<MainWindow>> watched_;
};

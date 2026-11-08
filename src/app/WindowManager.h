// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#pragma once

#include <QList>
#include <QObject>
#include <QPointer>

class MainWindow;
class RecoveryStore;
class SessionStore;

// U-06: PlumaCode's windows. It makes them (File > New Window), knows which one is active
// (files from Finder go there), and quits: with hot exit every window's session is saved at
// once and they close without asking; otherwise each window asks about its unsaved changes.
// Install it on the application as an event filter so that quitting from outside PlumaCode
// (the Dock, logging out) goes the same way.
class WindowManager : public QObject {
    Q_OBJECT

public:
    explicit WindowManager(QObject* parent = nullptr);
    ~WindowManager() override;

    void setSession(SessionStore* session);
    // Backs up the unsaved work of every window, from now on.
    void setRecovery(RecoveryStore* recovery);

    // A new window, deleted when it closes.
    MainWindow* newWindow();
    // Takes care of a window made elsewhere (not deleted by the manager).
    void add(MainWindow* window);
    // The open windows, in the order they were made.
    QList<MainWindow*> windows() const;
    // The window used last (the most recently made if none was activated yet).
    MainWindow* activeWindow() const;

    // Quits PlumaCode. False if the user cancelled when asked about unsaved changes.
    bool quit();
    // What quitting does before the application ends: saves the session of every window (with
    // hot exit; otherwise asks about each window's unsaved changes) and lets the windows close
    // without asking. False if cancelled.
    bool prepareQuit();

signals:
    void windowAdded(MainWindow* window);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    QList<QPointer<MainWindow>> windows_;  // open
    QList<QPointer<MainWindow>> owned_;    // made here
    QPointer<MainWindow> active_;
    SessionStore* session_ = nullptr;
    RecoveryStore* recovery_ = nullptr;
    bool quitting_ = false;
};

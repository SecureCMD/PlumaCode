// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#pragma once

#include <QObject>
#include <QPointer>
#include <QStringList>

class MainWindow;
class WindowManager;

// Files that the system asks PlumaCode to open: on macOS, a double click in Finder, "Open With",
// a drop on the Dock icon or `open -a PlumaCode file` arrive as QFileOpenEvent, not as
// command-line arguments, and also while PlumaCode is already running. Install it on the
// application before the event loop starts; files that arrive before there is a window wait
// for setWindow().
class FileOpenHandler : public QObject {
    Q_OBJECT

public:
    explicit FileOpenHandler(QObject* parent = nullptr);

    void setWindow(MainWindow* window);
    // With several windows (U-06): files go to the active one.
    void setManager(WindowManager* manager);
    QStringList pending() const { return pending_; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void open(const QStringList& paths);

    MainWindow* target() const;

    QPointer<MainWindow> window_;
    QPointer<WindowManager> manager_;
    QStringList pending_;
};

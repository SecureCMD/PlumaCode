// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#pragma once

#include <QList>
#include <QObject>
#include <QPointer>
#include <QUrl>

struct OpenRequest;
class MainWindow;
class WindowManager;

// What the system asks PlumaCode to open: on macOS, a double click in Finder, "Open With",
// a drop on the Dock icon or `open -a PlumaCode file` arrive as QFileOpenEvent, not as
// command-line arguments, and also while PlumaCode is already running. So do `plumacode://`
// URLs from Finder's extension (MAC-02, MAC-03; see UrlRequest). Install it on the
// application before the event loop starts; requests that arrive before there is a window
// wait for setWindow() or setManager().
class FileOpenHandler : public QObject {
    Q_OBJECT

public:
    explicit FileOpenHandler(QObject* parent = nullptr);

    void setWindow(MainWindow* window);
    // With several windows (U-06): files go to the active one.
    void setManager(WindowManager* manager);
    QList<QUrl> pending() const { return pending_; }

    // Opens files (in the active window) and folders (each in a window of its own, unless the
    // active one has no folder yet), or handles a plumacode:// URL.
    void handle(const QUrl& url);
    void open(const QStringList& paths);
    // From the plumacode command (MAC-05): returns the tabs of the files, for `plumacode -w`.
    QList<QPointer<QObject>> openRequest(const OpenRequest& request);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    MainWindow* target() const;
    void flush();

    QPointer<MainWindow> window_;
    QPointer<WindowManager> manager_;
    QList<QUrl> pending_;
};

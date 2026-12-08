// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QLockFile>
#include <QObject>
#include <QSet>
#include <QThreadPool>

#include <functional>
#include <memory>

#include "ui/MainWindow.h"

class DocumentTab;
class QTimer;

// NF-05: never lose unsaved work. Every modified document is copied to disk shortly after it
// changes (one second after the last edit, and at most five seconds after the first one), and
// the copy is deleted once the document is saved, discarded or closed.
//
// Layout: <root>/<session>/lock (held while this process runs) and, per modified document,
// <id>.json (path, format, language, disk stamp) plus <id>.txt (UTF-8 text). If PlumaCode
// dies, its lock becomes stale and the next instance recovers the session. Sessions of
// instances that are still running are left alone.
class RecoveryStore : public QObject {
    Q_OBJECT

public:
    explicit RecoveryStore(const QString& root, QObject* parent = nullptr);
    ~RecoveryStore() override;

    // Default root: <user data>/PlumaCode/Recovery (macOS: ~/Library/Application Support,
    // Windows: %LOCALAPPDATA%, Linux: ~/.local/share).
    static QString defaultRoot();

    // Creates this instance's session. Returns false if the folder cannot be written.
    bool open();

    // Backs up the documents of `window` from now on.
    void watch(MainWindow* window);

    // Restores the documents left by instances that did not exit normally into `window`,
    // backs them up again in this session and only then deletes the old copies. Returns the
    // number of documents recovered.
    int recoverInto(MainWindow* window);
    // WS-08: each document into the window `windowFor` gives for the folder of the window it
    // was in ("" if it had none); none: left out.
    int recoverInto(const std::function<MainWindow*(const QString& windowFolder)>& windowFor);

    // Writes pending backups now and waits for the disk (tests, and before recovering).
    void flush();
    void setDelays(int quietMs, int maxMs);  // tests
    QString sessionPath() const { return session_; }

signals:
    // A backup was written or removed (tests).
    void written();

private:
    struct Tracked {
        QString id;
        bool backedUp = false;
        QElapsedTimer lastWrite;  // JS-04
    };

    void track(DocumentTab* tab);
    void changed(DocumentTab* tab);
    void writeDue();
    void backup(DocumentTab* tab);
    void remove(const QString& id);

    QString root_;
    QString session_;
    std::unique_ptr<QLockFile> lock_;
    QHash<DocumentTab*, Tracked> tracked_;
    QSet<DocumentTab*> dirty_;
    QTimer* timer_ = nullptr;
    QElapsedTimer firstDirty_;
    int quietMs_ = 1000;
    int maxMs_ = 5000;
    int nextId_ = 1;
    QThreadPool writer_;  // one thread: writes happen in order
};

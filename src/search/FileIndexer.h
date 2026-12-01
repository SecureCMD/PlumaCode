// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QObject>
#include <QTimer>
#include <QString>
#include <QStringList>

#include <atomic>
#include <memory>

#include "shared/ListFiles.h"

namespace plumacode {

class FileSystem;

// What a folder listing leaves out (B-03, B-05). Patterns are globs ("*.o", "build"): one
// without "/" matches the name at any depth, one with "/" the path from the folder's root.
struct FolderFilter {
    QStringList folderExcludes;
    QStringList fileExcludes;
    bool gitIgnore = true;  // also leave out what .gitignore files and .git/info/exclude say

    static FolderFilter defaults();
    shared::FolderFilter toShared() const;
    bool operator==(const FolderFilter&) const = default;
};

// The files below `root`, relative to it with "/" separators: each folder's files, sorted by
// name, then its subfolders. Symbolic links to folders are not followed. Stops early, with
// what it has, when `cancel` becomes true. (shared::listFiles(), which the agent uses too.)
QStringList listFiles(const QString& root, const FolderFilter& filter, const std::atomic<bool>* cancel = nullptr);

// The files of the open folder, for Goto Anything and Find in Files, listed in the background
// by the folder's file system. The list is rebuilt when asked (opening the folder, coming back
// to the application, saving a new file, reconnecting to a server), not watched file by file:
// watching tens of thousands of files would exhaust the system's file handles. A first listing
// that comes in batches (a folder on a server, R-17) shows them as they come.
class FileIndexer : public QObject {
    Q_OBJECT

public:
    explicit FileIndexer(QObject* parent = nullptr);
    ~FileIndexer() override;

    // Where the folder lives (default: this machine). Set it before the root.
    void setFileSystem(FileSystem* fileSystem) { fileSystem_ = fileSystem; }
    // Empty for no folder. Starts listing it.
    void setRoot(const QString& root);
    QString root() const { return root_; }
    // Lists the folder again if the filter changed.
    void setFilter(const FolderFilter& filter);
    const FolderFilter& filter() const { return filter_; }

    // Lists the folder again in the background; files() keeps the last list until then.
    void refresh();
    const QStringList& files() const { return files_; }
    bool isScanning() const { return scanning_; }
    // Times a listing has finished, for callers that wait for a fresh one.
    int generation() const { return finished_; }

signals:
    // files() changed: a listing finished with other files than before, or, while a first
    // listing comes in batches, more files came (at most every kStreamInterval ms).
    void filesChanged();
    // A listing finished (after filesChanged(), if the files changed).
    void listed();

public:
    static constexpr int kStreamInterval = 200;

private:
    void finish(int scan, QStringList files);
    void arrived(int scan, const QStringList& files);
    void flush();

    FileSystem* fileSystem_;
    QString root_;
    FolderFilter filter_ = FolderFilter::defaults();
    QStringList files_;
    std::shared_ptr<std::atomic<bool>> cancel_;
    int scan_ = 0;
    int finished_ = 0;
    bool scanning_ = false;
    bool streaming_ = false;  // a first listing: its batches go to files_ as they come
    bool unannounced_ = false;  // files_ got files that filesChanged() did not announce yet
    QTimer* pause_;  // between two announcements of a streaming listing
    QMetaObject::Connection reconnected_;
};

}  // namespace plumacode

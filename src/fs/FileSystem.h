// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

#include <atomic>
#include <functional>
#include <memory>

#include "search/FileIndexer.h"

namespace plumacode {

// One entry of a folder. A symbolic link counts as what it points to (a dangling one, as a file).
struct FileEntry {
    QString name;
    bool isDir = false;

    bool operator==(const FileEntry&) const = default;
};

// Tells a FileSystem's owner when watched files or folders change. Each window has its own.
class FileWatcher : public QObject {
    Q_OBJECT

public:
    using QObject::QObject;

    // The files whose content is watched (the open documents): fileChanged().
    virtual void setFiles(const QStringList& paths) = 0;
    virtual QStringList files() const = 0;
    // Folders whose entries are watched (the folders shown in the tree): directoryChanged().
    virtual void addDirectory(const QString& path) = 0;
    virtual void removeDirectory(const QString& path) = 0;

signals:
    void fileChanged(const QString& path);
    void directoryChanged(const QString& path);
};

// Where the files of a window live: this machine (local()) or, in phase 7, a server reached
// over SSH. Paths are absolute, with "/" separators. What may wait for the disk or the network
// answers on the GUI thread through a callback tied to a context object: if the context is
// destroyed first, the callback is dropped.
//
// Loading and saving documents and Find in Files still read the local disk directly; they move
// here with the remote file system (phase 7, blocks 4 and 5).
class FileSystem : public QObject {
    Q_OBJECT

public:
    using Cancel = std::shared_ptr<std::atomic<bool>>;
    using EntriesCallback = std::function<void(QList<FileEntry> entries, QString error)>;
    using FilesCallback = std::function<void(QStringList files)>;

    using QObject::QObject;

    // This machine's file system.
    static FileSystem* local();

    // The entries of the folder `path`, without "." and "..", in no particular order.
    virtual void listDirectory(const QString& path, QObject* context, EntriesCallback done) = 0;
    // The files below `root` for the index, as listFiles() in FileIndexer.h describes. Not
    // called back if `cancel` becomes true first.
    virtual void listFiles(const QString& root, const FolderFilter& filter, const Cancel& cancel, QObject* context,
                           FilesCallback done) = 0;
    virtual FileWatcher* createWatcher(QObject* parent) = 0;
};

}  // namespace plumacode

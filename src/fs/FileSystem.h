// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

#include <atomic>
#include <functional>
#include <memory>
#include <optional>

#include "search/FileIndexer.h"

namespace plumacode {

// One entry of a folder. A symbolic link counts as what it points to (a dangling one, as a file).
struct FileEntry {
    QString name;
    bool isDir = false;

    bool operator==(const FileEntry&) const = default;
};

// What a file looked like when it was looked at. `modified` is in nanoseconds since 1970 (UTC),
// with the precision the file system has.
struct FileInfo {
    bool exists = false;
    bool isDir = false;
    qint64 size = -1;
    qint64 modified = 0;

    bool operator==(const FileInfo&) const = default;
};

// How an operation ended. `message` is for people; `code` is for deciding what to do.
struct FileResult {
    enum Code { Ok, NotFound, Exists, Denied, NoSpace, Conflict, Disconnected, Other };

    Code code = Ok;
    QString message;
    QString trashed;  // FT-03: where remove() put it, in this machine's Trash (to put it back)

    bool ok() const { return code == Ok; }
    static FileResult failed(Code code, const QString& message) { return {code, message, {}}; }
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

// Where the files of a window live: this machine (local()) or a server reached over SSH
// (phase 7), whose paths are "ssh://destination/absolute/path" (remote/RemotePath.h). Paths
// are absolute, with "/" separators. What may wait for the disk or the network answers on the
// GUI thread through a callback tied to a context object: if the context is destroyed first,
// the callback is dropped.
//
// Loading and saving local documents still read the disk directly, and Find in Files too;
// remote ones go through here (phase 7, blocks 4 and 5).
class FileSystem : public QObject {
    Q_OBJECT

public:
    using Cancel = std::shared_ptr<std::atomic<bool>>;
    using EntriesCallback = std::function<void(QList<FileEntry> entries, QString error)>;
    using FilesCallback = std::function<void(QStringList files)>;
    using StatCallback = std::function<void(FileInfo info, FileResult result)>;
    // While reading: bytes received so far, and the file's size.
    using ProgressCallback = std::function<void(qint64 received, qint64 total)>;
    // `info` is what the file looked like when reading started.
    using ReadCallback = std::function<void(QByteArray bytes, FileInfo info, FileResult result)>;
    // `info` is what the file looks like once written.
    using WriteCallback = std::function<void(FileInfo info, FileResult result)>;
    using DoneCallback = std::function<void(FileResult result)>;

    using QObject::QObject;

    // This machine's file system.
    static FileSystem* local();
    // The file system `path` is on: a server's for "ssh://…" paths, else local().
    static FileSystem* forPath(const QString& path);

    // What `path` looks like now. A missing file is not an error: `info.exists` is false.
    virtual void stat(const QString& path, QObject* context, StatCallback done) = 0;
    // The whole file. `progress` (may be empty) is called as the bytes arrive.
    virtual void readFile(const QString& path, QObject* context, ProgressCallback progress, ReadCallback done) = 0;
    // HX-21: at most `length` bytes from `offset` (fewer at the end), and the whole file's
    // info. This default reads the whole file; a server's reads just that part.
    virtual void readRange(const QString& path, qint64 offset, qint64 length, QObject* context, ReadCallback done) {
        readFile(path, context, {}, [offset, length, done](QByteArray bytes, FileInfo info, FileResult result) {
            done(result.ok() ? bytes.mid(offset, length) : QByteArray(), info, result);
        });
    }
    // Writes `bytes` atomically (a temporary file renamed over it, keeping its permissions).
    // With `expected`, fails with Conflict instead if the file is no longer what it was then
    // (its size or modification time changed, or it was created or deleted meanwhile).
    virtual void writeFile(const QString& path, const QByteArray& bytes, const std::optional<FileInfo>& expected,
                           QObject* context, WriteCallback done) = 0;
    // Creates an empty file; fails with Exists if there is one.
    virtual void createFile(const QString& path, QObject* context, DoneCallback done) = 0;
    // FT-01: creates a folder; fails with Exists if there is something there.
    virtual void makeFolder(const QString& path, QObject* context, DoneCallback done) = 0;
    // FT-01: renames or moves a file or a folder; fails with Exists if there is something at
    // `to` (never replaces it).
    virtual void rename(const QString& from, const QString& to, QObject* context, DoneCallback done) = 0;
    // FT-01: deletes a file, or a folder with all it has. This machine's go to the Trash
    // (canTrash()); a server has none: there they are gone.
    virtual void remove(const QString& path, QObject* context, DoneCallback done) = 0;
    // FT-02: copies a file, or a folder with all it has (links as links), to `to`; fails with
    // Exists if there is something there (never replaces it), and leaves nothing on a failure.
    virtual void copy(const QString& from, const QString& to, QObject* context, DoneCallback done) = 0;
    virtual bool canTrash() const { return false; }

    // The entries of the folder `path`, without "." and "..", in no particular order.
    virtual void listDirectory(const QString& path, QObject* context, EntriesCallback done) = 0;
    // The files below `root` for the index, as listFiles() in FileIndexer.h describes. Not
    // called back if `cancel` becomes true first. `some` (may be empty) is given the files as
    // they come, in batches, where listing takes a while (on a server, R-17); `done` gets them all.
    virtual void listFiles(const QString& root, const FolderFilter& filter, const Cancel& cancel, QObject* context,
                           FilesCallback some, FilesCallback done) = 0;
    virtual FileWatcher* createWatcher(QObject* parent) = 0;
};

// NF-05: writes `bytes` to `path` through a temporary file that then replaces it, so the old
// file stays intact if writing fails. On Windows the replacement is tried again for about a
// second while another program (a virus scanner, the search indexer) has the file open.
bool writeAtomically(const QString& path, const QByteArray& bytes, QString* error);

}  // namespace plumacode

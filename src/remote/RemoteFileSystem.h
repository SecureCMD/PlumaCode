// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include "fs/FileSystem.h"

namespace plumacode::remote {

class Connection;

// R-13–R-15, R-19: the files of a server, through its Connection's agent. Paths are
// "ssh://destination/path" (RemotePath.h); each operation is one request, whatever the size
// of the folder or file (R-NF-5). Operations made while the connection is down wait for it
// while it reconnects, and fail with FileResult::Disconnected if it does not.
class RemoteFileSystem : public FileSystem {
    Q_OBJECT

public:
    // The file system of `destination`, made the first time; it lives as long as the program.
    static RemoteFileSystem* of(const QString& destination);

    Connection* connection() const { return connection_; }
    QString destination() const;

    void listDirectory(const QString& path, QObject* context, EntriesCallback done) override;
    void listFiles(const QString& root, const FolderFilter& filter, const Cancel& cancel, QObject* context,
                   FilesCallback some, FilesCallback done) override;
    FileWatcher* createWatcher(QObject* parent) override;
    void stat(const QString& path, QObject* context, StatCallback done) override;
    void readFile(const QString& path, QObject* context, ProgressCallback progress, ReadCallback done) override;
    void readRange(const QString& path, qint64 offset, qint64 length, QObject* context, ReadCallback done) override;
    void writeFile(const QString& path, const QByteArray& bytes, const std::optional<FileInfo>& expected,
                   QObject* context, WriteCallback done) override;
    void createFile(const QString& path, QObject* context, DoneCallback done) override;
    void makeFolder(const QString& path, QObject* context, DoneCallback done) override;
    void rename(const QString& from, const QString& to, QObject* context, DoneCallback done) override;
    void remove(const QString& path, QObject* context, DoneCallback done) override;
    void copy(const QString& from, const QString& to, QObject* context, DoneCallback done) override;
    // GT-44: deletes a file (never a folder).
    void removeFile(const QString& path, QObject* context, DoneCallback done);

private:
    explicit RemoteFileSystem(Connection* connection);

    Connection* connection_;
};

}  // namespace plumacode::remote

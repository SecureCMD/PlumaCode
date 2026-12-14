// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "fs/FileSystem.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QHash>
#include <QPointer>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTimeZone>

#include <algorithm>
#include <QThread>
#include <QThreadPool>

#include <filesystem>
#include <system_error>

#include "remote/RemotePath.h"
#include "remote/RemoteFileSystem.h"

namespace fs = std::filesystem;

namespace plumacode {

namespace {

// Background work yields to the interface: on machines with few cores, a thread listing tens
// of thousands of files would otherwise take turns with it.
class LowPriority {
public:
    LowPriority() : thread_(QThread::currentThread()), old_(thread_->priority()) {
        thread_->setPriority(QThread::LowPriority);
    }
    ~LowPriority() { thread_->setPriority(old_ == QThread::InheritPriority ? QThread::NormalPriority : old_); }

private:
    QThread* thread_;
    QThread::Priority old_;
};

// Runs `work` on a pool thread at low priority, then `deliver` with its result on the GUI
// thread, unless `context` is gone by then.
template <typename Work, typename Deliver>
void inBackground(QObject* context, Work work, Deliver deliver) {
    QThreadPool::globalInstance()->start(
        [work = std::move(work), deliver = std::move(deliver), context = QPointer<QObject>(context)]() mutable {
            auto result = [&] {
                const LowPriority low;
                return work();
            }();
            QMetaObject::invokeMethod(
                QCoreApplication::instance(),
                [deliver = std::move(deliver), context, result = std::move(result)]() mutable {
                    if (context) deliver(std::move(result));
                },
                Qt::QueuedConnection);
        });
}

fs::path toPath(const QString& path) {
#ifdef _WIN32
    return fs::path(path.toStdWString());
#else
    return fs::path(QFile::encodeName(path).toStdString());
#endif
}

QString fromPath(const fs::path& path) {
#ifdef _WIN32
    return QString::fromStdWString(path.native());
#else
    return QFile::decodeName(path.native().c_str());
#endif
}

struct Listing {
    QList<FileEntry> entries;
    QString error;
};

Listing listLocalDirectory(const QString& path) {
    Listing out;
    std::error_code error;
    fs::directory_iterator it(toPath(path), fs::directory_options::skip_permission_denied, error);
    for (const fs::directory_iterator end; !error && it != end; it.increment(error)) {
        std::error_code ignored;
        out.entries.append({fromPath(it->path().filename()), it->is_directory(ignored)});  // follows links
    }
    if (error) out.error = QString::fromStdString(error.message());
    return out;
}

FileInfo localInfo(const QString& path) {
    const QFileInfo info(path);
    FileInfo out;
    if (!info.exists()) return out;
    out.exists = true;
    out.isDir = info.isDir();
    out.size = info.size();
    out.modified = info.lastModified(QTimeZone::UTC).toMSecsSinceEpoch() * 1000000;
    return out;
}

FileResult::Code codeOf(QFileDevice::FileError error) {
    switch (error) {
    case QFileDevice::PermissionsError: return FileResult::Denied;
    case QFileDevice::ResourceError: return FileResult::NoSpace;
    default: return FileResult::Other;
    }
}

// QFile does not tell a missing file apart from other failures to open.
FileResult openFailure(const QString& path, const QFile& file) {
    if (!QFileInfo::exists(path)) return FileResult::failed(FileResult::NotFound, file.errorString());
    return FileResult::failed(codeOf(file.error()), file.errorString());
}

struct Read {
    QByteArray bytes;
    FileInfo info;
    FileResult result;
};

struct Written {
    FileInfo info;
    FileResult result;
};

// QFileSystemWatcher, with each folder watched once by its real path: the tree may show the
// same folder twice (expanded twice, or through a link to it), and the system reports a change
// under one of the paths only. A change is told for every path the folder was added with.
class LocalWatcher : public FileWatcher {
public:
    explicit LocalWatcher(QObject* parent) : FileWatcher(parent), watcher_(new QFileSystemWatcher(this)) {
        connect(watcher_, &QFileSystemWatcher::fileChanged, this, &FileWatcher::fileChanged);
        connect(watcher_, &QFileSystemWatcher::directoryChanged, this, [this](const QString& real) {
            QStringList paths = aliases_.value(real);
            paths.removeDuplicates();
            for (const QString& path : paths) emit directoryChanged(path);
        });
    }

    void setFiles(const QStringList& paths) override {
        const QStringList watched = watcher_->files();
        QStringList stale;
        for (const QString& path : watched)
            if (!paths.contains(path)) stale.append(path);
        if (!stale.isEmpty()) watcher_->removePaths(stale);
        QStringList added;
        for (const QString& path : paths)
            if (!watched.contains(path)) added.append(path);
        if (!added.isEmpty()) watcher_->addPaths(added);
    }
    QStringList files() const override { return watcher_->files(); }

    void addDirectory(const QString& path) override {
        QString real = QFileInfo(path).canonicalFilePath();
        if (real.isEmpty()) real = path;  // gone already
        QStringList& paths = aliases_[real];
        if (paths.isEmpty()) watcher_->addPath(real);
        paths.append(path);  // once per add: removeDirectory() takes one away
        real_.insert(path, real);
    }
    void removeDirectory(const QString& path) override {
        const QString real = real_.value(path);
        const auto it = aliases_.find(real);
        if (it == aliases_.end() || !it->removeOne(path)) return;
        if (!it->contains(path)) real_.remove(path);
        if (!it->isEmpty()) return;
        aliases_.erase(it);
        watcher_->removePath(real);
    }

private:
    QFileSystemWatcher* watcher_;
    QHash<QString, QStringList> aliases_;  // real path → the paths it was added with
    QHash<QString, QString> real_;         // path → its real path when it was added
};

class LocalFileSystem : public FileSystem {
public:
    using FileSystem::FileSystem;

    void listDirectory(const QString& path, QObject* context, EntriesCallback done) override {
        inBackground(context, [path] { return listLocalDirectory(path); },
                     [done = std::move(done)](Listing listing) { done(std::move(listing.entries), listing.error); });
    }

    void listFiles(const QString& root, const FolderFilter& filter, const Cancel& cancel, QObject* context,
                   FilesCallback /*some: the whole list comes at once here*/, FilesCallback done) override {
        inBackground(context, [root, filter, cancel] { return plumacode::listFiles(root, filter, cancel.get()); },
                     [cancel, done = std::move(done)](QStringList files) {
                         if (!cancel->load()) done(std::move(files));
                     });
    }

    FileWatcher* createWatcher(QObject* parent) override { return new LocalWatcher(parent); }

    void stat(const QString& path, QObject* context, StatCallback done) override {
        inBackground(context, [path] { return localInfo(path); },
                     [done = std::move(done)](FileInfo info) { done(info, {}); });
    }

    void readFile(const QString& path, QObject* context, ProgressCallback progress, ReadCallback done) override {
        inBackground(context,
                     [path] {
                         Read out;
                         out.info = localInfo(path);
                         QFile file(path);
                         if (!file.open(QIODevice::ReadOnly)) {
                             out.result = openFailure(path, file);
                             return out;
                         }
                         out.bytes = file.readAll();
                         if (file.error() != QFileDevice::NoError)
                             out.result = FileResult::failed(codeOf(file.error()), file.errorString());
                         return out;
                     },
                     [progress = std::move(progress), done = std::move(done)](Read read) {
                         if (progress && read.result.ok()) progress(read.bytes.size(), read.bytes.size());
                         done(std::move(read.bytes), read.info, read.result);
                     });
    }

    void writeFile(const QString& path, const QByteArray& bytes, const std::optional<FileInfo>& expected,
                   QObject* context, WriteCallback done) override {
        inBackground(context,
                     [path, bytes, expected] {
                         Written out;
                         if (expected && localInfo(path) != *expected) {
                             out.result = FileResult::failed(FileResult::Conflict, QCoreApplication::translate("FileSystem", "The file changed since it was read."));
                             return out;
                         }
                         QString error;
                         if (!writeAtomically(path, bytes, &error)) {
                             out.result = FileResult::failed(QFileInfo(path).dir().exists() ? FileResult::Other : FileResult::NotFound, error);
                             return out;
                         }
                         out.info = localInfo(path);
                         return out;
                     },
                     [done = std::move(done)](Written written) { done(written.info, written.result); });
    }

    void createFile(const QString& path, QObject* context, DoneCallback done) override {
        inBackground(context,
                     [path] {
                         QFile file(path);
                         if (file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) return FileResult{};
                         if (QFileInfo::exists(path)) return FileResult::failed(FileResult::Exists, file.errorString());
                         return FileResult::failed(codeOf(file.error()), file.errorString());
                     },
                     [done = std::move(done)](FileResult result) { done(result); });
    }

    void makeFolder(const QString& path, QObject* context, DoneCallback done) override {
        inBackground(context,
                     [path] {
                         std::error_code error;
                         const std::filesystem::path p = std::filesystem::path(path.toStdU16String());
                         if (std::filesystem::exists(std::filesystem::symlink_status(p, error)))
                             return FileResult::failed(FileResult::Exists, QCoreApplication::translate("FileSystem", "There is something called that already."));
                         if (std::filesystem::create_directory(p, error)) return FileResult{};
                         return failure(error);
                     },
                     [done = std::move(done)](FileResult result) { done(result); });
    }

    void rename(const QString& from, const QString& to, QObject* context, DoneCallback done) override {
        inBackground(context,
                     [from, to] {
                         std::error_code error;
                         const std::filesystem::path a(from.toStdU16String()), b(to.toStdU16String());
                         // What is at `to` stops it, unless it is `from` itself: only the case
                         // changed, on a file system that ignores it (macOS, Windows).
                         if (std::filesystem::exists(std::filesystem::symlink_status(b, error)) &&
                             !std::filesystem::equivalent(a, b, error))
                             return FileResult::failed(FileResult::Exists, QCoreApplication::translate("FileSystem", "There is something called that already."));
                         std::filesystem::rename(a, b, error);
                         return error ? failure(error) : FileResult{};
                     },
                     [done = std::move(done)](FileResult result) { done(result); });
    }

    void remove(const QString& path, QObject* context, DoneCallback done) override {
        inBackground(context,
                     [path] {
                         if (!QFileInfo(path).exists() && !QFileInfo(path).isSymLink())
                             return FileResult::failed(FileResult::NotFound, QCoreApplication::translate("FileSystem", "It is no longer there."));
#if !defined(Q_OS_MACOS) && !defined(Q_OS_WIN)
                         // The freedesktop Trash is in the data folder (~/.local/share), which Qt
                         // does not make: an account without it had none.
                         QDir().mkpath(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation));
#endif
                         FileResult done;
                         if (QFile::moveToTrash(path, &done.trashed)) return done;
                         return FileResult::failed(FileResult::Other, QCoreApplication::translate("FileSystem", "It could not be moved to the Trash."));
                     },
                     [done = std::move(done)](FileResult result) { done(result); });
    }

    bool canTrash() const override { return true; }

    void copy(const QString& from, const QString& to, QObject* context, DoneCallback done) override {
        inBackground(context,
                     [from, to] {
                         namespace fs = std::filesystem;
                         std::error_code error;
                         const fs::path a(from.toStdU16String()), b(to.toStdU16String());
                         if (to == from || to.startsWith(from + u'/'))
                             return FileResult::failed(FileResult::Other, QCoreApplication::translate("FileSystem", "A folder cannot be copied into itself."));
                         if (!fs::exists(fs::symlink_status(a, error)))
                             return FileResult::failed(FileResult::NotFound, QCoreApplication::translate("FileSystem", "It is no longer there."));
                         if (fs::exists(fs::symlink_status(b, error)))
                             return FileResult::failed(FileResult::Exists, QCoreApplication::translate("FileSystem", "There is something called that already."));
                         if (fs::is_symlink(fs::symlink_status(a, error))) fs::copy_symlink(a, b, error);
                         else fs::copy(a, b, fs::copy_options::recursive | fs::copy_options::copy_symlinks, error);
                         if (!error) return FileResult{};
                         std::error_code ignored;
                         fs::remove_all(b, ignored);  // what was copied, gone
                         return failure(error);
                     },
                     [done = std::move(done)](FileResult result) { done(result); });
    }

private:
    static FileResult failure(const std::error_code& error) {
        FileResult::Code code = FileResult::Other;
        if (error == std::errc::file_exists || error == std::errc::directory_not_empty) code = FileResult::Exists;
        else if (error == std::errc::no_such_file_or_directory) code = FileResult::NotFound;
        else if (error == std::errc::permission_denied || error == std::errc::operation_not_permitted) code = FileResult::Denied;
        else if (error == std::errc::no_space_on_device) code = FileResult::NoSpace;
        return FileResult::failed(code, QString::fromStdString(error.message()));
    }
};

}  // namespace

FileSystem* FileSystem::local() {
    static LocalFileSystem* instance = new LocalFileSystem;  // lives as long as the program
    return instance;
}

FileSystem* FileSystem::forPath(const QString& path) {
    if (const std::optional<remote::RemotePath> r = remote::parse(path)) return remote::RemoteFileSystem::of(r->destination);
    return local();
}

bool writeAtomically(const QString& path, const QByteArray& bytes, QString* error) {
#ifdef Q_OS_WIN
    constexpr int kAttempts = 6;  // waits 25, 50, 100, 200 and 400 ms between them
#else
    constexpr int kAttempts = 1;
#endif
    // JS-04: in pieces; macOS refuses a single write of 2 GB or more.
    auto writeAll = [&bytes](QSaveFile& out) {
        constexpr qsizetype kPiece = qsizetype(64) << 20;
        for (qsizetype at = 0; at < bytes.size(); at += kPiece) {
            const qsizetype n = std::min(kPiece, bytes.size() - at);
            if (out.write(bytes.constData() + at, n) != n) return false;
        }
        return true;
    };
    for (int attempt = 1;; ++attempt) {
        QSaveFile out(path);
        if (!out.open(QIODevice::WriteOnly) || !writeAll(out)) {
            *error = out.errorString();
            return false;  // writing itself failed: trying again will not help
        }
        if (out.commit()) return true;
        *error = out.errorString();
        if (attempt == kAttempts || !QFileInfo::exists(path)) return false;
        QThread::msleep(25u << (attempt - 1));
    }
}

}  // namespace plumacode

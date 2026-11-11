// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "fs/FileSystem.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QHash>
#include <QPointer>
#include <QThread>
#include <QThreadPool>

#include <filesystem>
#include <system_error>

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
                   FilesCallback done) override {
        inBackground(context, [root, filter, cancel] { return plumacode::listFiles(root, filter, cancel.get()); },
                     [cancel, done = std::move(done)](QStringList files) {
                         if (!cancel->load()) done(std::move(files));
                     });
    }

    FileWatcher* createWatcher(QObject* parent) override { return new LocalWatcher(parent); }
};

}  // namespace

FileSystem* FileSystem::local() {
    static LocalFileSystem* instance = new LocalFileSystem;  // lives as long as the program
    return instance;
}

}  // namespace plumacode

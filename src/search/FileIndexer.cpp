// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "search/FileIndexer.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QThread>
#include <QThreadPool>

#include <algorithm>
#include <filesystem>
#include <list>
#include <vector>

#include "search/GitIgnore.h"

namespace fs = std::filesystem;

namespace plumacode {

namespace {

// Background work yields to the interface: on machines with few cores, a thread listing or
// searching tens of thousands of files would otherwise take turns with it.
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

QString fromPath(const fs::path& path) {
#ifdef _WIN32
    return QString::fromStdWString(path.native());
#else
    return QFile::decodeName(path.native().c_str());
#endif
}

fs::path toPath(const QString& path) {
#ifdef _WIN32
    return fs::path(path.toStdWString());
#else
    return fs::path(QFile::encodeName(path).toStdString());
#endif
}

QString readText(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    return QString::fromUtf8(file.read(1024 * 1024));
}

bool matchesAny(const QStringList& patterns, QStringView name, QStringView path) {
    for (const QString& pattern : patterns)
        if (wildmatch(pattern, pattern.contains(u'/') ? path : name)) return true;
    return false;
}

class Walker {
public:
    Walker(const FolderFilter& filter, const std::atomic<bool>* cancel) : filter_(filter), cancel_(cancel) {}

    QStringList list(const QString& root) {
        const QString absolute = QFileInfo(root).absoluteFilePath();
        if (filter_.gitIgnore) loadRepository(absolute);
        walk(toPath(absolute), QString(), 0);
        return std::move(out_);
    }

private:
    // In a git repository, the rules above the folder apply too: .git/info/exclude, then the
    // .gitignore of the repository's root and of each folder down to this one. Rules are
    // matched against paths from the repository's root, so the folder's path is a prefix.
    void loadRepository(const QString& root) {
        QDir dir(root);
        QStringList below;  // folder names from the repository's root down to `root`
        while (!QFileInfo::exists(dir.filePath(QStringLiteral(".git")))) {
            below.prepend(dir.dirName());
            if (!dir.cdUp()) return;  // not in a repository
        }
        const QString repo = dir.absolutePath();
        if (const QString exclude = readText(repo + QStringLiteral("/.git/info/exclude")); !exclude.isEmpty())
            push(exclude, QString());
        QString path = repo;
        for (const QString& name : below) {
            if (const QString text = readText(path + QStringLiteral("/.gitignore")); !text.isEmpty()) push(text, prefix_);
            path += u'/' + name;
            prefix_ += name + u'/';
        }
    }

    bool push(const QString& text, const QString& base) {
        GitIgnore rules(text, base);
        if (rules.isEmpty()) return false;
        owned_.push_back(std::move(rules));
        rules_.add(&owned_.back());
        return true;
    }

    void walk(const fs::path& dir, const QString& relative, int depth) {
        if (depth > 128 || (cancel_ && cancel_->load(std::memory_order_relaxed))) return;
        struct Entry {
            QString name;
            bool isDir;
        };
        std::vector<Entry> entries;
        bool hasGitIgnore = false;
        std::error_code error;
        for (fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, error), end; !error && it != end;
             it.increment(error)) {
            std::error_code ignored;
            const fs::file_status status = it->symlink_status(ignored);
            bool isDir = fs::is_directory(status);
            if (fs::is_symlink(status)) {
                if (fs::is_directory(it->status(ignored))) continue;  // not followed: it could loop
            } else if (!isDir && !fs::is_regular_file(status)) {
                continue;  // sockets, devices…
            }
            QString name = fromPath(it->path().filename());
            if (!isDir && name == QLatin1String(".gitignore")) hasGitIgnore = true;
            entries.push_back({std::move(name), isDir});
        }
        const bool pushed = hasGitIgnore && filter_.gitIgnore &&
                            push(readText(fromPath(dir / ".gitignore")), prefix_ + relative);
        std::vector<QString> files;
        std::vector<QString> dirs;
        for (Entry& entry : entries) {
            const QString path = relative + entry.name;
            const QStringList& excludes = entry.isDir ? filter_.folderExcludes : filter_.fileExcludes;
            if (matchesAny(excludes, entry.name, path)) continue;
            if (rules_.size() > 0 && rules_.isIgnored(QString(prefix_ + path), entry.isDir)) continue;
            (entry.isDir ? dirs : files).push_back(std::move(entry.name));
        }
        auto byName = [](const QString& a, const QString& b) {
            const int c = a.compare(b, Qt::CaseInsensitive);
            return c != 0 ? c < 0 : a < b;
        };
        std::sort(files.begin(), files.end(), byName);
        std::sort(dirs.begin(), dirs.end(), byName);
        for (const QString& name : files) out_.append(relative + name);
        for (const QString& name : dirs) walk(dir / toPath(name), relative + name + u'/', depth + 1);
        if (pushed) rules_.removeLast();
    }

    const FolderFilter& filter_;
    const std::atomic<bool>* cancel_;
    QString prefix_;  // the folder's path from the repository's root, with a trailing "/"
    std::list<GitIgnore> owned_;  // stable addresses for rules_
    IgnoreRules rules_;
    QStringList out_;
};

}  // namespace

FolderFilter FolderFilter::defaults() {
    FolderFilter f;
    f.folderExcludes = {QStringLiteral(".git"), QStringLiteral(".svn"), QStringLiteral(".hg"), QStringLiteral("CVS"),
                        QStringLiteral("node_modules"), QStringLiteral("__pycache__"), QStringLiteral(".Trash"),
                        QStringLiteral(".Trash-*")};
    f.fileExcludes = {QStringLiteral(".DS_Store"), QStringLiteral("desktop.ini"), QStringLiteral("*.pyc"),
                      QStringLiteral("*.pyo"),     QStringLiteral("*.o"),         QStringLiteral("*.obj"),
                      QStringLiteral("*.a"),       QStringLiteral("*.lib"),       QStringLiteral("*.so"),
                      QStringLiteral("*.dylib"),   QStringLiteral("*.dll"),       QStringLiteral("*.exe"),
                      QStringLiteral("*.pdb"),     QStringLiteral("*.class")};
    return f;
}

QStringList listFiles(const QString& root, const FolderFilter& filter, const std::atomic<bool>* cancel) {
    if (root.isEmpty() || !QFileInfo(root).isDir()) return {};
    return Walker(filter, cancel).list(root);
}

FileIndexer::FileIndexer(QObject* parent) : QObject(parent) {}

FileIndexer::~FileIndexer() {
    if (cancel_) cancel_->store(true);
}

void FileIndexer::setRoot(const QString& root) {
    const QString absolute = root.isEmpty() ? QString() : QFileInfo(root).absoluteFilePath();
    if (absolute == root_ && (scanning_ || finished_ > 0)) return;
    root_ = absolute;
    if (!files_.isEmpty()) {
        files_.clear();
        emit filesChanged();
    }
    refresh();
}

void FileIndexer::setFilter(const FolderFilter& filter) {
    if (filter == filter_) return;
    filter_ = filter;
    refresh();
}

void FileIndexer::refresh() {
    if (cancel_) cancel_->store(true);
    cancel_.reset();
    const int scan = ++scan_;
    if (root_.isEmpty()) {
        scanning_ = false;
        return;
    }
    scanning_ = true;
    cancel_ = std::make_shared<std::atomic<bool>>(false);
    QThreadPool::globalInstance()->start(
        [root = root_, filter = filter_, cancel = cancel_, scan, self = QPointer<FileIndexer>(this)] {
            const LowPriority low;
            QStringList files = listFiles(root, filter, cancel.get());
            if (cancel->load()) return;
            QMetaObject::invokeMethod(
                QCoreApplication::instance(),
                [self, scan, files = std::move(files)]() mutable {
                    if (self) self->finish(scan, std::move(files));
                },
                Qt::QueuedConnection);
        });
}

void FileIndexer::finish(int scan, QStringList files) {
    if (scan != scan_) return;  // a newer listing is on its way
    scanning_ = false;
    ++finished_;
    if (files != files_ || finished_ == 1) {  // something came or went
        files_ = std::move(files);
        emit filesChanged();
    }
    emit listed();
}

}  // namespace plumacode

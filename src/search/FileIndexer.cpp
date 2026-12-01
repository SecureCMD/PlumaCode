// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "search/FileIndexer.h"

#include <QFileInfo>

#include <utility>
#include <vector>

#include "fs/FileSystem.h"
#include "fs/Paths.h"
#include "remote/Connection.h"
#include "remote/RemoteFileSystem.h"
#include "shared/ListFiles.h"

namespace plumacode {

namespace {

std::vector<std::string> toStd(const QStringList& list) {
    std::vector<std::string> out;
    out.reserve(size_t(list.size()));
    for (const QString& s : list) out.push_back(s.toUtf8().toStdString());
    return out;
}

}  // namespace

shared::FolderFilter FolderFilter::toShared() const {
    return {toStd(folderExcludes), toStd(fileExcludes), gitIgnore};
}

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
    if (root.isEmpty()) return {};
    const std::vector<std::string> files = shared::listFiles(root.toUtf8().toStdString(), filter.toShared(), cancel);
    QStringList out;
    out.reserve(qsizetype(files.size()));
    for (const std::string& file : files) out.append(QString::fromUtf8(file));
    return out;
}

FileIndexer::FileIndexer(QObject* parent)
    : QObject(parent), fileSystem_(FileSystem::local()), pause_(new QTimer(this)) {
    pause_->setSingleShot(true);
    pause_->setInterval(kStreamInterval);
    connect(pause_, &QTimer::timeout, this, &FileIndexer::flush);
}

FileIndexer::~FileIndexer() {
    if (cancel_) cancel_->store(true);
}

void FileIndexer::setRoot(const QString& root) {
    const QString absolute = paths::absolute(root);
    if (absolute == root_ && (scanning_ || finished_ > 0)) return;
    root_ = absolute;
    // A folder on a server is listed by its agent (phase 7, R-17); back to a local folder, by
    // this machine again (a file system set by setFileSystem() otherwise stays).
    if (paths::isRemote(root_)) fileSystem_ = FileSystem::forPath(root_);
    else if (!root_.isEmpty() && qobject_cast<remote::RemoteFileSystem*>(fileSystem_)) fileSystem_ = FileSystem::local();
    // Files may have come or gone on the server while the connection was down.
    disconnect(reconnected_);
    if (auto* remoteFs = qobject_cast<remote::RemoteFileSystem*>(fileSystem_); remoteFs && !root_.isEmpty())
        reconnected_ = connect(remoteFs->connection(), &remote::Connection::connected, this, [this] {
            if (!scanning_) refresh();
        });
    unannounced_ = false;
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
    pause_->stop();  // files not announced yet are, when this listing finishes
    streaming_ = false;
    if (root_.isEmpty()) {
        scanning_ = false;
        return;
    }
    scanning_ = true;
    // A new listing of a folder already listed keeps the old list until it is complete: one
    // that showed its files as they came would make them disappear meanwhile.
    streaming_ = files_.isEmpty();
    cancel_ = std::make_shared<std::atomic<bool>>(false);
    fileSystem_->listFiles(
        root_, filter_, cancel_, this, [this, scan](const QStringList& files) { arrived(scan, files); },
        [this, scan](QStringList files) { finish(scan, std::move(files)); });
}

void FileIndexer::arrived(int scan, const QStringList& files) {
    if (scan != scan_ || !streaming_) return;
    files_.append(files);
    unannounced_ = true;
    if (!pause_->isActive()) flush();  // the first files at once, then at most every kStreamInterval
}

void FileIndexer::flush() {
    if (!unannounced_) return;
    unannounced_ = false;
    pause_->start();
    emit filesChanged();
}

void FileIndexer::finish(int scan, QStringList files) {
    if (scan != scan_) return;  // a newer listing is on its way
    scanning_ = false;
    streaming_ = false;
    pause_->stop();
    const bool unannounced = std::exchange(unannounced_, false);
    ++finished_;
    if (files != files_ || finished_ == 1 || unannounced) {  // something came or went
        files_ = std::move(files);
        emit filesChanged();
    }
    emit listed();
}

}  // namespace plumacode

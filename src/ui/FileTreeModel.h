// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QAbstractItemModel>
#include <QHash>
#include <QColor>
#include <QSet>
#include <QString>

#include <memory>
#include <vector>

#include "search/FileIndexer.h"

class QTimer;

namespace plumacode {
class FileSystem;
class FileWatcher;
struct FileEntry;
}  // namespace plumacode

// F-08: the tree of the open folder, read through its FileSystem (this machine or, in phase 7,
// a server). The folder's entries are the top-level rows. A folder's entries are listed in the
// background the first time it is expanded (or revealed), and from then on it is watched:
// entries that come or go are added and removed in place, so expanded folders and the
// selection stay. Folders come first, then files, by name; the filter's excluded folders and
// files are left out (its .gitignore choice does not apply: ignored files are shown, as in
// Sublime).
class FileTreeModel : public QAbstractItemModel {
    Q_OBJECT

public:
    struct Node;  // a folder or file; defined in the .cpp

    // MR-04: a repository's folder: its branch (shown after the name, dimmed).
    static constexpr int BranchRole = Qt::UserRole + 1;

    explicit FileTreeModel(QObject* parent = nullptr);
    ~FileTreeModel() override;

    // Where the folder lives (default: this machine). Set it before the root.
    void setFileSystem(plumacode::FileSystem* fileSystem);
    plumacode::FileSystem* fileSystem() const { return fileSystem_; }
    // Empty for no folder. Starts listing it.
    void setRoot(const QString& folder);
    QString root() const { return root_; }
    void setFilter(const plumacode::FolderFilter& filter);
    const plumacode::FolderFilter& filter() const { return filter_; }

    // The row of `path` (invalid for the root, and for paths not listed yet).
    QModelIndex index(const QString& path) const;
    QString filePath(const QModelIndex& index) const;
    bool isDir(const QModelIndex& index) const;
    // DG-12: the git status of the files, by their path from the root ('M', 'A', 'U'): a file's
    // letter follows its name, in its colour; a folder with such files is in the modified one.
    void setStatus(const QHash<QString, QChar>& status, const QColor& modified, const QColor& added);
    // MR-04: the branch of each repository's folder, by its path from the root.
    void setBranches(const QHash<QString, QString>& branches);
    // Lists the folders down to `path`, the ones not listed yet, one after another.
    // pathLoaded() tells when they are all listed.
    void load(const QString& path);
    // FT-01: lists `folder` again now (after the tree itself changed it), if it is listed;
    // directoryLoaded() tells when. False if it is not listed (it will be when it is opened).
    bool refresh(const QString& folder);

    QModelIndex index(int row, int column, const QModelIndex& parent = {}) const override;
    QModelIndex parent(const QModelIndex& index) const override;
    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    bool hasChildren(const QModelIndex& parent = {}) const override;
    bool canFetchMore(const QModelIndex& parent) const override;
    void fetchMore(const QModelIndex& parent) override;

signals:
    // A folder's entries were listed (the first time, or again after a change).
    void directoryLoaded(const QString& path);
    // The root folder's entries were listed for the first time.
    void rootLoaded();
    // All folders down to the path given to load() are listed.
    void pathLoaded(const QString& path);

private:
    Node* nodeOf(const QModelIndex& index) const;
    Node* find(const QString& path) const;
    QString pathOf(const Node* node) const;
    QModelIndex indexOf(Node* node) const;
    void list(Node* node);
    void listed(const QString& path, int generation, QList<plumacode::FileEntry> entries, const QString& error);
    void merge(Node* node, std::vector<std::unique_ptr<Node>> fresh);
    void unwatch(Node* node);
    bool excluded(const QString& relative, const QString& name, bool isDir) const;
    void continueLoad();

    plumacode::FileSystem* fileSystem_;
    plumacode::FileWatcher* watcher_ = nullptr;
    QString root_;
    plumacode::FolderFilter filter_ = plumacode::FolderFilter::defaults();
    std::unique_ptr<Node> top_;  // the root folder; its entries are the top-level rows
    int generation_ = 0;         // a new root makes the listings on their way stale
    QSet<QString> changed_;      // folders to list again, once changes settle
    QTimer* changeTimer_ = nullptr;
    QString loading_;            // the path given to load(), until its folders are listed
    QHash<QString, QChar> status_;  // DG-12
    QHash<QString, QString> branches_;  // MR-04
    QSet<QString> changedDirs_;     // the folders with files in status_
    QColor modified_;
    QColor added_;
    void statusChanged(Node* node);
};

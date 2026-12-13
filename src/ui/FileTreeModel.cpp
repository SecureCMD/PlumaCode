// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/FileTreeModel.h"

#include <QApplication>
#include <QIcon>
#include <QStyle>
#include <QTimer>

#include <algorithm>

#include "fs/FileSystem.h"
#include "search/GitIgnore.h"

struct FileTreeModel::Node {
    enum State { Unlisted, Listing, Listed };

    QString name;
    bool isDir = false;
    Node* parent = nullptr;
    int row = 0;
    State state = Unlisted;
    bool watched = false;
    std::vector<std::unique_ptr<Node>> children;
};

namespace {

using Node = FileTreeModel::Node;

// Folders first, then by name ignoring case (then with case, so the order is total).
bool before(const Node& a, const Node& b) {
    if (a.isDir != b.isDir) return a.isDir;
    const int c = a.name.compare(b.name, Qt::CaseInsensitive);
    return c != 0 ? c < 0 : a.name < b.name;
}

bool same(const FileTreeModel::Node& a, const FileTreeModel::Node& b) {
    return a.isDir == b.isDir && a.name == b.name;
}

void renumber(std::vector<std::unique_ptr<FileTreeModel::Node>>& nodes, size_t from) {
    for (size_t i = from; i < nodes.size(); ++i) nodes[i]->row = int(i);
}

}  // namespace

FileTreeModel::FileTreeModel(QObject* parent) : QAbstractItemModel(parent) {
    changeTimer_ = new QTimer(this);
    changeTimer_->setSingleShot(true);
    changeTimer_->setInterval(100);  // editors save in several steps: list once they settle
    connect(changeTimer_, &QTimer::timeout, this, [this] {
        for (const QString& path : std::exchange(changed_, {}))
            if (Node* node = find(path); node && node->state == Node::Listed) list(node);
    });
    setFileSystem(plumacode::FileSystem::local());
}

FileTreeModel::~FileTreeModel() = default;

void FileTreeModel::setFileSystem(plumacode::FileSystem* fileSystem) {
    fileSystem_ = fileSystem;
    delete watcher_;
    watcher_ = fileSystem->createWatcher(this);
    connect(watcher_, &plumacode::FileWatcher::directoryChanged, this, [this](const QString& path) {
        changed_.insert(path);
        changeTimer_->start();
    });
}

void FileTreeModel::setRoot(const QString& folder) {
    beginResetModel();
    if (top_) unwatch(top_.get());
    top_.reset();
    ++generation_;
    changed_.clear();
    loading_.clear();
    root_ = folder;
    if (!folder.isEmpty()) {
        top_ = std::make_unique<Node>();
        top_->isDir = true;
    }
    endResetModel();
    if (top_) list(top_.get());
}

void FileTreeModel::setFilter(const plumacode::FolderFilter& filter) {
    if (filter.folderExcludes == filter_.folderExcludes && filter.fileExcludes == filter_.fileExcludes) {
        filter_ = filter;
        return;
    }
    filter_ = filter;
    // Every folder listed so far is listed again; the merge drops and adds what changed.
    std::vector<Node*> pending;
    if (top_) pending.push_back(top_.get());
    while (!pending.empty()) {
        Node* node = pending.back();
        pending.pop_back();
        if (node->state != Node::Listed) continue;
        list(node);
        for (const auto& child : node->children)
            if (child->isDir) pending.push_back(child.get());
    }
}

QModelIndex FileTreeModel::index(const QString& path) const {
    Node* node = find(path);
    return node && node != top_.get() ? indexOf(node) : QModelIndex();
}

QString FileTreeModel::filePath(const QModelIndex& index) const {
    const Node* node = nodeOf(index);
    return node ? pathOf(node) : root_;
}

bool FileTreeModel::isDir(const QModelIndex& index) const {
    const Node* node = nodeOf(index);
    return node && node->isDir;
}

void FileTreeModel::load(const QString& path) {
    loading_ = path;
    continueLoad();
}

bool FileTreeModel::refresh(const QString& folder) {
    Node* node = find(folder);
    if (!node || !node->isDir || node->state != Node::Listed) return false;
    list(node);
    return true;
}

void FileTreeModel::continueLoad() {
    if (loading_.isEmpty()) return;
    const QString path = loading_;
    auto done = [this, path] {
        loading_.clear();
        emit pathLoaded(path);
    };
    if (!top_ || path == root_ || !path.startsWith(root_ + u'/')) return done();
    Node* node = top_.get();
    const QStringList names = path.mid(root_.size() + 1).split(u'/', Qt::SkipEmptyParts);
    for (const QString& name : names) {
        if (node->state != Node::Listed) {
            if (node->state == Node::Unlisted) list(node);
            return;  // goes on when it is listed
        }
        const auto it = std::find_if(node->children.begin(), node->children.end(),
                                     [&name](const auto& child) { return child->name == name; });
        if (it == node->children.end()) return done();  // not there (any more)
        node = it->get();
    }
    done();
}

FileTreeModel::Node* FileTreeModel::nodeOf(const QModelIndex& index) const {
    return index.isValid() ? static_cast<Node*>(index.internalPointer()) : nullptr;
}

FileTreeModel::Node* FileTreeModel::find(const QString& path) const {
    if (!top_) return nullptr;
    if (path == root_) return top_.get();
    if (!path.startsWith(root_ + u'/')) return nullptr;
    Node* node = top_.get();
    for (const QString& name : path.mid(root_.size() + 1).split(u'/', Qt::SkipEmptyParts)) {
        const auto it = std::find_if(node->children.begin(), node->children.end(),
                                     [&name](const auto& child) { return child->name == name; });
        if (it == node->children.end()) return nullptr;
        node = it->get();
    }
    return node;
}

QString FileTreeModel::pathOf(const Node* node) const {
    QStringList names;
    for (; node && node != top_.get(); node = node->parent) names.prepend(node->name);
    return names.isEmpty() ? root_ : root_ + u'/' + names.join(u'/');
}

QModelIndex FileTreeModel::indexOf(Node* node) const {
    return !node || node == top_.get() ? QModelIndex() : createIndex(node->row, 0, node);
}

void FileTreeModel::list(Node* node) {
    if (node->state == Node::Unlisted) node->state = Node::Listing;
    const QString path = pathOf(node);
    fileSystem_->listDirectory(path, this, [this, path, generation = generation_](QList<plumacode::FileEntry> entries,
                                                                                QString error) {
        listed(path, generation, std::move(entries), error);
    });
}

void FileTreeModel::listed(const QString& path, int generation, QList<plumacode::FileEntry> entries,
                           const QString& error) {
    if (generation != generation_) return;  // for an earlier root
    Node* node = find(path);
    if (!node || !node->isDir) return;  // gone meanwhile
    std::vector<std::unique_ptr<Node>> fresh;
    if (error.isEmpty()) {  // an unreadable folder shows as empty
        const QString base = node == top_.get() ? QString() : path.mid(root_.size() + 1) + u'/';
        fresh.reserve(size_t(entries.size()));
        for (plumacode::FileEntry& entry : entries) {
            if (excluded(base + entry.name, entry.name, entry.isDir)) continue;
            auto child = std::make_unique<Node>();
            child->name = std::move(entry.name);
            child->isDir = entry.isDir;
            child->parent = node;
            fresh.push_back(std::move(child));
        }
        std::sort(fresh.begin(), fresh.end(), [](const auto& a, const auto& b) { return before(*a, *b); });
    }
    const bool first = node->state != Node::Listed;
    merge(node, std::move(fresh));
    node->state = Node::Listed;
    if (!node->watched) {
        watcher_->addDirectory(path);
        node->watched = true;
    }
    if (first && node != top_.get() && node->children.empty()) {
        const QModelIndex index = indexOf(node);
        emit dataChanged(index, index);  // no expand arrow any more
    }
    emit directoryLoaded(path);
    if (first && node == top_.get()) emit rootLoaded();
    continueLoad();
}

// Brings `node`'s children in line with `fresh` (sorted the same way), removing and inserting
// rows only where they differ: the rows that stay keep their children and expansion.
void FileTreeModel::merge(Node* node, std::vector<std::unique_ptr<Node>> fresh) {
    const QModelIndex parent = indexOf(node);
    auto& kids = node->children;
    auto inFresh = [&fresh](const Node& kid) {
        const auto it = std::lower_bound(fresh.begin(), fresh.end(), kid,
                                         [](const std::unique_ptr<Node>& f, const Node& k) { return before(*f, k); });
        return it != fresh.end() && same(**it, kid);
    };
    // Removals, from the end, a run of consecutive rows at a time.
    for (int i = int(kids.size()) - 1; i >= 0; --i) {
        if (inFresh(*kids[size_t(i)])) continue;
        const int last = i;
        while (i > 0 && !inFresh(*kids[size_t(i - 1)])) --i;
        beginRemoveRows(parent, i, last);
        for (int k = i; k <= last; ++k) unwatch(kids[size_t(k)].get());
        kids.erase(kids.begin() + i, kids.begin() + last + 1);
        renumber(kids, size_t(i));
        endRemoveRows();
    }
    // Insertions: what is left of `kids` now appears in `fresh` in the same order.
    size_t p = 0;
    for (size_t j = 0; j < fresh.size();) {
        if (p < kids.size() && same(*kids[p], *fresh[j])) {
            ++p;
            ++j;
            continue;
        }
        size_t k = j;
        while (k < fresh.size() && !(p < kids.size() && same(*kids[p], *fresh[k]))) ++k;
        beginInsertRows(parent, int(p), int(p + (k - j) - 1));
        kids.insert(kids.begin() + std::ptrdiff_t(p), std::make_move_iterator(fresh.begin() + std::ptrdiff_t(j)),
                    std::make_move_iterator(fresh.begin() + std::ptrdiff_t(k)));
        renumber(kids, p);
        endInsertRows();
        p += k - j;
        j = k;
    }
}

void FileTreeModel::unwatch(Node* node) {
    if (!node->isDir) return;
    if (node->watched) watcher_->removeDirectory(pathOf(node));
    node->watched = false;
    for (const auto& child : node->children) unwatch(child.get());
}

bool FileTreeModel::excluded(const QString& relative, const QString& name, bool isDir) const {
    for (const QString& pattern : isDir ? filter_.folderExcludes : filter_.fileExcludes)
        if (plumacode::wildmatch(pattern, pattern.contains(u'/') ? QStringView(relative) : QStringView(name))) return true;
    return false;
}

QModelIndex FileTreeModel::index(int row, int column, const QModelIndex& parent) const {
    const Node* node = parent.isValid() ? nodeOf(parent) : top_.get();
    if (!node || column != 0 || row < 0 || size_t(row) >= node->children.size()) return {};
    return createIndex(row, 0, node->children[size_t(row)].get());
}

QModelIndex FileTreeModel::parent(const QModelIndex& index) const {
    const Node* node = nodeOf(index);
    return node ? indexOf(node->parent) : QModelIndex();
}

int FileTreeModel::rowCount(const QModelIndex& parent) const {
    if (parent.column() > 0) return 0;
    const Node* node = parent.isValid() ? nodeOf(parent) : top_.get();
    return node ? int(node->children.size()) : 0;
}

int FileTreeModel::columnCount(const QModelIndex&) const {
    return 1;
}

QVariant FileTreeModel::data(const QModelIndex& index, int role) const {
    const Node* node = nodeOf(index);
    if (!node) return {};
    if (role == Qt::DisplayRole || role == Qt::ForegroundRole || role == Qt::ToolTipRole) {
        const QString path = pathOf(node);
        const QString relative = path.size() > root_.size() ? path.mid(root_.size() + 1) : QString();
        const QChar status = node->isDir ? QChar() : status_.value(relative);
        if (role == Qt::DisplayRole) return status.isNull() ? node->name : node->name + QStringLiteral("  ") + status;
        if (role == Qt::ToolTipRole) {
            if (node->isDir && branches_.contains(relative)) return tr("Git repository, on %1").arg(branches_.value(relative));
            if (status == u'M') return tr("Modified");
            if (status == u'A') return tr("Added");
            if (status == u'U') return tr("Untracked");
            return {};
        }
        if (!status.isNull()) return status == u'M' ? modified_ : added_;
        if (node->isDir && changedDirs_.contains(relative)) return modified_;
        return {};
    }
    if (role == BranchRole || role == Qt::AccessibleDescriptionRole) {
        if (!node->isDir || branches_.isEmpty()) return {};
        const QString path = pathOf(node);
        const QString branch = branches_.value(path.size() > root_.size() ? path.mid(root_.size() + 1) : QString());
        if (role == BranchRole || branch.isEmpty()) return branch.isEmpty() ? QVariant() : QVariant(branch);
        return tr("Git repository, on %1").arg(branch);
    }
    if (role == Qt::DecorationRole) {
        // The style's plain icons: asking the system for each file's own icon is slow with
        // thousands of files.
        static const QIcon folder = QApplication::style()->standardIcon(QStyle::SP_DirIcon);
        static const QIcon file = QApplication::style()->standardIcon(QStyle::SP_FileIcon);
        return node->isDir ? folder : file;
    }
    return {};
}

void FileTreeModel::setStatus(const QHash<QString, QChar>& status, const QColor& modified, const QColor& added) {
    if (status == status_ && modified == modified_ && added == added_) return;
    status_ = status;
    modified_ = modified;
    added_ = added;
    changedDirs_.clear();
    for (auto it = status_.cbegin(); it != status_.cend(); ++it)
        for (qsizetype slash = it.key().lastIndexOf(u'/'); slash > 0; slash = it.key().lastIndexOf(u'/', slash - 1))
            changedDirs_.insert(it.key().left(slash));
    statusChanged(top_.get());
}

void FileTreeModel::statusChanged(Node* node) {
    // The rows listed so far show it again.
    if (!node || node->children.empty()) return;
    const QModelIndex parent = indexOf(node);
    emit dataChanged(index(0, 0, parent), index(int(node->children.size()) - 1, 0, parent),
                     {Qt::DisplayRole, Qt::ForegroundRole, Qt::ToolTipRole, BranchRole, Qt::AccessibleDescriptionRole});
    for (const auto& child : node->children)
        if (child->isDir) statusChanged(child.get());
}

void FileTreeModel::setBranches(const QHash<QString, QString>& branches) {
    if (branches == branches_) return;
    branches_ = branches;
    statusChanged(top_.get());
}

bool FileTreeModel::hasChildren(const QModelIndex& parent) const {
    const Node* node = parent.isValid() ? nodeOf(parent) : top_.get();
    if (!node || !node->isDir) return false;
    return node->state != Node::Listed || !node->children.empty();
}

bool FileTreeModel::canFetchMore(const QModelIndex& parent) const {
    const Node* node = parent.isValid() ? nodeOf(parent) : top_.get();
    return node && node->isDir && node->state == Node::Unlisted;
}

void FileTreeModel::fetchMore(const QModelIndex& parent) {
    if (!canFetchMore(parent)) return;
    list(parent.isValid() ? nodeOf(parent) : top_.get());
}

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "ui/SideBar.h"

#include <QAbstractFileIconProvider>
#include <QApplication>
#include <QFileSystemModel>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QSortFilterProxyModel>
#include <QStyle>
#include <QTreeView>
#include <QVBoxLayout>

#include "search/GitIgnore.h"

namespace {

// The style's plain folder and file icons: asking the system for each file's own icon is slow
// with thousands of files.
class PlainIcons : public QAbstractFileIconProvider {
public:
    QIcon icon(IconType type) const override {
        return QApplication::style()->standardIcon(type == Folder ? QStyle::SP_DirIcon : QStyle::SP_FileIcon);
    }
    QIcon icon(const QFileInfo& info) const override {
        return QApplication::style()->standardIcon(info.isDir() ? QStyle::SP_DirIcon : QStyle::SP_FileIcon);
    }
};

}  // namespace

// Leaves out the excluded folders and files, and sorts folders first.
class SideBarFilter : public QSortFilterProxyModel {
public:
    explicit SideBarFilter(QObject* parent) : QSortFilterProxyModel(parent) {}

    void configure(const QString& root, const plumacode::FolderFilter& filter) {
        root_ = root;
        filter_ = filter;
        invalidateFilter();
    }
    const plumacode::FolderFilter& filter() const { return filter_; }

protected:
    bool filterAcceptsRow(int row, const QModelIndex& parent) const override {
        const auto* model = static_cast<const QFileSystemModel*>(sourceModel());
        const QModelIndex index = model->index(row, 0, parent);
        const QString path = model->filePath(index);
        if (root_.isEmpty()) return false;
        if (!path.startsWith(root_) || (path.size() > root_.size() && path[root_.size()] != u'/'))
            return root_.startsWith(path);  // the folders above the root, down to it
        if (path.size() == root_.size()) return true;
        const QString relative = path.mid(root_.size() + 1);
        const QString name = model->fileName(index);
        const QStringList& patterns = model->isDir(index) ? filter_.folderExcludes : filter_.fileExcludes;
        for (const QString& pattern : patterns)
            if (plumacode::wildmatch(pattern, pattern.contains(u'/') ? QStringView(relative) : QStringView(name))) return false;
        return true;
    }

    bool lessThan(const QModelIndex& left, const QModelIndex& right) const override {
        const auto* model = static_cast<const QFileSystemModel*>(sourceModel());
        const bool leftDir = model->isDir(left);
        if (leftDir != model->isDir(right)) return leftDir;
        const QString a = model->fileName(left);
        const QString b = model->fileName(right);
        const int c = a.compare(b, Qt::CaseInsensitive);
        return c != 0 ? c < 0 : a < b;
    }

private:
    QString root_;
    plumacode::FolderFilter filter_ = plumacode::FolderFilter::defaults();
};

SideBar::SideBar(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    title_ = new QLabel(this);
    title_->setContentsMargins(8, 6, 8, 4);
    QFont bold = title_->font();
    bold.setBold(true);
    title_->setFont(bold);
    layout->addWidget(title_);

    model_ = new QFileSystemModel(this);
    model_->setReadOnly(true);
    model_->setFilter(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden);
    model_->setOption(QFileSystemModel::DontUseCustomDirectoryIcons);
    static PlainIcons icons;
    model_->setIconProvider(&icons);
    filter_ = new SideBarFilter(this);
    filter_->setSourceModel(model_);
    filter_->setDynamicSortFilter(true);
    filter_->sort(0);

    tree_ = new QTreeView(this);
    tree_->setModel(filter_);
    tree_->setHeaderHidden(true);
    for (int column = 1; column < model_->columnCount(); ++column) tree_->hideColumn(column);
    tree_->setUniformRowHeights(true);
    tree_->setFrameShape(QFrame::NoFrame);
    tree_->setAnimated(false);
    tree_->setIndentation(14);
    tree_->setExpandsOnDoubleClick(false);
    tree_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tree_->installEventFilter(this);
    layout->addWidget(tree_);
    connect(tree_, &QTreeView::clicked, this, &SideBar::activate);
    connect(model_, &QFileSystemModel::directoryLoaded, this, [this](const QString& path) {
        if (!root_.isEmpty() && QDir::cleanPath(path) == root_) emit rootLoaded();
    });
    setMinimumWidth(120);
}

void SideBar::setRoot(const QString& folder) {
    root_ = folder;
    title_->setText(folder.isEmpty() ? QString() : QFileInfo(folder).fileName());
    title_->setToolTip(QDir::toNativeSeparators(folder));
    filter_->configure(folder, filter_->filter());
    if (folder.isEmpty()) {
        tree_->setRootIndex(QModelIndex());
        return;
    }
    const QModelIndex source = model_->setRootPath(folder);
    tree_->setRootIndex(filter_->mapFromSource(source));
}

void SideBar::setFilter(const plumacode::FolderFilter& filter) {
    filter_->configure(root_, filter);
    if (!root_.isEmpty()) tree_->setRootIndex(filter_->mapFromSource(model_->index(root_)));
}

QModelIndex SideBar::indexOf(const QString& path) const {
    return filter_->mapFromSource(model_->index(path));
}

QString SideBar::pathOf(const QModelIndex& index) const {
    return model_->filePath(filter_->mapToSource(index));
}

void SideBar::reveal(const QString& path) {
    const QModelIndex index = indexOf(path);
    if (!index.isValid()) return;
    for (QModelIndex parent = index.parent(); parent.isValid() && parent != tree_->rootIndex(); parent = parent.parent())
        tree_->expand(parent);
    tree_->setCurrentIndex(index);
    tree_->scrollTo(index);
}

void SideBar::activate(const QModelIndex& index) {
    if (!index.isValid()) return;
    const QModelIndex source = filter_->mapToSource(index);
    if (model_->isDir(source)) tree_->setExpanded(index, !tree_->isExpanded(index));
    else emit fileActivated(model_->filePath(source));
}

bool SideBar::eventFilter(QObject* watched, QEvent* event) {
    if (watched == tree_ && event->type() == QEvent::KeyPress) {
        const auto* key = static_cast<QKeyEvent*>(event);
        if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
            activate(tree_->currentIndex());
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/SideBar.h"

#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QStyledItemDelegate>
#include <QTreeView>
#include <QVBoxLayout>

#include <functional>

#include "fs/FileSystem.h"
#include "fs/Paths.h"
#include "ui/FileTreeModel.h"

namespace {

// MR-04: a repository's folder with its branch after the name, dimmed.
class BranchDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        QStyledItemDelegate::paint(painter, option, index);
        const QString branch = index.data(FileTreeModel::BranchRole).toString();
        if (branch.isEmpty()) return;
        QStyleOptionViewItem o(option);
        initStyleOption(&o, index);
        const QStyle* style = o.widget ? o.widget->style() : QApplication::style();
        const QRect text = style->subElementRect(QStyle::SE_ItemViewItemText, &o, o.widget);
        const int margin = style->pixelMetric(QStyle::PM_FocusFrameHMargin, nullptr, o.widget) + 1;
        const int x = text.left() + margin + o.fontMetrics.horizontalAdvance(o.text) + o.fontMetrics.horizontalAdvance(QStringLiteral("  "));
        const QRect room(x, text.top(), text.right() - margin - x, text.height());
        if (room.width() < o.fontMetrics.averageCharWidth() * 3) return;
        QColor colour = o.palette.color(o.state & QStyle::State_Selected ? QPalette::HighlightedText : QPalette::Text);
        colour.setAlphaF(0.5);
        painter->save();
        painter->setPen(colour);
        painter->setFont(o.font);
        painter->drawText(room, Qt::AlignLeft | Qt::AlignVCenter,
                          o.fontMetrics.elidedText(QStringLiteral("⎇ ") + branch, Qt::ElideRight, room.width()));
        painter->restore();
    }
};

}  // namespace

SideBar::SideBar(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_StyledBackground);  // a theme's "ui" colours (ui/Chrome.h)
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    title_ = new QLabel(this);
    title_->setContentsMargins(8, 6, 8, 4);
    QFont bold = title_->font();
    bold.setBold(true);
    title_->setFont(bold);
    layout->addWidget(title_);

    model_ = new FileTreeModel(this);

    tree_ = new QTreeView(this);
    tree_->setModel(model_);
    tree_->setItemDelegate(new BranchDelegate(tree_));
    tree_->setHeaderHidden(true);
    tree_->setAccessibleName(tr("Folders"));
    tree_->setUniformRowHeights(true);
    tree_->setFrameShape(QFrame::NoFrame);
    tree_->setAnimated(false);
    tree_->setIndentation(14);
    tree_->setExpandsOnDoubleClick(false);
    tree_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tree_->installEventFilter(this);
    layout->addWidget(tree_);
    connect(tree_, &QTreeView::clicked, this, &SideBar::activate);
    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(tree_, &QTreeView::customContextMenuRequested, this, [this](const QPoint& pos) {
        const QModelIndex index = tree_->indexAt(pos);
        if (!index.isValid()) return;
        const QString path = model_->filePath(index);
        const bool folder = model_->isDir(index);
        QMenu menu(tree_);
        menu.addAction(tr("Open in &New Window"), this, [this, path, folder] { emit openInNewWindowRequested(path, folder); });
        if (inRepository(path)) menu.addAction(tr("Open in &Git"), this, [this, path] { emit openRepositoryRequested(path); });
        menu.exec(tree_->viewport()->mapToGlobal(pos));
    });
    connect(model_, &FileTreeModel::rootLoaded, this, &SideBar::rootLoaded);
    connect(model_, &FileTreeModel::pathLoaded, this, [this](const QString& path) {
        if (path == revealing_) select(std::exchange(revealing_, {}));
        if (!expanding_.isEmpty() && path == expanding_.first()) {
            expanding_.removeFirst();
            if (const QModelIndex index = indexOf(path); index.isValid()) tree_->expand(index);
            expandNext();
        }
    });
    setMinimumWidth(120);
}

void SideBar::setRoot(const QString& folder) {
    root_ = folder;
    revealing_.clear();
    expanding_.clear();
    title_->setText(folder.isEmpty() ? QString() : plumacode::paths::fileName(folder));
    title_->setToolTip(plumacode::paths::display(folder));
    // A folder on a server is listed through its connection (phase 7).
    if (plumacode::FileSystem* fs = plumacode::FileSystem::forPath(folder); !folder.isEmpty() && fs != model_->fileSystem()) {
        model_->setRoot(QString());
        model_->setFileSystem(fs);
    }
    model_->setRoot(folder);
}

void SideBar::setFilter(const plumacode::FolderFilter& filter) {
    model_->setFilter(filter);
}

QModelIndex SideBar::indexOf(const QString& path) const {
    return model_->index(path);
}

QString SideBar::pathOf(const QModelIndex& index) const {
    return model_->filePath(index);
}

void SideBar::reveal(const QString& path) {
    revealing_ = path;
    model_->load(path);  // pathLoaded() comes now if the folders are listed already
}

QStringList SideBar::expandedFolders() const {
    QStringList out;
    std::function<void(const QModelIndex&)> walk = [&](const QModelIndex& parent) {
        for (int row = 0; row < model_->rowCount(parent); ++row) {
            const QModelIndex index = model_->index(row, 0, parent);
            if (!model_->isDir(index) || !tree_->isExpanded(index)) continue;
            const QString path = model_->filePath(index);
            if (path.startsWith(root_ + u'/')) out.append(path.mid(root_.size() + 1));
            walk(index);
        }
    };
    walk(QModelIndex());
    return out;
}

void SideBar::expandFolders(const QStringList& relative) {
    expanding_.clear();
    for (const QString& r : relative)
        if (!r.isEmpty() && !r.contains(QStringLiteral(".."))) expanding_.append(root_ + u'/' + r);
    expandNext();
}

void SideBar::expandNext() {
    // One at a time: the model lists the folders down to one path at a time.
    if (!expanding_.isEmpty() && revealing_.isEmpty()) model_->load(expanding_.first());
}

void SideBar::setRepositories(const QStringList& roots, const QHash<QString, QString>& branches) {
    repositoryRoots_ = roots;
    model_->setBranches(branches);
}

bool SideBar::inRepository(const QString& path) const {
    for (const QString& root : repositoryRoots_)
        if (path == root || path.startsWith(root + u'/')) return true;
    return false;
}

void SideBar::setStatus(const QHash<QString, QChar>& status, const QColor& modified, const QColor& added) {
    model_->setStatus(status, modified, added);
}

void SideBar::select(const QString& path) {
    const QModelIndex index = indexOf(path);
    if (!index.isValid()) return;
    for (QModelIndex parent = index.parent(); parent.isValid(); parent = parent.parent()) tree_->expand(parent);
    tree_->setCurrentIndex(index);
    tree_->scrollTo(index);
}

void SideBar::activate(const QModelIndex& index) {
    if (!index.isValid()) return;
    if (model_->isDir(index)) tree_->setExpanded(index, !tree_->isExpanded(index));
    else emit fileActivated(model_->filePath(index));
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

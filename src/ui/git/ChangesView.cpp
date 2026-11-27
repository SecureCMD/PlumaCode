// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "ui/git/ChangesView.h"

#include <QApplication>
#include <QClipboard>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

using namespace plumacode;

ChangesView::ChangesView(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto* bar = new QWidget(this);
    auto* barLayout = new QHBoxLayout(bar);
    barLayout->setContentsMargins(8, 4, 4, 4);
    title_ = new QLabel(tr("Working Copy"), bar);
    QFont f = title_->font();
    f.setBold(true);
    title_->setFont(f);
    barLayout->addWidget(title_, 1);
    treeButton_ = new QToolButton(bar);
    treeButton_->setText(tr("&Tree"));
    treeButton_->setToolTip(tr("Show the files in their folders"));
    treeButton_->setCheckable(true);
    treeButton_->setAutoRaise(true);
    barLayout->addWidget(treeButton_);
    layout->addWidget(bar);

    list_ = new QTreeWidget(this);
    list_->setObjectName(QStringLiteral("gitChanges"));
    list_->setColumnCount(3);
    list_->setHeaderHidden(true);
    list_->header()->setStretchLastSection(true);
    list_->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    list_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    list_->setRootIsDecorated(false);
    list_->setUniformRowHeights(true);
    list_->setContextMenuPolicy(Qt::CustomContextMenu);
    list_->setAccessibleName(tr("Changed files"));
    layout->addWidget(list_, 1);

    connect(treeButton_, &QToolButton::toggled, this, &ChangesView::setTree);
    connect(list_, &QTreeWidget::currentItemChanged, this, &ChangesView::chosen);
    connect(list_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item) {
        const QString path = item->data(0, kPathRole).toString();
        if (!path.isEmpty()) emit openRequested(path);
    });
    connect(list_, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        QTreeWidgetItem* item = list_->itemAt(pos);
        if (!item || item->data(0, kPathRole).toString().isEmpty()) return;
        const QString path = item->data(0, kPathRole).toString();
        QMenu menu(this);
        menu.addAction(tr("&Open in the Editor"), this, [this, path] { emit openRequested(path); });
#ifdef Q_OS_MACOS
        menu.addAction(tr("Show in &Finder"), this, [this, path] { emit revealRequested(path); });
#else
        menu.addAction(tr("Show in &Folder"), this, [this, path] { emit revealRequested(path); });
#endif
        menu.addAction(tr("Copy &Path"), this, [path] { QApplication::clipboard()->setText(path); });
        menu.exec(list_->viewport()->mapToGlobal(pos));
    });
}

void ChangesView::setColours(const Theme& theme) {
    theme_ = theme;
    build();
}

void ChangesView::setTree(bool tree) {
    if (tree == tree_) return;
    tree_ = tree;
    const QSignalBlocker block(treeButton_);
    treeButton_->setChecked(tree);
    build();
}

void ChangesView::setFiles(const QList<gitparse::FileChange>& files) {
    files_ = files;
    std::stable_sort(files_.begin(), files_.end(), [](const gitparse::FileChange& a, const gitparse::FileChange& b) {
        return a.path.compare(b.path, Qt::CaseInsensitive) < 0;
    });
    title_->setText(files_.isEmpty() ? tr("Working Copy: no changes") : tr("Working Copy: %1 changed").arg(files_.size()));
    build();
}

QString ChangesView::describe(const gitparse::FileChange& file) const {
    switch (file.letter()) {
    case 'C': return tr("In conflict");
    case 'U': return tr("New, not followed by git yet");
    case 'R': return tr("Renamed from %1").arg(file.originalPath);
    case 'A': return tr("Added");
    case 'D': return tr("Deleted");
    default: return tr("Modified");
    }
}

void ChangesView::build() {
    const auto current = currentFile();
    const QSignalBlocker block(list_);
    list_->clear();
    list_->setRootIsDecorated(tree_);
    auto colour = [this](char letter) {
        const Theme::Editor& e = theme_.editor;
        switch (letter) {
        case 'A':
        case 'U': return QColor::fromRgb(e.diffAdded);
        case 'D':
        case 'C': return QColor::fromRgb(e.diffDeleted);
        default: return QColor::fromRgb(e.diffModified);
        }
    };
    QFont bold = list_->font();
    bold.setBold(true);
    QHash<QString, QTreeWidgetItem*> folders;
    std::function<QTreeWidgetItem*(const QString&)> folderItem = [&](const QString& folder) -> QTreeWidgetItem* {
        if (folder.isEmpty()) return nullptr;
        if (QTreeWidgetItem* known = folders.value(folder)) return known;
        const qsizetype slash = folder.lastIndexOf(u'/');
        QTreeWidgetItem* parent = folderItem(slash < 0 ? QString() : folder.left(slash));
        auto* item = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(list_);
        item->setText(1, slash < 0 ? folder : folder.sliced(slash + 1));
        item->setFlags(Qt::ItemIsEnabled);
        item->setExpanded(true);
        folders.insert(folder, item);
        return item;
    };
    QTreeWidgetItem* chosen = nullptr;
    for (const gitparse::FileChange& file : files_) {
        const qsizetype slash = file.path.lastIndexOf(u'/');
        const QString folder = slash < 0 ? QString() : file.path.left(slash);
        const QString name = slash < 0 ? file.path : file.path.sliced(slash + 1);
        QTreeWidgetItem* parent = tree_ ? folderItem(folder) : nullptr;
        auto* item = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(list_);
        const char letter = file.letter();
        item->setText(0, QString(QChar(letter)));
        item->setForeground(0, colour(letter));
        item->setFont(0, bold);
        item->setTextAlignment(0, Qt::AlignCenter);
        item->setText(1, name);
        if (!tree_) {
            item->setText(2, folder);
            QColor dim = list_->palette().color(QPalette::Text);
            dim.setAlphaF(0.55);
            item->setForeground(2, dim);
        }
        if (letter == 'D') {
            QFont struck = list_->font();
            struck.setStrikeOut(true);
            item->setFont(1, struck);
        }
        item->setToolTip(0, describe(file));
        item->setToolTip(1, file.path + u'\n' + describe(file));
        item->setData(0, kPathRole, file.path);
        if (current && current->path == file.path) chosen = item;
    }
    for (QTreeWidgetItem* f : std::as_const(folders)) f->setExpanded(true);
    list_->setCurrentItem(chosen);
    if (!chosen && current) {
        // Its file is no longer changed.
        emit nothingChosen();
    }
}

std::optional<gitparse::FileChange> ChangesView::currentFile() const {
    const QTreeWidgetItem* item = list_->currentItem();
    if (!item) return std::nullopt;
    const QString path = item->data(0, kPathRole).toString();
    for (const gitparse::FileChange& f : files_)
        if (f.path == path) return f;
    return std::nullopt;
}

bool ChangesView::choose(const QString& path) {
    for (QTreeWidgetItemIterator it(list_); *it; ++it) {
        if ((*it)->data(0, kPathRole).toString() == path) {
            list_->setCurrentItem(*it);
            return true;
        }
    }
    return false;
}

void ChangesView::chooseFirst() {
    for (QTreeWidgetItemIterator it(list_); *it; ++it) {
        if (!(*it)->data(0, kPathRole).toString().isEmpty()) {
            list_->setCurrentItem(*it);
            return;
        }
    }
}

void ChangesView::chosen() {
    if (const auto file = currentFile()) emit fileChosen(*file);
    else emit nothingChosen();
}

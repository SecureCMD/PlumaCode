// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QColor>
#include <QHash>
#include <QModelIndex>
#include <QString>
#include <QWidget>

#include "search/FileIndexer.h"

class FileTreeModel;
class QLabel;
class QTreeView;

// F-08: the open folder as a tree, at the left of the window. Folders come first; the
// excluded folders and files of the settings are left out (files that .gitignore ignores are
// shown, as in Sublime). The tree lists and watches only the folders that are expanded, so
// large folders open at once (FileTreeModel). A click on a folder expands it, on a file opens it.
class SideBar : public QWidget {
    Q_OBJECT

public:
    explicit SideBar(QWidget* parent = nullptr);

    void setRoot(const QString& folder);
    QString root() const { return root_; }
    // The excluded folders and files (the filter's .gitignore choice does not apply here).
    void setFilter(const plumacode::FolderFilter& filter);
    // GT-01, MR-03: the folders of the git repositories (the root itself when it is in one):
    // their menus offer "Open in Git". MR-04: the branch of each (by its path from the root),
    // after its name.
    void setRepositories(const QStringList& roots, const QHash<QString, QString>& branches);
    bool inRepository(const QString& path) const;

    QTreeView* tree() const { return tree_; }
    // The row of `path` in the tree (invalid if it is not shown, or not loaded yet).
    QModelIndex indexOf(const QString& path) const;
    QString pathOf(const QModelIndex& index) const;
    // Expands the folders down to `path` and selects it, once they are listed.
    void reveal(const QString& path);
    // WS-04: the expanded folders, relative to the root, parents first; and expanding them
    // again (each once it is listed; those that are gone are skipped).
    QStringList expandedFolders() const;
    void expandFolders(const QStringList& relative);
    // DG-12: the git status of the folder's files (FileTreeModel::setStatus()).
    void setStatus(const QHash<QString, QChar>& status, const QColor& modified, const QColor& added);

signals:
    void fileActivated(const QString& path);
    // WS-02: "Open in New Window" in a file's or folder's context menu.
    void openInNewWindowRequested(const QString& path, bool folder);
    // GT-01: "Open in Git" in the context menu (shown when the folder is in a repository).
    void openRepositoryRequested(const QString& path);
    // The root folder's entries are loaded (after setRoot()).
    void rootLoaded();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void activate(const QModelIndex& index);
    void select(const QString& path);

    QString root_;
    QStringList repositoryRoots_;
    QLabel* title_ = nullptr;
    QTreeView* tree_ = nullptr;
    FileTreeModel* model_ = nullptr;
    QString revealing_;  // the path given to reveal(), until its folders are listed
    QStringList expanding_;  // expandFolders(): absolute paths still to expand, in order
    void expandNext();
};

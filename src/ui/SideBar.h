// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QColor>
#include <QHash>
#include <QModelIndex>
#include <QPointer>
#include <QString>
#include <QWidget>

#include <functional>
#include <memory>

#include "search/FileIndexer.h"

class FileTreeModel;
class QDialog;
class QLabel;
class QMenu;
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
    // FT-01: the tree's file operations, as its context menu has them. New File and New Folder
    // ask for a name in `folder` (the new file opens); Rename asks for the new one; Delete asks
    // first (this machine's go to the Trash; a server's are gone). Each answers in its dialog,
    // which stays open on a failure, then shows what it made.
    void newFile(const QString& folder);
    void newFolder(const QString& folder);
    void rename(const QString& path);
    void remove(const QString& path);
    // FT-02: several at once (one question for all), as the selection has them.
    void remove(const QStringList& paths);
    // FT-02: the selected files and folders (one inside another selected is left out: it goes
    // with it), in the tree's order; the root never.
    QStringList selectedPaths() const;
    // FT-02: what a drag does: moves `paths` into `folder` (never over something there: those
    // are told and stay), or copies them there; a copy where the name is taken is called
    // "name copy.ext" ("name copy 2.ext"…). Duplicate is a copy into the same folder. External
    // paths (dropped from another program) are always copied.
    void move(const QStringList& paths, const QString& folder);
    void copy(const QStringList& paths, const QString& folder);
    void duplicate(const QStringList& paths);
    // FT-03: files and folders of this machine (dropped from another program) copied into a
    // folder on a server, folders with all they have (links to folders left out); a name that
    // is taken gets "copy" as copy() does.
    void upload(const QStringList& local, const QString& folder);
    // FT-03: the tree's last operations undone, the last first: a move or rename moved back,
    // what was made (new, duplicated, copied) moved to the Trash (on a server, deleted for
    // good, after asking), what went to the Trash put back. A server's deletions cannot be.
    bool canUndo() const { return !undo_.isEmpty(); }
    QString undoText() const;  // "Move", "Rename"…: what Undo would undo
    void undo();
    // The dialog asking for a name or confirming a deletion, while it is open (for the tests).
    QDialog* dialog() const { return dialog_; }
    // The context menu for `path` (the root's, for the empty space below the files).
    void fillMenu(QMenu* menu, const QString& path, bool folder);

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
    // FT-01: the tree renamed or moved `from` (a file or a folder) to `to`; deleted `path`.
    void renamed(const QString& from, const QString& to);
    void removed(const QString& path);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void activate(const QModelIndex& index);
    void select(const QString& path);
    // Shows `path` once `folder` (its folder, which the tree changed) is listed again.
    void showAfter(const QString& folder, const QString& path);
    // The paths at the end of a move or copy, the failures told together.
    void finished(const QStringList& made, const QStringList& failures, const QString& title);
    void askName(const QString& title, const QString& label, const QString& name, int selectTo,
                 std::function<void(const QString& name, std::function<void(QString error)> answer)> act);

    // FT-03: what can be undone, the last at the end.
    struct Done {
        enum Kind { Moved, Made, Trashed } kind = Moved;
        QString title;
        QList<QPair<QString, QString>> pairs;  // Moved: (from, to); Trashed: (where it was, where it is in the Trash)
        QStringList made;                      // Made
    };
    QList<Done> undo_;
    void pushUndo(Done done);
    void uploadOne(const QString& local, const QString& folder, int n, std::shared_ptr<QStringList> made,
                   std::shared_ptr<QStringList> failures, std::function<void()> next);
    void uploadInto(const QString& local, const QString& remote, std::shared_ptr<QStringList> failures, std::function<void()> next);
    void uploadBytes(const QString& local, const QString& remote, std::shared_ptr<QStringList> failures, std::function<void()> next);

    QPointer<QDialog> dialog_;
    QString showFolder_;   // showAfter()
    QString showPath_;

    QString root_;
    QStringList repositoryRoots_;
    QLabel* title_ = nullptr;
    QTreeView* tree_ = nullptr;
    FileTreeModel* model_ = nullptr;
    QString revealing_;  // the path given to reveal(), until its folders are listed
    QStringList expanding_;  // expandFolders(): absolute paths still to expand, in order
    void expandNext();
};

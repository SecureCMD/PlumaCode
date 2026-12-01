// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// GT-06: the files of the working copy that changed, each with its state (modified, added,
// deleted, renamed, not followed, in conflict) as a coloured letter, as a list or as a tree of
// folders. Choosing one shows its changes; Enter or a double click opens it in the editor (GT-08).
// GT-10: a check box per file says whether it is staged (checked), partly staged or not, as in
// Tower; clicking it, or Space on the files selected, stages or unstages them. One more box
// above the list does it for all of them.

#pragma once

#include <QWidget>

#include "core/GitParse.h"
#include "core/Theme.h"

class QCheckBox;
class QLabel;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

class ChangesView : public QWidget {
    Q_OBJECT

public:
    // GT-44: without "Show in Finder" (a repository on a server).
    void setRevealable(bool revealable) { revealable_ = revealable; }
    static constexpr int kPathRole = Qt::UserRole;

    explicit ChangesView(QWidget* parent = nullptr);

    void setFiles(const QList<plumacode::gitparse::FileChange>& files);
    void setColours(const plumacode::Theme& theme);
    void setTree(bool tree);
    bool isTree() const { return tree_; }
    // The file chosen; nullopt if none (or a folder).
    std::optional<plumacode::gitparse::FileChange> currentFile() const;
    // The files selected (several with Shift or Cmd/Ctrl); in a folder of the tree, its files.
    QList<plumacode::gitparse::FileChange> selectedFiles() const;
    // GT-10: as a click on the check box of the files selected would (tests).
    void toggleSelected();
    QCheckBox* allBox() const { return all_; }
    bool choose(const QString& path);
    // The first file shown, as Tower does when nothing is chosen yet.
    void chooseFirst();
    QTreeWidget* list() const { return list_; }

signals:
    void fileChosen(const plumacode::gitparse::FileChange& file);
    void nothingChosen();
    void openRequested(const QString& path);
    void revealRequested(const QString& path);
    // GT-10: the files `paths` into the index (`stage`) or out of it.
    void stageRequested(const QStringList& paths, bool stage);
    // GT-12: their changes thrown away (the window asks first).
    void discardRequested(const QList<plumacode::gitparse::FileChange>& files);
    // GT-40: files in conflict resolved with my side (0), theirs (1), or as they are (2).
    void resolveRequested(const QStringList& paths, int how);
    // GT-42.
    void fileHistoryRequested(const QString& path);
    void blameRequested(const QString& path);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void build();
    void chosen();
    void checked(QTreeWidgetItem* item);
    void updateAll();
    QString describe(const plumacode::gitparse::FileChange& file) const;

    QLabel* title_ = nullptr;
    QToolButton* treeButton_ = nullptr;
    QCheckBox* all_ = nullptr;
    QTreeWidget* list_ = nullptr;
    QList<plumacode::gitparse::FileChange> files_;
    plumacode::Theme theme_;
    bool tree_ = false;
    bool revealable_ = true;
};

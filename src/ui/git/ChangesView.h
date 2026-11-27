// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD
//
// GT-06: the files of the working copy that changed, each with its state (modified, added,
// deleted, renamed, not followed, in conflict) as a coloured letter, as a list or as a tree of
// folders. Choosing one shows its changes; Enter or a double click opens it in the editor (GT-08).

#pragma once

#include <QWidget>

#include "core/GitParse.h"
#include "core/Theme.h"

class QLabel;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

class ChangesView : public QWidget {
    Q_OBJECT

public:
    static constexpr int kPathRole = Qt::UserRole;

    explicit ChangesView(QWidget* parent = nullptr);

    void setFiles(const QList<plumacode::gitparse::FileChange>& files);
    void setColours(const plumacode::Theme& theme);
    void setTree(bool tree);
    bool isTree() const { return tree_; }
    // The file chosen; nullopt if none (or a folder).
    std::optional<plumacode::gitparse::FileChange> currentFile() const;
    bool choose(const QString& path);
    // The first file shown, as Tower does when nothing is chosen yet.
    void chooseFirst();
    QTreeWidget* list() const { return list_; }

signals:
    void fileChosen(const plumacode::gitparse::FileChange& file);
    void nothingChosen();
    void openRequested(const QString& path);
    void revealRequested(const QString& path);

private:
    void build();
    void chosen();
    QString describe(const plumacode::gitparse::FileChange& file) const;

    QLabel* title_ = nullptr;
    QToolButton* treeButton_ = nullptr;
    QTreeWidget* list_ = nullptr;
    QList<plumacode::gitparse::FileChange> files_;
    plumacode::Theme theme_;
    bool tree_ = false;
};

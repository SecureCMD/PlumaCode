// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD
//
// GT-01: a git repository's own window, laid out as Tower's: a tool bar at the top, the side
// bar with the branches at the left (GitSideBar), the working copy's changed files in the middle
// (ChangesView) and the chosen file's changes at the right (DiffView). One per repository.

#pragma once

#include <QMainWindow>
#include <QPointer>

#include "core/GitParse.h"
#include "core/Theme.h"

class ChangesView;
class DiffView;
class GitRepository;
class GitSideBar;
class QLabel;
class QSplitter;
class QuickPanel;

class RepositoryWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit RepositoryWindow(GitRepository* repository, QWidget* parent = nullptr);
    ~RepositoryWindow() override;

    // The window open for `repository`, if any.
    static RepositoryWindow* of(const GitRepository* repository);

    void setAppearance(const plumacode::Theme& theme, const QString& fontFamily, double fontSize);

    GitRepository* repository() const { return repository_; }
    GitSideBar* sideBar() const { return sideBar_; }
    ChangesView* changes() const { return changes_; }
    DiffView* diff() const { return diff_; }

    // GT-04: checks out a branch, asking first, when changes are in the way, whether to put
    // them in a stash and back on the other branch. From the editor's window too (GT-05).
    static void checkout(QWidget* parent, GitRepository* repository, const QString& branch, bool remote);
    // GT-05: the branches in a list to search, on `panel` (made on `window` when null).
    static void pickBranch(QWidget* window, QPointer<QuickPanel>& panel, GitRepository* repository);
    // GT-08: shows `path` in the system's file manager.
    static void reveal(const QString& path);

signals:
    // GT-08: open `path` (absolute) in the editor, at `line` (1-based; 0: where it was).
    void openRequested(const QString& path, int line);

protected:
    bool event(QEvent* event) override;

private:
    void repositoryChanged();
    void showFile(const plumacode::gitparse::FileChange& file);
    void reloadDiff();
    void cycleFocus(int step);

    QPointer<GitRepository> repository_;
    GitSideBar* sideBar_ = nullptr;
    ChangesView* changes_ = nullptr;
    DiffView* diff_ = nullptr;
    QSplitter* splitter_ = nullptr;
    QLabel* branchLabel_ = nullptr;
    QPointer<QuickPanel> picker_;
    int diffRequest_ = 0;
};

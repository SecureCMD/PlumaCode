// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// GT-03: the repository window's side bar, as Tower's: the working copy (with how many files
// changed) and the stashes; the branches, grouped in folders by their prefix ("feature/"), the
// current one marked, with how far each is ahead of and behind the branch it follows; each
// remote with its branches; the tags. A field below filters them by name. GT-04: a double
// click (or Enter) on a branch checks it out. GT-30: choosing History, a branch or a tag shows
// its history.

#pragma once

#include <QSet>
#include <QWidget>

#include <functional>

class GitRepository;
class QLineEdit;
class QMenu;
class QTreeWidget;
class QTreeWidgetItem;

class GitSideBar : public QWidget {
    Q_OBJECT

public:
    enum class Kind { Section, WorkingCopy, Stashes, Stash, Folder, Local, Remote, RemoteName, Tag, History, Reflog, Submodule, Worktree,
                      PullRequests, Actions };
    static constexpr int kKindRole = Qt::UserRole;
    static constexpr int kNameRole = Qt::UserRole + 1;

    explicit GitSideBar(QWidget* parent = nullptr);

    // Builds it again from the repository, keeping what is open and chosen.
    void update(const GitRepository& repository);
    QTreeWidget* tree() const { return tree_; }
    QLineEdit* filterField() const { return filter_; }
    // The item of a local or remote branch or tag called `name`; nullptr if there is none.
    QTreeWidgetItem* itemFor(Kind kind, const QString& name) const;
    // GT-32, GT-33: what the window adds to an item's context menu (merge, rename, delete…).
    std::function<void(QMenu* menu, Kind kind, const QString& name)> menuHook;
    // The context menu of an item, as it would show (tests).
    void fillMenu(QMenu* menu, QTreeWidgetItem* item);
    // GH-02: "Pull Requests" in the workspace, for a repository on GitHub, with how many are open
    // (-1: not known yet). Shown from the next update().
    void setPullRequests(bool shown, int open);
    // DP-01: "Actions" below it, with how many runs are not done.
    void setActions(bool shown, int active);

signals:
    void checkoutRequested(const QString& branch);
    void checkoutRemoteRequested(const QString& remoteBranch);
    void workingCopyChosen();
    // GT-30: the history of `ref` (a branch, remote branch or tag chosen; empty: "History",
    // the current branch's).
    void historyChosen(const QString& ref);
    // GT-33: a stash chosen ("stash@{0}"): its changes.
    void stashChosen(const QString& name);
    // GT-42: Reflog chosen.
    void reflogChosen();
    // GH-02: Pull Requests chosen.
    void pullRequestsChosen();
    // DP-01: Actions chosen.
    void actionsChosen();
    // GT-43: a submodule (its path from the root) or another worktree (its full path) to open.
    void submoduleOpenRequested(const QString& path);
    void worktreeOpenRequested(const QString& path);

private:
    void applyFilter();
    void activate(QTreeWidgetItem* item);
    QString keyOf(const QTreeWidgetItem* item) const;

    QTreeWidget* tree_ = nullptr;
    QLineEdit* filter_ = nullptr;
    bool built_ = false;
    bool pullRequests_ = false;
    int openPulls_ = -1;
    bool actions_ = false;
    int activeRuns_ = 0;
};

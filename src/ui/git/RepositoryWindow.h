// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// GT-01: a git repository's own window, laid out as Tower's: a tool bar at the top, the side
// bar with the branches at the left (GitSideBar), the working copy's changed files in the middle
// (ChangesView) and the chosen file's changes at the right (DiffView). One per repository.
// GT-10..GT-13: files, hunks and lines staged from there, changes discarded, and the commit
// written under the list (CommitComposer). GT-15: what git was asked and said, in a panel.

#pragma once

#include <QDateTime>
#include <QMainWindow>
#include <QPointer>

#include "core/GitParse.h"
#include "git/GitRepository.h"
#include "core/Theme.h"

class BlameView;
class ChangesView;
class CommitView;
class HistoryView;
class QStackedWidget;
class CommitComposer;
class QDockWidget;
class QPlainTextEdit;
class DiffView;
class GitRepository;
class GitSideBar;
class QLabel;
class QMenu;
class QToolButton;
class QSplitter;
class QTimer;
class QuickPanel;
class PullRequestList;
class PullRequestView;
class RunFollower;
class RunList;
class RunView;

namespace plumacode::github {
class Session;
struct Workflow;
struct PullRequest;
}  // namespace plumacode::github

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
    CommitComposer* composer() const { return composer_; }
    HistoryView* history() const { return history_; }
    CommitView* commitView() const { return commitView_; }
    // GT-30: what the middle and the right show: the working copy, or a history and a commit.
    void showWorkingCopy();
    // GT-42: the reflog, a file's history, the history of some of its lines, and its blame.
    void showReflog();
    void showFileHistory(const QString& path);
    void showLineHistory(const QString& path, int first, int last);
    BlameView* blame(const QString& path, int line);
    // GT-45: the history from a commit, with that commit shown, brought to the front.
    void showCommit(const QString& oid);
    void showHistory(const QString& ref);
    bool showingHistory() const;
    QDockWidget* activityPanel() const { return activity_; }

    // Where the window keeps its size, its columns and its options between runs (a file in the
    // editor's session folder); empty: nothing is kept. Read at once.
    void setStateFile(const QString& path);
    bool restoredGeometry() const { return restoredGeometry_; }

    // GT-14: Pull rebases instead of merging (setting "gitPullRebase"); the remotes are fetched
    // every `minutes` while the window is open (0: never; "gitAutoFetch").
    void setRemoteOptions(bool pullRebase, int autoFetchMinutes);
    // GT-14: the toolbar's Fetch, Pull and Push.
    void fetch();
    void pull();
    void push();
    QAction* fetchAction() const { return fetch_; }
    QAction* pullAction() const { return pull_; }
    QAction* pushAction() const { return push_; }
    // A fetch, pull or push running: what it is doing, and its Cancel button.
    bool remoteBusy() const { return remoteBusy_; }

    // GT-23: the Git-flow button's menu, as it would be shown now (tests), and its commands.
    QMenu* flowMenu() const { return flowMenu_; }
    QToolButton* flowButton() const { return flowButton_; }
    // GT-40: the bar above the files while a merge, rebase, cherry-pick or revert (or a
    // git-flow finish) is half done, with Continue and Abort.
    QWidget* operationBar() const { return operationBar_; }
    void continueOperation();
    void abortOperation();
    void resolveFiles(const QStringList& paths, int how);
    void flowInit();
    void flowStart(plumacode::gitflow::Kind kind);
    void flowFinish();
    void flowContinue();
    void flowAbort();

    // GT-32..GT-34: what the side bar's and the history's context menus do. Each asks what it
    // needs in a dialog (named for the tests) and says how it went.
    void fillRefMenu(QMenu* menu, int kind, const QString& name);
    void fillCommitMenu(QMenu* menu, const QString& oid);
    void newBranch(const QString& from);
    void renameBranch(const QString& name);
    void deleteBranch(const QString& name);
    void deleteRemoteBranch(const QString& remoteName);
    void deleteRemoteBranchNow(const QString& remoteName);
    void mergeIntoCurrent(const QString& ref);
    void rebaseCurrentOnto(const QString& ref);
    void setUpstream(const QString& branch, const QString& remoteName);
    void publishBranch(const QString& branch);
    void compareWithCurrent(const QString& ref);
    void createTag(const QString& at);
    void deleteTag(const QString& name);
    void pushTag(const QString& name);
    void stashChanges();
    void applyStash(const QString& name, bool pop);
    void dropStash(const QString& name);
    void cherryPick(const QString& oid);
    void revertCommit(const QString& oid);
    void resetTo(const QString& oid);

    // GH-01..GH-08: the pull requests on GitHub, when a remote is there (found from the
    // remotes; null until then).
    plumacode::github::Session* github() const { return github_; }
    QString githubRemote() const { return githubRemote_; }
    PullRequestList* pullRequestList() const { return pullList_; }
    PullRequestView* pullRequestView() const { return pullView_; }
    void showPullRequests();
    bool showingPullRequests() const;
    void signInToGitHub();
    // GH-06: a pull request of `branch` (empty: the current one), pushing it first if GitHub does
    // not have all of it.
    void newPullRequest(const QString& branch = {});
    // DP-01: GitHub Actions: the runs, and following those of a commit in the status bar.
    RunList* runList() const { return runList_; }
    RunView* runView() const { return runView_; }
    RunFollower* runFollower() const { return follower_; }
    QToolButton* actionsStatus() const { return actionsStatus_; }
    void showActions();
    bool showingActions() const;
    void followRuns(const QString& sha, const QString& branch);
    // AW-05: asks for the branch and the inputs, has GitHub run it, and follows it.
    void runWorkflow(const plumacode::github::Workflow& workflow);
    // GH-08: its branch here: the remote branch (fetched first) or, from a fork, pr/NUMBER.
    void checkoutPullRequest(const plumacode::github::PullRequest& pull);

    // GT-41: undoes the last git action of this window that can be undone (Cmd/Ctrl+Z): a
    // commit, switching branch, deleting a branch, staging, discarding, a merge.
    void undo();
    QAction* undoAction() const { return undoAction_; }
    int undoCount() const { return int(undo_.size()); }

    // GT-12: whether to ask before throwing changes away (tests answer for the person).
    static void setConfirmDiscardForTesting(bool confirm);

    // GT-04: checks out a branch, asking first, when changes are in the way, whether to put
    // them in a stash and back on the other branch. From the editor's window too (GT-05).
    static void checkout(QWidget* parent, GitRepository* repository, const QString& branch, bool remote,
                         std::function<void()> switched = {});
    // GT-05: the branches in a list to search, on `panel` (made on `window` when null).
    static void pickBranch(QWidget* window, QPointer<QuickPanel>& panel, GitRepository* repository);
    // GT-08: shows `path` in the system's file manager.
    static void reveal(const QString& path);

signals:
    // GT-08: open `path` (absolute) in the editor, at `line` (1-based; 0: where it was).
    void openRequested(const QString& path, int line);
    // GT-43: open the repository at `path` (a submodule, another worktree) in its own window.
    void openRepositoryRequested(const QString& path);

protected:
    bool event(QEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private:
    void repositoryChanged();
    void showFile(const plumacode::gitparse::FileChange& file);
    void reloadDiff();
    void cycleFocus(int step);
    void stage(const QStringList& paths, bool stage);
    void discard(const QList<plumacode::gitparse::FileChange>& files);
    void diffAction(int action, const plumacode::gitparse::FileDiff& diff, const QList<plumacode::gitparse::PatchPart>& parts);
    void commit();
    void amendToggled(bool amend);
    void addActivity(const QDateTime& when, const QStringList& arguments, bool ok, const QString& output);
    // A command failed: its message in a box, and the activity has the rest.
    void failed(const QString& what, const QString& error);
    void saveState() const;
    // GT-14: a fetch, pull or push is starting (`what` for the status bar) or has ended.
    void remoteStarted(const QString& what);
    void remoteEnded(const QString& what, const GitRepository::Outcome& outcome, const std::function<void()>& again = {});
    void updateRemoteActions();
    void updateOperationBar();
    using UndoRun = std::function<void(GitRepository* repository, GitRepository::OutcomeDone done)>;
    void pushUndo(const QString& what, UndoRun run);
    void updateUndo();
    struct UndoStep {
        QString what;
        UndoRun run;
    };
    void runPull(bool stash);
    void fillFlowMenu();
    void flowEnded(const QString& what, const GitRepository::Outcome& outcome);
    // How a command of the menus went: a note in the status bar, or a box.
    void report(const QString& what, const GitRepository::Outcome& outcome);
    void act(const QString& what, const QStringList& arguments);
    void actRemote(const QString& what, const QStringList& arguments);
    QString remoteName() const;
    // GH-01: whether a remote is on GitHub, read again when the remotes change.
    void findGitHub();
    void createPullRequest(const QString& branch, const QStringList& subjects, bool push);

    QPointer<GitRepository> repository_;
    GitSideBar* sideBar_ = nullptr;
    ChangesView* changes_ = nullptr;
    DiffView* diff_ = nullptr;
    QSplitter* splitter_ = nullptr;
    QSplitter* middle_ = nullptr;
    QStackedWidget* middleStack_ = nullptr;
    QStackedWidget* rightStack_ = nullptr;
    HistoryView* history_ = nullptr;
    CommitView* commitView_ = nullptr;
    CommitComposer* composer_ = nullptr;
    QDockWidget* activity_ = nullptr;
    QPlainTextEdit* activityText_ = nullptr;
    QString stateFile_;
    QAction* fetch_ = nullptr;
    QAction* pull_ = nullptr;
    QAction* push_ = nullptr;
    QWidget* progress_ = nullptr;
    QToolButton* flowButton_ = nullptr;
    QWidget* operationBar_ = nullptr;
    QList<UndoStep> undo_;
    QAction* undoAction_ = nullptr;
    QLabel* operationText_ = nullptr;
    QMenu* flowMenu_ = nullptr;
    QLabel* progressText_ = nullptr;
    QTimer* autoFetch_ = nullptr;
    bool pullRebase_ = false;
    bool remoteBusy_ = false;
    QString lastMessage_;  // the last commit's, while "Amend" filled it in
    bool restoredGeometry_ = false;
    QLabel* branchLabel_ = nullptr;
    QPointer<QuickPanel> picker_;
    int diffRequest_ = 0;
    plumacode::github::Session* github_ = nullptr;
    QString githubRemote_;
    QString remotesSeen_;
    PullRequestList* pullList_ = nullptr;
    PullRequestView* pullView_ = nullptr;
    RunList* runList_ = nullptr;
    RunView* runView_ = nullptr;
    RunFollower* follower_ = nullptr;
    QString followedKey_;  // follower_->stateKey() when the list was last reloaded for it
    QToolButton* actionsStatus_ = nullptr;
    QTimer* actionsStatusHide_ = nullptr;
};

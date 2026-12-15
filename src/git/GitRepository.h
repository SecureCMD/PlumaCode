// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// GT-02..GT-04, GT-07: a git repository as the repository window and the editor's status bar
// see it: its working copy's changes, branches, remote branches, tags and stashes, read again
// when the repository changes; switching branches; a file's changes. One per repository, shared
// by every window that shows it.

#pragma once

#include <QDateTime>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>

#include <functional>

#include "core/GitFlow.h"
#include "core/GitLog.h"
#include "core/GitParse.h"
#include "git/GitRunner.h"

class QFileSystemWatcher;
class QTimer;
namespace plumacode {
class FileWatcher;
}

class GitRepository : public QObject {
    Q_OBJECT

public:
    // The repository `folder` is in, found off the GUI thread: `done` gets it (shared: the same
    // object for every folder of one repository), or nullptr and why not (no repository, git
    // not installed). `program`: git's path, empty for "git" from the PATH.
    //
    // GT-44: `folder` may be on a server ("ssh://…"): then it is the server's git that runs (see
    // GitRunner), root() is "ssh://…" too, and gitDir() is the server's path.
    static void find(const QString& folder, const QString& program, QObject* context,
                     std::function<void(GitRepository*, const QString& error)> done);
    // Already found: the one at `root`, or nullptr.
    static GitRepository* at(const QString& root);
    // QA-02: who uses it (a window, a side bar's set of repositories, a blame). Once the last one
    // lets it go, or is destroyed, it goes too (with its watchers), unless it is held again
    // before the event loop turns. One never held stays, as before.
    void hold(QObject* user);
    void release(QObject* user);
    int holders() const { return int(holders_.size()); }
    // Tests: forget every repository found.
    static void forgetAllForTesting();
    // Tests: discarded files are deleted, not sent to the system's trash.
    static void setTrashForTesting(bool trash);

    QString root() const { return root_; }
    // GT-44: on a server.
    bool isRemote() const { return !destination_.isEmpty(); }
    // A file of the working copy: its full path from its path relative to the root, and back
    // (empty when `path` is not in it). Paths on servers are "ssh://…" too.
    QString filePath(const QString& relative) const;
    QString relativePath(const QString& path) const;
    // An absolute path git gave (a worktree's): on a server, "ssh://…".
    QString fullPath(const QString& absolute) const;
    // A file of the working copy as it is now (an image to compare).
    void workingFile(const QString& path, std::function<void(const QByteArray&, bool found)> done);
    QString gitDir() const { return gitDir_; }
    QString name() const;
    GitRunner* runner() const { return runner_; }
    void setProgram(const QString& program);

    // Read at least once since found.
    bool loaded() const { return loaded_; }
    const plumacode::gitparse::Status& status() const { return status_; }
    const QList<plumacode::gitparse::Ref>& refs() const { return refs_; }
    const QList<plumacode::gitparse::Stash>& stashes() const { return stashes_; }
    // The branch checked out; empty when HEAD is detached.
    QString branch() const { return status_.branch; }
    QString lastError() const { return lastError_; }

    // Reads it all again (soon: several calls together read once).
    void refresh();
    void refreshNow();

    // GT-04: checks out the local branch `name`. When changes in the working copy are in the
    // way: with `stash`, they are put in a stash, the branch is checked out and they are put
    // back; without it, `done` says so (blockedByChanges) and nothing changes.
    struct Outcome {
        bool ok = false;
        bool blockedByChanges = false;
        bool rejected = false;   // GT-14: a push the remote turned down (it has commits we do not)
        bool conflicts = false;  // GT-14: a pull that stopped with files in conflict
        bool cancelled = false;
        QString message;  // what went wrong, or a note (changes left in a stash)
    };
    using OutcomeDone = std::function<void(const Outcome&)>;
    void switchBranch(const QString& name, bool stash, OutcomeDone done);
    // The remote branch `remoteName` ("origin/feature/x"): the local branch that follows it is
    // checked out, or one is made that does.
    void checkoutRemote(const QString& remoteName, bool stash, OutcomeDone done);
    // The local branch that follows `remoteName`, or that has its name; empty if none.
    QString localFor(const QString& remoteName) const;

    // GT-07: how `file` differs from the last commit (the whole file, staged or not).
    struct DiffOptions {
        int context = 3;
        bool ignoreWhitespace = false;
    };
    using DiffDone = std::function<void(const QList<plumacode::gitparse::FileDiff>& diff, bool truncated, const QString& error)>;
    void diff(const plumacode::gitparse::FileChange& file, const DiffOptions& options, DiffDone done);
    // GT-11: a file's changes as the window shows them: what is staged (the index against
    // HEAD) and what is not (the working copy against the index; a file git does not follow
    // yet: all of it). A file in conflict: against HEAD, as not staged.
    struct FileChanges {
        QList<plumacode::gitparse::FileDiff> staged;
        QList<plumacode::gitparse::FileDiff> unstaged;
        bool truncated = false;
        QString error;
    };
    void changes(const plumacode::gitparse::FileChange& file, const DiffOptions& options,
                 std::function<void(const FileChanges&)> done);
    // A file's bytes in the last commit (empty if it is not there).
    void headVersion(const QString& path, std::function<void(const QByteArray&, bool found)> done);

    // Above this, a diff is shown cut (GT-07).
    static constexpr qsizetype kMaxDiffBytes = 8 * 1024 * 1024;

    // GT-30: a page of the history.
    struct LogQuery {
        QString ref;          // a branch, tag or commit; empty: HEAD
        bool all = false;     // every branch, remote branch and tag
        int skip = 0;
        int count = 300;
        QString grep;         // in the message (any case)
        QString author;       // in the author's name or address
        QString path;         // commits that changed it (following renames when it is a file)
        bool reflog = false;  // GT-42: where HEAD has been, newest first
        QString lines;        // GT-42: "12,12:src/a.cpp": the commits that changed those lines
        bool operator==(const LogQuery&) const = default;
    };
    using LogDone = std::function<void(const QList<plumacode::gitlog::Commit>& commits, const QString& error)>;
    void log(const LogQuery& query, LogDone done);
    // GT-31: a commit: its whole message, who committed it and when, and its changes against
    // its first parent (all of it for a first commit).
    struct CommitDetail {
        plumacode::gitlog::Commit commit;
        QString message;
        QString committer;
        qint64 commitDate = 0;
        QList<plumacode::gitparse::FileDiff> diff;
        bool truncated = false;
        QString error;
    };
    void commitDetail(const QString& oid, const DiffOptions& options, std::function<void(const CommitDetail&)> done);

    // GT-32..GT-34: a command that changes the repository (branch, tag, stash, merge, rebase,
    // cherry-pick, revert, reset…), with git's answer read as for the others.
    void run(const QStringList& arguments, OutcomeDone done);
    // The same for one that talks to a remote (pushing a tag, deleting a remote branch).
    void runRemote(const QStringList& arguments, OutcomeDone done, GitRunner::Progress progress = {});
    // A cherry-pick or revert stopped half way.
    bool picking() const;

    // GT-41: what undoing needs. The index as a tree object (empty if it cannot be written:
    // files in conflict), to put back with restoreIndex().
    void snapshotIndex(std::function<void(const QString& tree)> done);
    void restoreIndex(const QString& tree, OutcomeDone done);
    // Files of the working copy kept as git objects before they are thrown away; a file that
    // is not there is kept as "not there".
    struct SavedFile {
        QString path;
        QString blob;  // empty: there was no file
    };
    void saveFiles(const QStringList& paths, std::function<void(const QList<SavedFile>&)> done);
    void restoreFiles(const QList<SavedFile>& files, std::function<void(bool ok, const QString& error)> done);
    // How an action is undone, given the repository.
    using UndoRunFactory = std::function<void(GitRepository* repository, OutcomeDone done)>;

    // GT-40: what is half done in the working copy, if anything.
    enum class Operation { None, Merge, Rebase, CherryPick, Revert };
    Operation operation() const;
    // Goes on with it (its conflicts resolved and staged): the merge's commit, the rebase's next
    // commit…; or gives it up, back to how it was before.
    void continueOperation(OutcomeDone done);
    void abortOperation(OutcomeDone done);
    // A file in conflict resolved: with my side, with theirs (a side that deleted it deletes it),
    // or as it is in the working copy now. Then staged. During a rebase "mine" is the commit
    // being put on top, which git calls "theirs".
    enum class Resolution { Mine, Theirs, AsIs };
    void resolve(const QStringList& paths, Resolution resolution, std::function<void(bool ok, const QString& error)> done);

    // GT-42: who changed each line of `path` (relative to the root) last, as it is in the
    // working copy.
    void blame(const QString& path, std::function<void(const QList<plumacode::gitparse::BlameLine>&, const QString& error)> done);
    // GT-43: the submodules and the worktrees, read with the rest.
    const QList<plumacode::gitparse::Submodule>& submodules() const { return submodules_; }
    const QList<plumacode::gitparse::Worktree>& worktrees() const { return worktrees_; }

    // GT-14: the remotes ("origin"…), read with the rest.
    const QStringList& remotes() const { return remotes_; }
    // Fetches every remote (pruning remote branches deleted there). `ask`: git may ask for a
    // password (false for the fetch in the background: then it fails instead).
    void fetch(bool ask, OutcomeDone done, GitRunner::Progress progress = {});
    // Brings the remote branch the current one follows into it: merging, or with `rebase`
    // rebasing on it. Changes in the way: as switchBranch() (`stash`).
    void pull(bool rebase, bool stash, OutcomeDone done, GitRunner::Progress progress = {});
    // Sends the current branch to the remote branch it follows; one that follows none is
    // published on `origin` (or the only remote) and follows it from then on.
    void push(OutcomeDone done, GitRunner::Progress progress = {});
    // Stops the fetch, pull or push running.
    void cancel();

    // GT-20..GT-23: git-flow. Its configuration, read with the rest.
    const plumacode::gitflow::Config& flowConfig() const { return flowConfig_; }
    // Writes the configuration; makes the development branch from production if it is missing,
    // and checks it out.
    void flowInit(const plumacode::gitflow::Config& config, OutcomeDone done);
    // A new feature, release or hotfix branch from its base, checked out.
    void flowStart(plumacode::gitflow::Kind kind, const QString& name, OutcomeDone done);
    // GT-22: finishes it (gitflow::finishSteps()). When a merge stops with conflicts (or a step
    // fails half way), what is left is kept: flowStopped() says so, and flowContinue() goes on
    // once the conflicts are resolved, or flowAbort() gives up.
    void flowFinish(plumacode::gitflow::Kind kind, const QString& name, const plumacode::gitflow::FinishOptions& options,
                    OutcomeDone done, GitRunner::Progress progress = {});
    // What stopped (e.g. "Finish feature tabs"), or empty.
    QString flowStopped() const;
    void flowContinue(OutcomeDone done, GitRunner::Progress progress = {});
    void flowAbort(OutcomeDone done);
    // A merge or rebase in progress (from git-flow or not).
    bool merging() const;
    bool rebasing() const;

    // What the commands that change the repository report: ok, or git's message.
    using Done = std::function<void(bool ok, const QString& error)>;

    // GT-10: stages the files `paths` as they are in the working copy (new, changed or
    // deleted), or takes them out of the index (as in HEAD again; before the first commit,
    // not followed).
    void stage(const QStringList& paths, Done done);
    void unstage(const QStringList& paths, Done done);
    // GT-11, GT-12: applies `patch` (gitparse::buildPatch) to the index (`cached`) or to the
    // working copy, forward or in reverse.
    void applyPatch(const QByteArray& patch, bool cached, bool reverse, Done done);
    // GT-12: the files back as in HEAD, staged changes too. Files git does not follow, and
    // files new in the index, go to the system's trash.
    void discard(const QList<plumacode::gitparse::FileChange>& files, Done done);

    // GT-13: a commit of what is staged with `message`; `amend`: replacing the last one. The
    // repository's hooks run; when one stops the commit, `error` is what it printed.
    void commit(const QString& message, bool amend, Done done);
    // The last commit's message (to amend it); empty before the first commit.
    void lastCommitMessage(std::function<void(const QString&)> done);

    // GT-15: what git was asked to do and answered, newest last (the last 200).
    struct Activity {
        QDateTime when;
        QStringList arguments;
        GitRunner::Result result;
        bool write = false;
    };
    const QList<Activity>& activity() const { return activity_; }

signals:
    // Read again: the status, the branches, or both.
    void changed();
    void activityAdded(const GitRepository::Activity& activity);

private:
    GitRepository(const QString& root, const QString& gitDir, const QString& commonDir, const QString& program);
    void watch();
    // Runs `args` (through runner_->remote() when `progress` or `remote`); when changes in the
    // working copy are in the way and `stash`, puts them in a stash around it.
    // GT-22: runs `steps` from the first, keeping what is left in flowStateFile() when one fails.
    void runSteps(const QString& title, QList<plumacode::gitflow::Step> steps, OutcomeDone done, GitRunner::Progress progress);
    QString flowStateFile() const;
    QByteArray readFlowState() const;
    // Empty: no state (the file goes).
    void writeFlowState(const QByteArray& bytes);
    // A file in the git folder (on a server: "ssh://…").
    QString gitPath(const QString& name) const;
    // Whether a file of the git folder is there; on a server, as it was when last read.
    bool exists(const QString& path) const;
    // Which of `relative` (paths of the working copy) are there: files, and anything.
    void existing(const QStringList& relative, std::function<void(const QSet<QString>& files, const QSet<QString>& any)> done);
    // Files of the working copy deleted (here, to the system's trash); `failed`: those that
    // could not be.
    void removeFiles(const QStringList& relative, std::function<void(const QStringList& failed)> done);
    void withStash(const QStringList& args, bool stash, bool remote, GitRunner::Progress progress, OutcomeDone done);

    QString root_;
    QSet<QObject*> holders_;
    QString gitDir_;
    QString commonDir_;
    QString destination_;  // GT-44: the server's, for a repository on one
    QString serverRoot_;
    plumacode::FileWatcher* remoteWatcher_ = nullptr;
    QSet<QString> present_;  // GT-44: the files of the git folder that say what is half done
    QByteArray flowState_;   // GT-44: flowStateFile(), as last read or written
    GitRunner* runner_ = nullptr;
    QFileSystemWatcher* watcher_ = nullptr;
    QTimer* refreshTimer_ = nullptr;
    plumacode::gitparse::Status status_;
    QList<plumacode::gitparse::Ref> refs_;
    QList<plumacode::gitparse::Stash> stashes_;
    QStringList remotes_;
    QList<plumacode::gitparse::Submodule> submodules_;
    QList<plumacode::gitparse::Worktree> worktrees_;
    plumacode::gitflow::Config flowConfig_;
    QString lastError_;
    QList<Activity> activity_;
    bool loaded_ = false;
    int reading_ = 0;
    bool again_ = false;
};

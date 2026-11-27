// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD
//
// GT-02..GT-04, GT-07: a git repository as the repository window and the editor's status bar
// see it: its working copy's changes, branches, remote branches, tags and stashes, read again
// when the repository changes; switching branches; a file's changes. One per repository, shared
// by every window that shows it.

#pragma once

#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>

#include <functional>

#include "core/GitParse.h"

class GitRunner;
class QFileSystemWatcher;
class QTimer;

class GitRepository : public QObject {
    Q_OBJECT

public:
    // The repository `folder` is in, found off the GUI thread: `done` gets it (shared: the same
    // object for every folder of one repository), or nullptr and why not (no repository, git
    // not installed). `program`: git's path, empty for "git" from the PATH.
    static void find(const QString& folder, const QString& program, QObject* context,
                     std::function<void(GitRepository*, const QString& error)> done);
    // Already found: the one at `root`, or nullptr.
    static GitRepository* at(const QString& root);
    // Tests: forget every repository found.
    static void forgetAllForTesting();

    QString root() const { return root_; }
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
    // A file's bytes in the last commit (empty if it is not there).
    void headVersion(const QString& path, std::function<void(const QByteArray&, bool found)> done);

    // Above this, a diff is shown cut (GT-07).
    static constexpr qsizetype kMaxDiffBytes = 8 * 1024 * 1024;

signals:
    // Read again: the status, the branches, or both.
    void changed();

private:
    GitRepository(const QString& root, const QString& gitDir, const QString& commonDir, const QString& program);
    void watch();
    void switchWith(const QStringList& args, bool stash, OutcomeDone done);

    QString root_;
    QString gitDir_;
    QString commonDir_;
    GitRunner* runner_ = nullptr;
    QFileSystemWatcher* watcher_ = nullptr;
    QTimer* refreshTimer_ = nullptr;
    plumacode::gitparse::Status status_;
    QList<plumacode::gitparse::Ref> refs_;
    QList<plumacode::gitparse::Stash> stashes_;
    QString lastError_;
    bool loaded_ = false;
    int reading_ = 0;
    bool again_ = false;
};

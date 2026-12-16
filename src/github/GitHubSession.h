// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// GH-01..GH-08: a repository's pull requests as one account sees them: finding the account,
// the list, all of one pull request at once, and what can be done with it (comment, close and
// reopen, open one, review, merge). What the repository window's views ask.

#pragma once

#include <QObject>
#include <QPointer>

#include <functional>

#include "github/GitHub.h"
#include "github/GitHubActions.h"
#include "github/GitHubClient.h"

namespace plumacode::github {

class Session : public QObject {
    Q_OBJECT

public:
    enum class State { Looking, SignedOut, Ready };

    explicit Session(const Repo& repo, QObject* parent = nullptr);

    const Repo& repo() const { return repo_; }
    State state() const { return state_; }
    QString login() const { return login_; }
    Client* client() const { return client_; }
    // Where the token came from ("gh", "git", "environment", "signin").
    QString tokenSource() const { return source_; }

    // Looks for the account (GH-01): Ready, or SignedOut with nothing found.
    void connectAccount();
    // A token given by the person (pasted, or from signing in with a code): checked with
    // GitHub, kept for this run and, with `keep`, in git's credential helper. `done` says why
    // not, or how it went with keeping it (`kept`).
    void useToken(const QString& token, bool keep, std::function<void(const Error& error, bool kept)> done);
    // Forgets the token in this run.
    void signOut();

    using PullsDone = std::function<void(const QList<PullRequest>& pulls, const Error& error)>;
    // "open", "closed" or "all", newest first.
    void pulls(const QString& state, PullsDone done);
    // The checks of each commit (GH-02's column): `done` once per commit.
    void checksOf(const QString& sha, std::function<void(const QList<CheckRun>& runs)> done);

    struct Detail {
        PullRequest pull;
        QList<Comment> comments;
        QList<Review> reviews;
        QList<Comment> reviewComments;
        QList<Thread> threads;
        QList<Event> events;
        QList<Commit> commits;
        QList<File> files;
        QList<CheckRun> checks;
        QList<Entry> conversation;
    };
    using DetailDone = std::function<void(const Detail& detail, const Error& error)>;
    void detail(int number, DetailDone done);

    // GH-09: only the threads on the code (with whether each is resolved), for the editor.
    using ThreadsDone = std::function<void(const QList<Thread>& threads, const Error& error)>;
    void threads(int number, ThreadsDone done);

    using PullDone = std::function<void(const PullRequest& pull, const Error& error)>;
    using CommentDone = std::function<void(const Comment& comment, const Error& error)>;
    using ErrorDone = std::function<void(const Error& error)>;

    // GH-04.
    void comment(int number, const QString& body, CommentDone done);
    void reply(int number, qint64 commentId, const QString& body, CommentDone done);
    void editComment(const Comment& comment, const QString& body, CommentDone done);
    void deleteComment(const Comment& comment, ErrorDone done);
    // GH-05: closes (open false) or reopens it.
    void setOpen(int number, bool open, PullDone done);

    // GH-06.
    struct NewPull {
        QString head;  // the branch
        QString base;
        QString title;
        QString body;
        bool draft = false;
        QStringList reviewers;
        QStringList labels;
    };
    void create(const NewPull& pull, PullDone done);
    // The repository's branches on GitHub and its default one; and how it merges.
    struct RepoInfo {
        QString defaultBranch;
        QStringList branches;
        bool allowMerge = true;
        bool allowSquash = true;
        bool allowRebase = true;
        bool deleteBranchOnMerge = false;
        bool canPush = false;
    };
    void repoInfo(std::function<void(const RepoInfo& info, const Error& error)> done);
    // The open pull request of `branch` (head), if any: `done` with number 0 if none.
    void pullOfBranch(const QString& branch, PullDone done);

    // GH-07: a review with comments on lines.
    struct DraftComment {
        QString path;
        int line = 0;       // the last line
        int startLine = 0;  // several lines: the first (0: one line)
        QString side;       // "RIGHT" or "LEFT"
        QString body;
    };
    // `event`: "APPROVE", "REQUEST_CHANGES" or "COMMENT".
    void submitReview(int number, const QString& commitId, const QString& event, const QString& body,
                      const QList<DraftComment>& comments, ErrorDone done);
    void resolveThread(const QString& threadId, bool resolve, ErrorDone done);
    // GH-08: "merge", "squash" or "rebase"; `sha`: what was seen (GitHub refuses if the head moved).
    // `done` gets the commit the merge made on the base (DP-01 follows its runs).
    using MergeDone = std::function<void(const QString& mergeSha, const Error& error)>;
    void merge(int number, const QString& method, const QString& title, const QString& message, const QString& sha, MergeDone done);
    void deleteBranch(const QString& branch, ErrorDone done);
    void markReady(const QString& nodeId, ErrorDone done);

    // DP-01: GitHub Actions. The runs, newest first (at most 30), of a commit (`sha`), else of a
    // branch, else all of them.
    // AW-01: only those of workflow `workflowId` when it is not 0.
    using RunsDone = std::function<void(const QList<WorkflowRun>& runs, const Error& error)>;
    void runs(const QString& sha, const QString& branch, RunsDone done, qint64 workflowId = 0);
    // AW-04: `attempt` 0 is the latest.
    using RunDone = std::function<void(const WorkflowRun& run, const Error& error)>;
    void run(qint64 id, RunDone done, int attempt = 0);
    // AW-01: the repository's workflows, by name.
    using WorkflowsDone = std::function<void(const QList<Workflow>& workflows, const Error& error)>;
    void workflows(WorkflowsDone done);
    // DP-02: the deployments of a commit, each with its latest status.
    using DeploymentsDone = std::function<void(const QList<Deployment>& deployments, const Error& error)>;
    void deployments(const QString& sha, DeploymentsDone done);
    // A run's jobs (of its latest attempt), with their steps.
    using JobsDone = std::function<void(const QList<WorkflowJob>& jobs, const Error& error)>;
    void jobs(qint64 runId, JobsDone done, int attempt = 0);
    // DP-04: a job's log (plain text, once it is done); running a run's failed jobs again;
    // cancelling a run.
    using LogDone = std::function<void(const QByteArray& log, const Error& error)>;
    void jobLog(qint64 jobId, LogDone done);
    void rerunFailed(qint64 runId, ErrorDone done, bool debug = false);
    // AW-02, AW-03: all its jobs again; one job again (with what it needs).
    void rerunAll(qint64 runId, ErrorDone done, bool debug = false);
    void rerunJob(qint64 jobId, ErrorDone done, bool debug = false);
    void cancelRun(qint64 runId, ErrorDone done);
    // AW-05: running a workflow by hand: its file on a branch, the repository's branches, the
    // commit a branch is at, and the order (`inputs`: name → value, as text).
    using TextDone = std::function<void(const QString& text, const Error& error)>;
    void fileAt(const QString& path, const QString& ref, TextDone done);
    using BranchesDone = std::function<void(const QStringList& branches, const Error& error)>;
    void branches(BranchesDone done);
    void branchHead(const QString& branch, TextDone done);
    void dispatch(qint64 workflowId, const QString& ref, const QJsonObject& inputs, ErrorDone done);

signals:
    void stateChanged();

private:
    void ready(const QString& login);
    // GitHub turned the token down: forget it, say so.
    bool handle(const Error& error);
    // A POST that only says whether it went (`debug`: with the runner's debug logging).
    void post(const QString& path, bool debug, ErrorDone done);

    Repo repo_;
    State state_ = State::Looking;
    QString login_;
    QString source_;
    Client* client_ = nullptr;
};

}  // namespace plumacode::github

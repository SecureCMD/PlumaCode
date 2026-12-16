// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// GH-01..GH-08: a repository's pull requests on GitHub, as the repository window shows them.
// This part has no network: the repository a remote is on, what GitHub's REST API answers
// (read into plain structs), and a pull request's conversation in the order it happened.

#pragma once

#include <QDateTime>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace plumacode::github {

// A repository on github.com or on a GitHub Enterprise server.
struct Repo {
    QString host;   // "github.com", "github.example.com"
    QString owner;
    QString name;

    bool isDotCom() const { return host == QLatin1String("github.com"); }
    // Where its REST API is: https://api.github.com, or https://HOST/api/v3.
    QString apiBase() const;
    // Its GraphQL endpoint.
    QString graphqlUrl() const;
    // https://github.com/OWNER/NAME
    QString webUrl() const;
    QString fullName() const { return owner + u'/' + name; }
    bool operator==(const Repo&) const = default;
};

// The repository of a remote's URL, if it is on GitHub: "git@github.com:o/r.git",
// "https://github.com/o/r", "ssh://git@github.com/o/r.git", "https://user@github.com/o/r.git";
// a GitHub Enterprise host is one whose name has "github" in it ("github.example.com"), and an
// SSH alias for github.com ("github.com-work") is github.com.
std::optional<Repo> parseRemoteUrl(const QString& url);

// From `git remote -v`: the repository of "origin", or else of the first remote on GitHub;
// `remote` gets its name.
std::optional<Repo> repoOfRemotes(const QString& remoteVerbose, QString* remote = nullptr);
// The same from `git config --get-regexp '^remote\..*\.url$'` ("remote.origin.url URL"): the URLs
// as configured, not as url.*.insteadOf rewrites them.
std::optional<Repo> repoOfConfig(const QString& remoteUrls, QString* remote = nullptr);

struct PullRequest {
    int number = 0;
    QString nodeId;    // GraphQL
    QString title;
    QString body;      // Markdown
    QString state;     // "open" or "closed"
    bool draft = false;
    bool merged = false;
    QString author;
    QString headRef;   // the branch, "feature/x"
    QString headSha;
    QString headRepo;  // "owner/name": another one for a pull request from a fork
    QString headCloneUrl;
    QString baseRef;
    QDateTime created;
    QDateTime updated;
    QDateTime closed;
    QDateTime mergedAt;
    QString mergedBy;
    int comments = 0;        // on the conversation
    int reviewComments = 0;  // on the code
    int commits = 0;
    int additions = 0;
    int deletions = 0;
    int changedFiles = 0;
    std::optional<bool> mergeable;  // null: GitHub is still working it out
    QString mergeableState;         // "clean", "dirty" (conflicts), "blocked", "behind", "unstable"…
    QStringList labels;
    QStringList requestedReviewers;
    QString url;  // on the web

    bool isOpen() const { return state == QLatin1String("open"); }
};

PullRequest parsePull(const QJsonObject& json);
QList<PullRequest> parsePulls(const QJsonArray& json);

// A comment on the conversation or on a line of the code (a review comment).
struct Comment {
    qint64 id = 0;
    QString nodeId;
    QString author;
    QString body;
    QDateTime created;
    QDateTime updated;
    QString url;
    bool onCode = false;
    // A comment on the code:
    QString path;
    int line = 0;       // in the file (0: GitHub no longer finds it in the diff: outdated)
    int startLine = 0;  // a comment on several lines: the first
    QString side;       // "RIGHT" (the new version) or "LEFT"
    QString diffHunk;   // the end of the hunk, up to the line
    qint64 inReplyTo = 0;
    qint64 reviewId = 0;
    int originalLine = 0;
};

Comment parseComment(const QJsonObject& json, bool onCode);
QList<Comment> parseComments(const QJsonArray& json, bool onCode);

struct Review {
    qint64 id = 0;
    QString author;
    QString state;  // "APPROVED", "CHANGES_REQUESTED", "COMMENTED", "DISMISSED", "PENDING"
    QString body;
    QDateTime submitted;
    QString url;
};

QList<Review> parseReviews(const QJsonArray& json);

// What happened to the pull request: "closed", "reopened", "merged", "head_ref_force_pushed",
// "ready_for_review", "convert_to_draft", "review_requested", "head_ref_deleted"…
struct Event {
    QString kind;
    QString actor;
    QDateTime when;
    QString detail;  // review_requested: whom; merged: the commit
};

QList<Event> parseEvents(const QJsonArray& json);

struct Commit {
    QString sha;
    QString message;
    QString author;  // the GitHub login, or the name in the commit
    QDateTime date;
};

QList<Commit> parseCommits(const QJsonArray& json);

struct File {
    QString path;
    QString previousPath;  // renamed
    QString status;        // "added", "removed", "modified", "renamed"…
    int additions = 0;
    int deletions = 0;
    QByteArray patch;      // the hunks ("@@ … @@" on); empty for a binary or too big a file
};

QList<File> parseFiles(const QJsonArray& json);
// A file's patch as `git diff` would print it, for gitparse::parseDiff().
QByteArray unifiedDiff(const File& file);

struct CheckRun {
    QString name;
    QString status;      // "queued", "in_progress", "completed"
    QString conclusion;  // "success", "failure", "neutral", "cancelled", "skipped", "timed_out"…
    QString url;
};

QList<CheckRun> parseCheckRuns(const QJsonObject& json);
// Commit statuses (the older API, e.g. of external CI), as check runs.
QList<CheckRun> parseStatuses(const QJsonObject& combined);
// All of them as one: "success", "failure", "pending" or "" (none).
QString overallChecks(const QList<CheckRun>& runs);

// A conversation on the code: a comment on some lines and its replies.
struct Thread {
    QList<Comment> comments;  // the first starts it
    QString nodeId;           // GraphQL, to resolve it
    bool resolved = false;
    bool outdated() const { return !comments.isEmpty() && comments.first().line == 0; }
};

// The pull request's threads on the code, in the order they were started.
QList<Thread> threadsOf(const QList<Comment>& reviewComments);
// GraphQL's reviewThreads (nodes with id, isResolved and their first comment's databaseId):
// each thread's id and whether it is resolved.
void applyThreadStates(QList<Thread>& threads, const QJsonArray& nodes);

// GH-03: what the conversation shows, in order.
struct Entry {
    enum class Kind { Comment, Review, Thread, Event, Commits };
    Kind kind = Kind::Comment;
    QDateTime when;
    Comment comment;          // Comment
    Review review;            // Review (with its threads after it, as entries)
    Thread thread;            // Thread
    Event event;              // Event
    QList<Commit> commits;    // Commits: one after another, without anything between them
};

// Comments, reviews (each followed by the threads it started; a review with nothing to say,
// only replies, is left out), events and commits by date. Threads not in a review (they are
// always) go by their first comment's date.
QList<Entry> conversation(const QList<Comment>& comments, const QList<Review>& reviews, const QList<Thread>& threads,
                          const QList<Event>& events, const QList<Commit>& commits);

// The URL of the next page in a "Link" header, or empty.
QString nextPage(const QByteArray& link);

// GH-06: the base a pull request of `branch` goes to with git-flow (feature → develop,
// release and hotfix → main), among `branches` of the remote; else `fallback` (the
// repository's default branch).
QString proposedBase(const QString& branch, const QStringList& branches, const QString& develop, const QString& production,
                     const QString& featurePrefix, const QString& fallback);
// The title a pull request of `branch` takes: the one commit's subject, or the branch's name
// made into words ("feature/dark-mode" → "Dark mode").
QString proposedTitle(const QString& branch, const QStringList& subjects);

}  // namespace plumacode::github

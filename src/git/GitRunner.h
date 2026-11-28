// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD
//
// GT-02: runs the system's git for the repository window, never blocking the window. Reads
// (status, branches, diffs) run side by side; a read started under a key replaces the one still
// running under it. Commands that change the repository run one at a time, in order.

#pragma once

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <functional>

#include <QProcess>

class GitRunner : public QObject {
    Q_OBJECT

public:
    struct Result {
        bool started = false;  // false: git could not run (not installed, `program` wrong)
        int exitCode = -1;
        bool cancelled = false;  // cancel() stopped it
        QByteArray out;
        QByteArray err;
        bool ok() const { return started && exitCode == 0; }
        // stderr as one message (git's "fatal: "/"error: " prefixes kept: they say what failed).
        QString message() const;
    };
    using Done = std::function<void(const Result&)>;
    // GT-14: what a command that talks to a remote is doing ("Receiving objects: 45% (450/1000)").
    using Progress = std::function<void(const QString& line)>;

    // `program`: git's path, or empty for "git" from the PATH. `workTree`: where git runs.
    GitRunner(const QString& workTree, const QString& program, QObject* parent = nullptr);
    ~GitRunner() override;

    void setProgram(const QString& program);
    QString program() const;
    QString workTree() const { return workTree_; }

    // A read; `key` not empty: the read still running under the same key is dropped.
    void read(const QStringList& arguments, Done done, const QString& key = {});
    // A command that changes the repository, after the ones before it; `input`: what it reads
    // (a patch for `git apply`).
    void write(const QStringList& arguments, Done done, const QByteArray& input = {});
    // GT-14: a command that talks to a remote (fetch, pull, push), queued with the writes.
    // `progress` gets git's progress lines as they come (pass --progress). With `ask`, git may
    // ask for a user name, a password or a passphrase (through this program: see
    // remote::addGitAskpass); without it, it fails instead of asking (a fetch in the background).
    void remote(const QStringList& arguments, Done done, Progress progress, bool ask, const QByteArray& input = {});
    // Stops the command that changes the repository now running (a slow push), if any.
    void cancel();
    // `done` once the commands queued before it have run (at once if none are).
    void afterWrites(std::function<void()> done);
    bool writing() const { return writing_ != nullptr || !queue_.isEmpty(); }

    // Run to the end (tests, and the few places that need an answer now: finding a repository).
    static Result runNow(const QString& program, const QString& dir, const QStringList& arguments, int timeoutMs = 30000);
    // The options every call gets: no colours, paths as they are (not quoted), English messages.
    static QStringList baseArguments();

signals:
    // GT-15: every command, for the activity log; `write`: one that changes the repository.
    void commandFinished(const QStringList& arguments, const GitRunner::Result& result, bool write);
    void writingChanged(bool writing);

private:
    struct Pending {
        QStringList arguments;
        Done done;
        QByteArray input;
        Progress progress;
        bool ask = false;
    };
    QProcess* start(const Pending& pending, bool write);
    void next();

    QString workTree_;
    QString program_;
    QHash<QString, QPointer<QProcess>> keyed_;
    QList<Pending> queue_;
    QPointer<QProcess> writing_;
};

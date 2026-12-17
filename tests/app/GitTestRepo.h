// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// GT-NF: git repositories made for a test in a temporary folder, with the system's git: commits,
// branches and a "remote" (a bare repository beside it).

#pragma once

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

#include "git/GitRepository.h"

class GitTestRepo {
public:
    GitTestRepo() : path_(QDir(dir_.path()).filePath(QStringLiteral("work"))) {
        GitRepository::setTrashForTesting(false);  // the system's trash stays as it is
        QDir().mkpath(path_);
        git({"init", "-q", "-b", "main"});
        git({"config", "user.name", "Test"});
        git({"config", "user.email", "test@example.com"});
        git({"config", "commit.gpgsign", "false"});
        // Windows' git writes CRLF by default (core.autocrlf): the tests compare bytes.
        git({"config", "core.autocrlf", "false"});
    }
    // The repositories found stop watching its folder before it is deleted (Windows warns).
    ~GitTestRepo() { GitRepository::forgetAllForTesting(); }

    static bool available() { return !QStandardPaths::findExecutable(QStringLiteral("git")).isEmpty(); }

    QString path() const { return path_; }
    QString file(const QString& name) const { return QDir(path_).filePath(name); }

    // Runs git in the repository (or in `dir`); fails the test if it fails.
    QByteArray git(const QStringList& args, const QString& dir = {}) const {
        QProcess p;
        p.setWorkingDirectory(dir.isEmpty() ? path_ : dir);
        p.start(QStringLiteral("git"), args);
        p.waitForFinished(30000);
        if (p.exitCode() != 0) qWarning("git %s: %s", qPrintable(args.join(u' ')), p.readAllStandardError().constData());
        return p.readAllStandardOutput();
    }

    void write(const QString& name, const QByteArray& content) const {
        const QString full = file(name);
        QDir().mkpath(QFileInfo(full).absolutePath());
        QFile f(full);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(content);
    }

    QByteArray read(const QString& name) const {
        QFile f(file(name));
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    }

    void commit(const QString& name, const QByteArray& content, const QString& message) const {
        write(name, content);
        git({"add", "--", name});
        git({"commit", "-q", "-m", message});
    }

    // A bare repository as "origin", with `branches` pushed to it.
    QString addRemote(const QStringList& branches) {
        const QString bare = QDir(dir_.path()).filePath(QStringLiteral("origin.git"));
        // HEAD on main, as here: a clone of it checks main out (without -b it depends on
        // init.defaultBranch, which the CI machines do not set).
        git({"init", "-q", "--bare", "-b", "main", bare}, dir_.path());
        git({"remote", "add", "origin", bare});
        for (const QString& b : branches) git({"push", "-q", "-u", "origin", b});
        return bare;
    }

    // Another person's clone of `bare`, in a folder of its own named `name`.
    QString clone(const QString& bare, const QString& name) const {
        const QString path = QDir(dir_.path()).filePath(name);
        // Without CRLF from the start: core.autocrlf set after cloning would leave the files
        // checked out with it (Windows).
        git({"clone", "-q", "-c", "core.autocrlf=false", bare, path}, dir_.path());
        git({"config", "user.name", "Other"}, path);
        git({"config", "user.email", "other@example.com"}, path);
        git({"config", "commit.gpgsign", "false"}, path);
        git({"config", "core.autocrlf", "false"}, path);
        return path;
    }

    // QA-04: a git that writes each command's arguments, a line each, to `log()` and then runs
    // the system's (a shell script: not on Windows).
    QString loggingGit() const {
        const QString script = QDir(dir_.path()).filePath(QStringLiteral("logging-git"));
        QFile f(script);
        if (!f.open(QIODevice::WriteOnly)) return {};
        f.write("#!/bin/sh\necho \"$*\" >> '" + QFile::encodeName(log()) + "'\nexec git \"$@\"\n");
        f.close();
        f.setPermissions(f.permissions() | QFileDevice::ExeOwner | QFileDevice::ExeUser);
        return script;
    }
    QString log() const { return QDir(dir_.path()).filePath(QStringLiteral("git.log")); }
    // The commands logged so far whose arguments contain `what`.
    int logged(const QString& what) const {
        QFile f(log());
        if (!f.open(QIODevice::ReadOnly)) return 0;
        return int(QString::fromUtf8(f.readAll()).split(u'\n').filter(what).size());
    }

private:
    QTemporaryDir dir_;
    QString path_;
};

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// MR-01: the git repositories of a window's folder. A folder that is a repository's root has
// just that one, as always. A folder that is not (a folder of projects, each with its own .git)
// has those found in its subfolders, a few levels down, and the repository it is inside of, if
// it is in one. Found through the folder's file system: on a server or in WSL too.

#pragma once

#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <functional>

class GitRepository;

class RepositorySet : public QObject {
    Q_OBJECT

public:
    struct Options {
        int depth = 3;                // how many levels of subfolders are looked into; 0: none
        int max = 200;                // stops looking after this many
        QStringList folderExcludes;   // the settings' excluded folders: not looked into
        bool operator==(const Options&) const = default;
    };
    struct Entry {
        QString path;                 // as the folder names it (the folder itself: the one it is in)
        QPointer<GitRepository> repository;
    };

    explicit RepositorySet(QObject* parent = nullptr);

    // Looks for the repositories of `folder` (empty: none) in the background; nothing happens
    // if it is the folder, program and options already given.
    void setFolder(const QString& folder, const QString& program, const Options& options);
    // Looks into the subfolders again (a project cloned or removed); found ones are kept.
    void rescan();
    QString folder() const { return folder_; }

    // The folder is not a repository's root: its subfolders were looked into.
    bool several() const { return several_; }
    // Still looking (or still opening what was found).
    bool searching() const { return searching_; }
    // The repositories found, by path (the folder's own, if it is in one, first).
    const QList<Entry>& entries() const { return entries_; }
    QList<GitRepository*> repositories() const;
    // The repository `path` is in: the one found deepest above it; nullptr if none.
    GitRepository* repositoryOf(const QString& path) const;
    // Where `repository` is, as the folder names it; empty if it is not one of these.
    QString pathOf(const GitRepository* repository) const;
    // Why there is none, when the folder's own could not be looked for (git is missing…).
    QString error() const { return error_; }

    // The folders below `folder` with a .git, at most `options.depth` levels down, by path;
    // not looking inside those found. `folder` itself is not one of them.
    static void scan(const QString& folder, const Options& options, QObject* context,
                     std::function<void(const QStringList& roots)> done);

signals:
    // entries() or searching() changed.
    void changed();
    // One of them was read again (its branch, its changes).
    void repositoryChanged(GitRepository* repository);

private:
    void found(const QStringList& roots);
    void openNext();
    void add(const QString& path, GitRepository* repository);
    // QA-02: an entry let go (its repository released), and all of them.
    void letGo(const Entry& e);
    void clearEntries();
    void finishIfDone();

    QString folder_;
    QString program_;
    Options options_;
    bool configured_ = false;
    bool several_ = false;
    bool searching_ = false;
    bool scanning_ = false;
    QString error_;
    QList<Entry> entries_;
    QStringList queue_;  // found, still to open
    int opening_ = 0;
    int generation_ = 0;
};

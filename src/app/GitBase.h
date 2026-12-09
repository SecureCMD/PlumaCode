// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// DG-02, DG-14: a file's version in the index of its git repository (what `git add` left
// there), for the change marks in the margin. Read with libgit2, inside PlumaCode ("builtin"),
// or with the system's git ("system"). Blocking: call it off the GUI thread.

#pragma once

#include <QByteArray>
#include <QChar>
#include <QHash>
#include <QString>

namespace git {

enum class Backend { Builtin, System };

struct Base {
    enum class State {
        Tracked,       // `content` is the file's version in the index
        Untracked,     // in a repository, but git does not follow it
        NoRepository,  // not in a git repository
        Failed,        // git could not tell (not installed, a repository it cannot read): `reason`
    };
    State state = State::NoRepository;
    QByteArray content;
    QString gitDir;  // the repository's .git folder: its index and HEAD change with commits
    QString reason;
};

// `program`: the system's git (Backend::System); empty for "git" from the PATH.
Base indexVersion(const QString& file, Backend backend, const QString& program = {});

// DG-12: the files of the repository of `folder` that differ from the last commit, by their
// path from `folder`: 'M' modified (in the index or not), 'A' added, 'U' untracked. Empty if
// `folder` is in no repository or git cannot tell. `gitDir` receives the .git folder. Like
// `git status`, it writes to the index what it found unchanged (only the files' times).
QHash<QString, QChar> status(const QString& folder, Backend backend, const QString& program = {}, QString* gitDir = nullptr);

}  // namespace git

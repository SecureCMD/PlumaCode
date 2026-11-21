// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD
//
// DG-02, DG-14: a file's version in the index of its git repository (what `git add` left
// there), for the change marks in the margin. Read with libgit2, inside PlumaCode ("builtin"),
// or with the system's git ("system"). Blocking: call it off the GUI thread.

#pragma once

#include <QByteArray>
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

}  // namespace git

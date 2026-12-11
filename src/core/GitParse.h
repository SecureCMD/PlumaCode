// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// GT-02: what git's commands print, read into structures for the repository window: the
// working copy's state (`status --porcelain=v2`), the branches, remote branches and tags
// (`for-each-ref` with kRefsFormat), the stashes (`stash list` with kStashFormat) and unified
// diffs. No processes and no widgets here: the text comes from GitRunner.

#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace plumacode::gitparse {

// A file of the working copy that differs from HEAD, as `status --porcelain=v2` says.
struct FileChange {
    QString path;          // from the repository's root, '/' separated
    QString originalPath;  // renamed or copied: where it was
    // What changed in the index (staged) and in the working copy (not staged): '.' nothing,
    // 'M' modified, 'T' type changed, 'A' added, 'D' deleted, 'R' renamed, 'C' copied.
    char staged = '.';
    char unstaged = '.';
    bool untracked = false;
    bool conflicted = false;
    bool submodule = false;
    int similarity = 0;  // renamed or copied: how alike, 0..100

    // The one letter the list shows: 'C' conflict, 'U' untracked, 'R' renamed, 'A' added,
    // 'D' deleted, otherwise 'M'.
    char letter() const;
    bool hasStaged() const { return staged != '.'; }
    bool hasUnstaged() const { return unstaged != '.' || untracked; }
};

struct Status {
    QString oid;        // HEAD's commit; empty before the first commit
    QString branch;     // empty when HEAD is detached
    QString upstream;   // e.g. "origin/main"; empty when the branch follows none
    int ahead = 0;      // commits the branch has that its upstream does not
    int behind = 0;
    QList<FileChange> files;
};

// Reads `git status --porcelain=v2 -z --branch [--untracked-files=all]`. Nullopt if `out` is
// not that format.
std::optional<Status> parseStatus(QByteArrayView out);

// A branch, remote branch or tag.
struct Ref {
    enum class Kind { Local, Remote, Tag };
    Kind kind = Kind::Local;
    QString fullName;  // refs/heads/feature/x
    QString name;      // feature/x, origin/main, v1.0
    QString remote;    // Remote: "origin"
    QString oid;       // the commit (a tag: the commit it points to)
    bool head = false; // the branch checked out
    QString upstream;  // Local: e.g. "origin/feature/x"
    int ahead = 0;
    int behind = 0;
    bool upstreamGone = false;  // its upstream was deleted on the remote
    qint64 date = 0;   // the commit's date, seconds since 1970
    QString subject;
};

// The format to pass to `git for-each-ref --format=` for parseRefs(); with refs/heads,
// refs/remotes and refs/tags.
extern const char* const kRefsFormat;
QList<Ref> parseRefs(QByteArrayView out);

struct Stash {
    int index = 0;      // stash@{index}
    QString message;    // "WIP on main: 1234567 subject", or the one given
    qint64 date = 0;
};

// The format for `git stash list -z --format=`.
extern const char* const kStashFormat;
QList<Stash> parseStashes(QByteArrayView out);

// A unified diff.
struct DiffLine {
    enum class Kind { Context, Added, Removed };
    Kind kind = Kind::Context;
    int oldLine = 0;  // 1-based; 0 for an added line
    int newLine = 0;  // 1-based; 0 for a removed line
    QByteArray text;  // without the leading ' ', '+' or '-', nor the '\n'
    bool noNewline = false;  // "\ No newline at end of file" followed it
};

struct Hunk {
    int oldStart = 0;
    int oldCount = 0;
    int newStart = 0;
    int newCount = 0;
    QByteArray section;  // what follows the second "@@": the function it is in
    QList<DiffLine> lines;
};

struct FileDiff {
    QString oldPath;  // empty when added
    QString newPath;  // empty when deleted
    bool binary = false;
    bool renamed = false;
    bool copied = false;
    int similarity = 0;
    QString oldMode;
    QString newMode;
    QList<Hunk> hunks;

    QString path() const { return newPath.isEmpty() ? oldPath : newPath; }
    bool added() const { return oldPath.isEmpty(); }
    bool deleted() const { return newPath.isEmpty(); }
    // The lines it adds and removes.
    int addedLines() const;
    int removedLines() const;
};

// Reads `git diff` (or `git show`, `diff --no-index`) output, without colours.
QList<FileDiff> parseDiff(QByteArrayView out);

// GT-11: what to take from a diff into a patch: hunk `hunk` of the file, only its lines
// `lines` (indexes into Hunk::lines; empty: the whole hunk).
struct PatchPart {
    int hunk = 0;
    QList<int> lines;
};

// GT-11, GT-12: a patch of `parts` of `file`, for `git apply`. Forward (reverse false): applied
// to the diff's old side (`git apply --cached` stages what the parts add and remove; the lines
// not chosen are left out: an added line is dropped, a removed one stays as context). Reverse:
// for `git apply --reverse` on the diff's new side (unstaging, or discarding from the working
// copy: a line not chosen stays as it is there). A renamed file's patch is on its new path
// only (the rename itself stays). Empty if the parts change nothing.
QByteArray buildPatch(const FileDiff& file, const QList<PatchPart>& parts, bool reverse);

// GT-42: who changed each line last, from `git blame --porcelain`.
struct BlameLine {
    QString oid;
    int line = 0;         // in the file now, 1-based
    int originalLine = 0; // in that commit
    QString author;
    QString authorEmail;  // without the <>
    qint64 date = 0;
    QString summary;      // the commit's subject
    QString originalPath; // where the line was in that commit (renames)
    QByteArray text;
    bool uncommitted() const { return oid.startsWith(QLatin1String("0000000")); }
};
QList<BlameLine> parseBlame(QByteArrayView out);

// GT-43: `git submodule status`: each submodule's path, the commit it is at, and its state:
// ' ' as recorded, '+' at another commit, '-' not checked out, 'U' in conflict.
struct Submodule {
    QString path;
    QString oid;
    char state = ' ';
    QString describe;  // "(v1.2-3-gabc)"
};
QList<Submodule> parseSubmodules(QByteArrayView out);

// GT-43: `git worktree list --porcelain`.
struct Worktree {
    QString path;
    QString oid;
    QString branch;  // empty: detached
    bool bare = false;
    bool locked = false;
};
QList<Worktree> parseWorktrees(QByteArrayView out);

// A path as git prints it: "a b" as is, "\"tab\\there\"" quoted in C style, with octal escapes
// for bytes that are not printable.
QString unquotePath(QByteArrayView path);
// The other way: quoted (with escapes) only if git would.
QByteArray quotePath(const QString& path);

}  // namespace plumacode::gitparse

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// DG-01: which lines of a text differ from another version of it (its version in git, or the
// one saved on disk), as the change marks in the editor's margin show them: lines added, lines
// modified, and the places where lines were deleted.

#pragma once

#include <QByteArrayView>
#include <QList>

#include <atomic>
#include <optional>

namespace plumacode {

struct LineChange {
    enum class Kind { Added, Modified, Deleted };
    Kind kind = Kind::Modified;
    // Added and Modified: the first changed line of the current text (0-based) and how many.
    // Deleted: `count` lines of the base were removed before line `line` of the current text
    // (`line` is the number of lines when they were at its end).
    qsizetype line = 0;
    qsizetype count = 0;
    // DG-05: the lines of the base the change replaces (none for Added): the first and how many.
    qsizetype baseLine = 0;
    qsizetype baseCount = 0;
    // Compares what the marks show; the base lines are checked apart.
    bool operator==(const LineChange& other) const {
        return kind == other.kind && line == other.line && count == other.count;
    }
};

// The changes from `base` to `current`, both UTF-8 with '\n' line endings, in order. A line
// split or joined counts as modified. Nullopt if `cancel` became true, or if the texts differ
// in more than `maxEdits` lines (too different for marks to help).
std::optional<QList<LineChange>> diffLines(QByteArrayView base, QByteArrayView current,
                                           const std::atomic<bool>* cancel = nullptr, qsizetype maxEdits = 4000);

// GH-09: where line `baseLine` (0-based) of the base is in the current text, given the changes
// diffLines() found. A line in a modified block keeps its place in it (or the block's last line);
// a deleted line goes to the line after the place it was (the last line at the end).
qsizetype mapLine(const QList<LineChange>& changes, qsizetype baseLine);

}  // namespace plumacode

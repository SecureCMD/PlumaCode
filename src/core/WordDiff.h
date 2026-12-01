// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// GT-07: within a line that a diff shows removed and the line that replaced it, the words that
// changed, to highlight them as Tower does. Words are runs of letters, digits and '_' (any
// byte of a UTF-8 sequence counts as a letter), runs of spaces, or one other character.

#pragma once

#include <QByteArrayView>
#include <QList>

namespace plumacode::worddiff {

struct Range {
    qsizetype start = 0;  // a byte offset in the line
    qsizetype length = 0;
    bool operator==(const Range&) const = default;
};

struct Changes {
    QList<Range> removed;  // in the old line
    QList<Range> added;    // in the new line
};

// The parts of `before` and `after` that are not common to both. Empty (nothing to highlight)
// when the lines are too long, or so different that highlighting would mark nearly all of
// them: then the line's colour alone says it changed.
Changes compare(QByteArrayView before, QByteArrayView after);

}  // namespace plumacode::worddiff

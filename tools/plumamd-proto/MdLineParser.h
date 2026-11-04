// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD
//
// Phase-0 prototype: a deliberately simple, line-based Markdown recognizer.
// It only exists to feed the layout prototype; the real incremental CommonMark parser
// comes in phase 1.

#pragma once

#include <QList>
#include <QString>

namespace proto {

enum class LineKind {
    Blank,
    Paragraph,
    Heading,
    Quote,
    ListItem,
    Task,
    FenceMarker,
    Code,
    TableRow,
    TableSeparator,
    Rule,
    Image,
};

// Character-level role inside a line.
enum SpanRole : quint8 {
    RoleText = 0,
    RoleMarker = 1 << 0,  // syntax that is hidden outside the active block (**, #, ](url)…)
    RoleBold = 1 << 1,
    RoleItalic = 1 << 2,
    RoleCode = 1 << 3,
    RoleStrike = 1 << 4,
    RoleLink = 1 << 5,
};

struct LineInfo {
    LineKind kind = LineKind::Blank;
    int headingLevel = 0;
    bool taskChecked = false;
    int taskBoxStart = -1;  // index of '[' in "- [ ] "
    QString imagePath;
    QString imageAlt;
    QList<quint8> roles;  // one entry per character of the line
};

// `inFence` is true when the line is inside a fenced code block (state from previous lines).
LineInfo parseLine(const QString& text, bool inFence);

// Splits a table row "| a | b |" into trimmed cell texts.
QStringList tableCells(const QString& row);

}  // namespace proto

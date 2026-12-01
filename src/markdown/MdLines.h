// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Per-line view of the parse tree for the live-preview layout: what kind of line it is and the
// role of each character (syntax marker, bold, code…), computed from a parsed Chunk.

#pragma once

#include <QList>
#include <QString>

#include <functional>

#include "markdown/MdParser.h"

namespace plumamd {

enum class LineKind : quint8 {
    Blank,           // empty, or only container markers ("> ")
    Paragraph,
    Heading,         // ATX heading, setext heading text or underline
    FenceMarker,     // opening or closing fence of a fenced code block
    Code,            // code block content
    Html,            // raw HTML block
    Rule,            // thematic break
    TableRow,        // header or body row
    TableSeparator,  // delimiter row
    Definition,      // link reference definition
    FrontMatter,     // YAML front matter, fences included
};

// Character-level role inside a line.
enum SpanRole : quint8 {
    RoleText = 0,
    RoleMarker = 1 << 0,  // syntax hidden outside the active block (**, #, ](url)…)
    RoleBold = 1 << 1,
    RoleItalic = 1 << 2,
    RoleCode = 1 << 3,
    RoleStrike = 1 << 4,
    RoleLink = 1 << 5,
    RoleMeta = 1 << 6,    // shown faint but never hidden (reference definitions)
};

struct LineInfo {
    LineKind kind = LineKind::Blank;
    int headingLevel = 0;
    bool blockStart = false;  // first line of its block
    bool blockEnd = false;    // last line of its block
    int quoteDepth = 0;     // number of enclosing block quotes
    int listDepth = 0;      // number of enclosing list items
    bool tableHeader = false;
    bool task = false;      // the line holds the checkbox of a task list item
    bool taskChecked = false;
    int taskBoxStart = -1;  // offset of '[' in "[ ]"
    QString imagePath;      // first image of the line (drawn below it)
    QString imageAlt;
    QList<quint8> roles;    // one entry per character of the line

    // Lists: characters [0, prefixEnd) are container syntax (indentation, "- ", "> "), hidden
    // and replaced by drawn bullets outside the active line.
    int prefixEnd = 0;
    int listMarker = -1;    // offset of the list item marker that starts on this line
    int listMarkerLength = 0;
    bool orderedList = false;

    // Fenced code with a known language: one plumacode::Token per character (empty otherwise).
    QList<quint8> syntax;

    // Table rows: content range of each cell and its column alignment.
    struct Cell {
        int begin = 0;
        int end = 0;
        Align align = Align::None;
        bool operator==(const Cell&) const = default;
    };
    QList<Cell> cells;

    bool operator==(const LineInfo&) const = default;
};

// Describes the lines of the unit that contains `line` (a paragraph or heading with all its
// lines, otherwise the line alone) and calls `sink(localLine, info)` for each of them.
// (Not named "emit": that is a Qt macro.)
void describeLines(const Chunk& chunk, int line, const References& refs, const ParseOptions& options,
                   const std::function<void(int, LineInfo&&)>& sink);

// Splits a table row "| a | b |" into trimmed cell texts.
QStringList tableCells(const QString& row);

}  // namespace plumamd

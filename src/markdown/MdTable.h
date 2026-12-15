// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Markdown tables as text: the options line PlumaCode keeps above a table, and the edits of
// rows, columns and alignment. Every edit changes only the lines it has to, and inside them only
// the cells it has to (MD-04): the spacing of the other cells is kept as written.

#pragma once

#include <QList>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>

#include "markdown/MdTree.h"

namespace plumamd::table {

// Options of one table, kept in an HTML comment on the line above it, which other Markdown
// programs do not show:
//   <!-- plumacode:table wrap widths=20,50,30 -->
// `wrap` wraps long cell text onto more lines (the row grows); `nowrap` does not, where the
// settings wrap every table (TB-09); `widths` are the column widths as percentages of the text
// width (the table is narrower when they add up to less than 100).
struct Options {
    bool wrap = false;
    bool noWrap = false;
    QList<double> widths;
    bool isDefault() const { return !wrap && !noWrap && widths.isEmpty(); }
    // Whether its cells wrap, when tables wrap by default or not.
    bool wraps(bool byDefault) const { return wrap || (byDefault && !noWrap); }
    // These options with the cells wrapping or not: nothing said when that is the default.
    Options wrapping(bool on, bool byDefault) const {
        Options o = *this;
        o.wrap = on && !byDefault;
        o.noWrap = !on && byDefault;
        return o;
    }
    bool operator==(const Options&) const = default;
};

// TB-10: how sorting by a column orders two cells: runs of digits by their value (and as
// numbers with a sign and decimals when the whole text is one), the rest without case. The same
// on every system (QCollator's numeric mode needs ICU).
int naturalCompare(const QString& a, const QString& b);

// TB-10: a rectangle of cells of the table whose header is block `first` (row 0: the header).
struct CellRange {
    int first = -1;
    int row0 = 0, row1 = -1;
    int column0 = 0, column1 = -1;
    bool valid() const { return first >= 0 && row1 >= row0 && column1 >= column0; }
    bool contains(int row, int column) const {
        return valid() && row >= row0 && row <= row1 && column >= column0 && column <= column1;
    }
    bool operator==(const CellRange&) const = default;
};

// The options in `line` when it is an options line (quote markers and indentation allowed).
std::optional<Options> parseOptions(const QString& line);
// The options line for `options`, after `prefix` (the quote markers and indentation of the table).
QString optionsLine(const Options& options, const QString& prefix);

// A table line split at its unescaped pipes.
struct Row {
    QString prefix;      // quote markers and indentation
    bool leading = false;   // starts with a pipe
    QStringList cells;      // raw text between the pipes, spaces included
    bool trailing = false;  // ends with a pipe
    QString suffix;         // spaces after the last pipe

    static Row parse(const QString& line);
    QString text() const;
};

// The quote markers and indentation at the start of a line.
QString linePrefix(const QString& line);

// Edits of one line of a table; `separator` says whether the line is the delimiter row. Rows
// with fewer cells than `column` are padded with empty cells first.
QString insertColumn(const QString& line, int column, bool separator);
QString removeColumn(const QString& line, int column);
QString setAlignment(const QString& separatorLine, int column, Align align);
// `line` with at least `columns` cells (empty ones added at the end).
QString padRow(const QString& line, int columns);
// A body row with `columns` empty cells, written like `header` (pipes at the ends or not).
QString emptyRow(const QString& header, int columns);
// The lines of a whole table with the pipes lined up (the "Tidy Up" command).
QStringList tidy(const QStringList& lines);

// A new table: a header row with `columns` cells named "Column 1"…, its delimiter row and
// `rows` empty body rows. `name` turns a column number into its title.
QStringList newTable(int columns, int rows, const QString& prefix, const std::function<QString(int)>& name);

// How far spaces typed after a cell's text (which ends at `end` in `line`) reach: over all the
// spaces after it, but one when a pipe follows (that one is the cell's padding). The caret may
// be there, and the spaces show, as the next letter makes them part of the text.
int typedSpacesEnd(const QString& line, int end);

// Text typed or pasted into a cell: pipes escaped and line breaks turned into spaces, so that
// it stays one cell.
QString cellText(const QString& text);

}  // namespace plumamd::table

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QList>
#include <QRegularExpression>
#include <QString>

#include <optional>

namespace plumacode {

// B-23: a filter on Find in Files' results, as a stage of `grep -v | grep -v`: it leaves out
// (or keeps only) the matches whose line, or whose file's path, has a text. Written as
//
//   text            leaves out the lines with `text` ("-text" too)
//   +text           keeps only the lines with `text`
//   path:folder/    the same with the file's path (relative to the folder searched), from its
//                   start or after a "/": "path:a.txt" is a.txt or src/a.txt, not data.txt
//   /regex/  /regex/i   a regular expression instead of a text (i: any case)
//
// A text is matched as written: with its case, quotes and spaces inside ("autocomplete", true).
struct ResultFilter {
    bool keep = false;    // keeps only what has it, instead of leaving it out
    bool onPath = false;  // looks at the file's path, not the line
    QString text;         // what it looks for (the expression, for a regex)
    std::optional<QRegularExpression> regex;
    bool enabled = true;

    // Null for an empty filter or a regex that does not compile (the reason in `error`).
    static std::optional<ResultFilter> parse(const QString& input, QString* error = nullptr);
    // As parse() takes it back.
    QString written() const;

    // Whether `line` (or `path`) has what it looks for.
    bool hits(const QString& line, const QString& path) const;
    // Whether a match passes this stage: true always when the filter is off.
    bool passes(const QString& line, const QString& path) const {
        return !enabled || hits(line, path) == keep;
    }
};

// The stage of `filters` that leaves a match out, or -1 if it passes all of them.
int stageRemoving(const QList<ResultFilter>& filters, const QString& line, const QString& path);

}  // namespace plumacode

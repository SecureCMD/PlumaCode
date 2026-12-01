// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QList>
#include <QDeadlineTimer>
#include <QString>

#include <functional>
#include <optional>
#include <utility>

#include "shared/Search.h"

namespace plumacode {

using SearchOptions = shared::SearchOptions;

// A match, as byte offsets into the searched text.
struct TextRange {
    qsizetype start = 0;
    qsizetype end = 0;
    bool operator==(const TextRange&) const = default;
};

// Find and replace over UTF-8 text with '\n' line endings (B-01), the editor buffer as is: the
// Qt front end of the shared core's Matcher (shared/Search.h), which Find in Files and the
// remote agent use too. Regular expressions are Perl-compatible (PCRE2) and match within a
// line: "^" and "$" are the line's start and end, and a match does not span lines. PCRE2 has
// match limits and no recursion on the machine stack, so no pattern can hang or crash the
// editor (std::regex, which Scintilla offers, can on long lines).
class TextSearch {
public:
    // False, with `error`, for an invalid regular expression. An empty pattern matches nothing.
    bool setPattern(const QString& pattern, const SearchOptions& options, QString* error = nullptr);
    bool isEmpty() const { return matcher_.isEmpty(); }
    const SearchOptions& options() const { return matcher_.options(); }
    const shared::Matcher& matcher() const { return matcher_; }

    // Calls `found` with each match that starts in [from, to), in order, until it returns
    // false; with `to` at the end of the text (or -1), an empty match there counts too.
    // Returns false if `deadline` expired before the search was complete.
    bool forEach(QByteArrayView text, qsizetype from, qsizetype to, const std::function<bool(TextRange)>& found,
                 QDeadlineTimer deadline = QDeadlineTimer(QDeadlineTimer::Forever)) const;
    // The first match that starts at `from` or after it, and before `to` (-1: the end).
    std::optional<TextRange> findForward(QByteArrayView text, qsizetype from, qsizetype to = -1) const;
    // The last match that starts before `before`, and at `limit` or after it.
    std::optional<TextRange> findBackward(QByteArrayView text, qsizetype before, qsizetype limit = 0) const;

    // The text that replaces `match`. With regular expressions, $1…$99 or \1…\9 are the
    // groups, $0 or $& the whole match, $$ a dollar sign, and \n, \t and \\ escapes.
    // Otherwise `replace` is used as typed.
    QByteArray replacement(QByteArrayView text, TextRange match, const QString& replace) const;
    // Every match in [from, to) with its replacement (Replace All), in order.
    QList<std::pair<TextRange, QByteArray>> replacements(QByteArrayView text, const QString& replace,
                                                         qsizetype from = 0, qsizetype to = -1) const;

private:
    shared::Matcher matcher_;
};

}  // namespace plumacode

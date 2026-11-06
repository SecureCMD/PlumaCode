// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QList>
#include <QDeadlineTimer>
#include <QRegularExpression>
#include <QString>

#include <functional>
#include <optional>
#include <utility>

namespace plumacode {

struct SearchOptions {
    bool regex = false;
    bool matchCase = false;
    bool wholeWord = false;
    bool operator==(const SearchOptions&) const = default;
};

// A match, as byte offsets into the searched text.
struct TextRange {
    qsizetype start = 0;
    qsizetype end = 0;
    bool operator==(const TextRange&) const = default;
};

// Find and replace over UTF-8 text with '\n' line endings (B-01), the editor buffer as is.
// Regular expressions are Perl-compatible (PCRE2, through QRegularExpression) and match within
// a line: "^" and "$" are the line's start and end, and a match does not span lines. PCRE2 has
// match limits and no recursion on the machine stack, so no pattern can hang or crash the
// editor (std::regex, which Scintilla offers, can on long lines).
class TextSearch {
public:
    // False, with `error`, for an invalid regular expression. An empty pattern matches nothing.
    bool setPattern(const QString& pattern, const SearchOptions& options, QString* error = nullptr);
    bool isEmpty() const { return empty_; }
    const SearchOptions& options() const { return options_; }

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
    using MatchFn = std::function<bool(TextRange, const QRegularExpressionMatch*)>;
    bool forEachMatch(QByteArrayView text, qsizetype from, qsizetype to, const MatchFn& found,
                      QDeadlineTimer deadline) const;
    void forEachInLine(QByteArrayView text, qsizetype lineStart, qsizetype lineEnd, qsizetype from, qsizetype to,
                       const MatchFn& found, bool* stop) const;
    QByteArray expand(const QRegularExpressionMatch& match, const QString& replace) const;

    SearchOptions options_;
    bool empty_ = true;
    bool literal_ = false;  // a plain case-sensitive search: bytes are compared directly
    QByteArray bytes_;
    QRegularExpression re_;
};

}  // namespace plumacode

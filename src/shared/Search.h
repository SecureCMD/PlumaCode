// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Part of the shared core (src/shared): plain C++20, no Qt (see GitIgnore.h).

#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace plumacode::shared {

struct SearchOptions {
    bool regex = false;
    bool matchCase = false;
    bool wholeWord = false;
    bool operator==(const SearchOptions&) const = default;
};

// A match, as byte offsets into the searched text.
struct TextRange {
    size_t start = 0;
    size_t end = 0;
    bool operator==(const TextRange&) const = default;
};

using Deadline = std::chrono::steady_clock::time_point;
inline constexpr Deadline kNoDeadline = Deadline::max();

// Find over UTF-8 text with '\n' line endings (B-01, B-05). Regular expressions are
// Perl-compatible (PCRE2, with Unicode properties) and match within a line: "^" and "$" are the
// line's start and end, and a match does not span lines. Bytes that are not valid UTF-8 never
// match a pattern character. PCRE2 has match limits and no recursion on the machine stack, so
// no pattern can hang or crash the caller. A Matcher can be copied, and copies used on other
// threads.
class Matcher {
public:
    Matcher();
    ~Matcher();
    Matcher(const Matcher&);
    Matcher& operator=(const Matcher&);

    // False, with `error`, for an invalid regular expression. An empty pattern matches nothing.
    bool setPattern(std::string_view pattern, const SearchOptions& options, std::string* error = nullptr);
    bool isEmpty() const { return empty_; }
    const SearchOptions& options() const { return options_; }

    // Calls `found` with each match that starts in [from, to), in order, until it returns
    // false; with `to` at the end of the text (or npos), an empty match there counts too.
    // Returns false if `deadline` passed, or `cancel` became true, before the search was
    // complete (both are checked line by line).
    bool forEach(std::string_view text, size_t from, size_t to, const std::function<bool(TextRange)>& found,
                 Deadline deadline = kNoDeadline, const std::atomic<bool>* cancel = nullptr) const;
    // The first match that starts at `from` or after it, and before `to`.
    std::optional<TextRange> findForward(std::string_view text, size_t from, size_t to = std::string_view::npos) const;
    // The last match that starts before `before`, and at `limit` or after it.
    std::optional<TextRange> findBackward(std::string_view text, size_t before, size_t limit = 0) const;

    // The text that replaces `match`. With regular expressions, $1…$99 or \1…\9 are the
    // groups, $0 or $& the whole match, $$ a dollar sign, and \n, \t and \\ escapes.
    // Otherwise `replace` is used as typed.
    std::string replacement(std::string_view text, TextRange match, std::string_view replace) const;
    // Every match in [from, to) with its replacement (Replace All), in order.
    std::vector<std::pair<TextRange, std::string>> replacements(std::string_view text, std::string_view replace,
                                                                size_t from = 0,
                                                                size_t to = std::string_view::npos) const;

private:
    struct Regex;
    using Groups = std::function<std::string_view(int)>;
    using MatchFn = std::function<bool(TextRange, const Groups&)>;
    bool forEachMatch(std::string_view text, size_t from, size_t to, const MatchFn& found, Deadline deadline,
                      const std::atomic<bool>* cancel = nullptr) const;
    void forEachInLine(std::string_view text, size_t lineStart, size_t lineEnd, size_t from, size_t to,
                       const MatchFn& found, bool* stop) const;
    std::string expand(const Groups& group, std::string_view replace) const;

    SearchOptions options_;
    bool empty_ = true;
    bool literal_ = false;  // a plain case-sensitive search: bytes are compared directly
    std::string bytes_;
    std::shared_ptr<const Regex> regex_;  // compiled once, shared by copies
};

// F-10: a file that has a NUL byte in its first 8 KiB and no UTF-16 byte order mark.
bool looksBinary(std::string_view bytes);

// One match of a file, with its line (B-05).
struct LineHit {
    int line = 0;          // 1-based
    size_t lineStart = 0;  // the line in the text, without its end ("\n" or "\r\n")
    size_t lineEnd = 0;
    size_t start = 0;      // the match in the text; ends at the line's end at most
    size_t end = 0;
};

// The matches of a whole file's bytes, up to `limit`; stops early if `cancel` becomes true.
std::vector<LineHit> findInText(const Matcher& matcher, std::string_view text, size_t limit,
                                const std::atomic<bool>* cancel = nullptr);

}  // namespace plumacode::shared

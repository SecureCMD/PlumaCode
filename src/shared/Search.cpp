// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "shared/Search.h"

#include <pcre2.h>

#include <algorithm>
#include <cctype>
#include <cstring>

namespace plumacode::shared {

struct Matcher::Regex {
    pcre2_code* code = nullptr;
    uint32_t captureCount = 0;
    ~Regex() { pcre2_code_free(code); }
};

namespace {

constexpr size_t npos = std::string_view::npos;

// As QRegularExpression::escape: every ASCII character but letters, digits and "_" is escaped,
// so the pattern matches itself.
std::string escape(std::string_view pattern) {
    std::string out;
    out.reserve(pattern.size() * 2);
    for (const char c : pattern) {
        const auto u = static_cast<unsigned char>(c);
        if (u < 0x80 && !std::isalnum(u) && c != '_') out += '\\';
        out += c;
    }
    return out;
}

// The length of the UTF-8 sequence at `p` (1 for a byte that does not start one).
size_t sequenceLength(std::string_view s, size_t p) {
    const auto lead = static_cast<unsigned char>(s[p]);
    size_t length = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
    return std::min(length, s.size() - p);
}

bool expired(Deadline deadline) {
    return deadline != kNoDeadline && std::chrono::steady_clock::now() > deadline;
}

// A pattern that backtracks without end ("(\\V+.)*" found by fuzz_text) stops at PCRE2's match
// limit, by default 10 million steps: 200 ms on a 30-byte line, and Find Next goes line by line
// without a deadline. The limit grows with the line instead: 100,000 steps (a few milliseconds)
// plus 50 per byte, up to the default. A line that reaches it has no match.
struct MatchData {
    pcre2_match_data* data;
    pcre2_match_context* context;
    MatchData(const pcre2_code* code, size_t lineLength)
        : data(pcre2_match_data_create_from_pattern(code, nullptr)), context(pcre2_match_context_create(nullptr)) {
        constexpr size_t kBase = 100'000, kPerByte = 50, kMax = 10'000'000;
        pcre2_set_match_limit(context, uint32_t(std::min(kMax, kBase + kPerByte * std::min(lineLength, kMax))));
    }
    ~MatchData() {
        pcre2_match_context_free(context);
        pcre2_match_data_free(data);
    }
};

}  // namespace

Matcher::Matcher() = default;
Matcher::~Matcher() = default;
Matcher::Matcher(const Matcher&) = default;
Matcher& Matcher::operator=(const Matcher&) = default;

bool Matcher::setPattern(std::string_view pattern, const SearchOptions& options, std::string* error) {
    options_ = options;
    empty_ = pattern.empty();
    literal_ = !options.regex && options.matchCase && !options.wholeWord;
    bytes_ = std::string(pattern);
    regex_.reset();
    if (empty_ || literal_) return true;

    std::string source = options.regex ? std::string(pattern) : escape(pattern);
    // A whole word is not preceded or followed by a word character (\b would need the
    // pattern itself to start and end with one).
    if (options.wholeWord) source = "(?<!\\w)(?:" + source + ")(?!\\w)";
    // \C (one byte) can stop in the middle of a UTF-8 character, and a backreference to such a
    // group read outside the text (found by fuzz_text): refused, as PCRE2 advises for patterns
    // that come from users.
    uint32_t flags = PCRE2_UTF | PCRE2_UCP | PCRE2_MATCH_INVALID_UTF | PCRE2_NEVER_BACKSLASH_C;
    if (!options.matchCase) flags |= PCRE2_CASELESS;
    int code = 0;
    PCRE2_SIZE offset = 0;
    auto regex = std::make_shared<Regex>();
    regex->code = pcre2_compile(reinterpret_cast<PCRE2_SPTR>(source.data()), source.size(), flags, &code, &offset,
                                nullptr);
    if (!regex->code) {
        if (error) {
            PCRE2_UCHAR message[256];
            pcre2_get_error_message(code, message, sizeof message);
            *error = reinterpret_cast<const char*>(message);
            *error += " at offset " + std::to_string(offset);
        }
        empty_ = true;
        return false;
    }
    pcre2_pattern_info(regex->code, PCRE2_INFO_CAPTURECOUNT, &regex->captureCount);
    regex_ = std::move(regex);
    return true;
}

void Matcher::forEachInLine(std::string_view text, size_t lineStart, size_t lineEnd, size_t from, size_t to,
                            const MatchFn& found, bool* stop) const {
    const std::string_view line = text.substr(lineStart, lineEnd - lineStart);
    const auto* subject = reinterpret_cast<PCRE2_SPTR>(line.data());
    const MatchData match(regex_->code, line.size());
    size_t offset = from - lineStart;
    uint32_t options = 0;
    while (true) {
        const int rc = pcre2_match(regex_->code, subject, line.size(), offset, options, match.data, match.context);
        if (rc == PCRE2_ERROR_NOMATCH && options != 0) {
            // No non-empty match where the empty one was: go on one character further.
            if (offset >= line.size()) return;
            offset += sequenceLength(line, offset);
            options = 0;
            continue;
        }
        if (rc < 0) return;  // no (more) matches, or a match limit
        const PCRE2_SIZE* ov = pcre2_get_ovector_pointer(match.data);
        const size_t s = ov[0];
        const size_t e = std::max(ov[0], ov[1]);
        if (lineStart + s >= to) return;
        const Groups groups = [&](int n) -> std::string_view {
            if (n < 0 || n >= rc || ov[2 * n] == PCRE2_UNSET) return {};
            return line.substr(ov[2 * n], ov[2 * n + 1] - ov[2 * n]);
        };
        if (!found({lineStart + s, lineStart + e}, groups)) {
            *stop = true;
            return;
        }
        offset = e;
        options = s == e ? PCRE2_NOTEMPTY_ATSTART | PCRE2_ANCHORED : 0;
    }
}

bool Matcher::forEach(std::string_view text, size_t from, size_t to, const std::function<bool(TextRange)>& found,
                      Deadline deadline, const std::atomic<bool>* cancel) const {
    return forEachMatch(text, from, to, [&](TextRange match, const Groups&) { return found(match); }, deadline, cancel);
}

bool Matcher::forEachMatch(std::string_view text, size_t from, size_t to, const MatchFn& found, Deadline deadline,
                           const std::atomic<bool>* cancel) const {
    auto stopped = [&] { return expired(deadline) || (cancel && cancel->load(std::memory_order_relaxed)); };
    if (empty_) return true;
    to = std::min(to, text.size());
    from = std::min(from, text.size());

    if (literal_) {
        const Groups none = [](int) { return std::string_view(); };
        int sinceCheck = 0;
        for (size_t at = text.find(bytes_, from); at != npos && at < to; at = text.find(bytes_, at + bytes_.size())) {
            if (!found({at, at + bytes_.size()}, none)) return true;
            if (++sinceCheck == 4096) {
                sinceCheck = 0;
                if (stopped()) return false;
            }
        }
        return true;
    }

    // Regular expressions run line by line: no match spans lines. An empty match at the very
    // end of the text ("$") counts.
    if (to == text.size()) ++to;
    size_t lineStart = from > 0 ? text.rfind('\n', from - 1) : npos;
    lineStart = lineStart == npos ? 0 : lineStart + 1;
    bool stop = false;
    while (lineStart < to && lineStart <= text.size()) {
        size_t lineEnd = text.find('\n', lineStart);
        if (lineEnd == npos) lineEnd = text.size();
        forEachInLine(text, lineStart, lineEnd, std::max(from, lineStart), to, found, &stop);
        if (stop || lineEnd >= text.size()) return true;
        lineStart = lineEnd + 1;
        if (stopped()) return false;
    }
    return true;
}

std::optional<TextRange> Matcher::findForward(std::string_view text, size_t from, size_t to) const {
    std::optional<TextRange> result;
    forEach(text, from, to, [&](TextRange match) {
        result = match;
        return false;
    });
    return result;
}

std::optional<TextRange> Matcher::findBackward(std::string_view text, size_t before, size_t limit) const {
    if (empty_) return std::nullopt;
    before = std::min(before, text.size());
    limit = std::min(limit, before);
    if (literal_) {
        if (before <= limit) return std::nullopt;
        // A match starting before `before` may end after it.
        const size_t window = std::min(text.size(), before - 1 + bytes_.size());
        const size_t at = text.substr(0, window).rfind(bytes_);
        if (at == npos || at < limit) return std::nullopt;
        return TextRange{at, at + bytes_.size()};
    }
    // Line by line, from the line of `before` up: the last match of the first line that has one.
    size_t lineEnd = before;
    while (true) {
        const size_t newline = lineEnd > 0 ? text.rfind('\n', lineEnd - 1) : npos;
        const size_t lineStart = newline == npos ? 0 : newline + 1;
        size_t fullEnd = text.find('\n', lineStart);
        if (fullEnd == npos) fullEnd = text.size();
        std::optional<TextRange> last;
        bool stop = false;
        forEachInLine(text, lineStart, fullEnd, std::max(lineStart, limit), before, [&](TextRange match, const Groups&) {
            last = match;
            return true;
        }, &stop);
        if (last) return last;
        if (lineStart <= limit || lineStart == 0) return std::nullopt;
        lineEnd = lineStart - 1;
    }
}

std::string Matcher::replacement(std::string_view text, TextRange match, std::string_view replace) const {
    if (!options_.regex || !regex_) return std::string(replace);

    // The groups come from matching the line again, at the match.
    const size_t newline = match.start > 0 ? text.rfind('\n', match.start - 1) : npos;
    const size_t lineStart = newline == npos ? 0 : newline + 1;
    size_t lineEnd = text.find('\n', lineStart);
    if (lineEnd == npos) lineEnd = text.size();
    const std::string_view line = text.substr(lineStart, lineEnd - lineStart);
    const MatchData data(regex_->code, line.size());
    const int rc = pcre2_match(regex_->code, reinterpret_cast<PCRE2_SPTR>(line.data()), line.size(),
                               match.start - lineStart, PCRE2_ANCHORED, data.data, data.context);
    const PCRE2_SIZE* ov = pcre2_get_ovector_pointer(data.data);
    return expand([&](int n) -> std::string_view {
        if (rc <= 0 || n < 0 || n >= rc || ov[2 * n] == PCRE2_UNSET) return {};
        return line.substr(ov[2 * n], ov[2 * n + 1] - ov[2 * n]);
    }, replace);
}

std::vector<std::pair<TextRange, std::string>> Matcher::replacements(std::string_view text, std::string_view replace,
                                                                     size_t from, size_t to) const {
    std::vector<std::pair<TextRange, std::string>> list;
    forEachMatch(text, from, to, [&](TextRange match, const Groups& groups) {
        list.emplace_back(match, options_.regex ? expand(groups, replace) : std::string(replace));
        return true;
    }, kNoDeadline);
    return list;
}

std::string Matcher::expand(const Groups& groups, std::string_view replace) const {
    const int count = regex_ ? int(regex_->captureCount) : 0;
    auto group = [&](int n) { return n <= count ? groups(n) : std::string_view(); };
    auto digit = [](char c) { return c >= '0' && c <= '9'; };
    std::string out;
    out.reserve(replace.size());
    for (size_t i = 0; i < replace.size(); ++i) {
        const char c = replace[i];
        const char next = i + 1 < replace.size() ? replace[i + 1] : '\0';
        if (c == '$' && next == '$') {
            out += '$';
            ++i;
        } else if (c == '$' && next == '&') {
            out += group(0);
            ++i;
        } else if (c == '$' && digit(next)) {
            // $1…$99: two digits when that group exists.
            int n = next - '0';
            ++i;
            if (i + 1 < replace.size() && digit(replace[i + 1])) {
                const int two = n * 10 + (replace[i + 1] - '0');
                if (two <= count) {
                    n = two;
                    ++i;
                }
            }
            out += group(n);
        } else if (c == '\\' && digit(next)) {
            out += group(next - '0');
            ++i;
        } else if (c == '\\' && next == 'n') {
            out += '\n';
            ++i;
        } else if (c == '\\' && next == 't') {
            out += '\t';
            ++i;
        } else if (c == '\\' && next == '\\') {
            out += '\\';
            ++i;
        } else {
            out += c;
        }
    }
    return out;
}

bool looksBinary(std::string_view bytes) {
    if (bytes.substr(0, 2) == "\xFF\xFE" || bytes.substr(0, 2) == "\xFE\xFF") return false;
    return bytes.substr(0, 8 * 1024).find('\0') != npos;
}

std::vector<LineHit> findInText(const Matcher& matcher, std::string_view text, size_t limit,
                                const std::atomic<bool>* cancel) {
    std::vector<LineHit> out;
    size_t lineStart = 0;
    int line = 1;
    matcher.forEach(text, 0, npos, [&](TextRange r) {
        // Count the lines up to the match.
        while (true) {
            const void* nl = std::memchr(text.data() + lineStart, '\n', r.start - lineStart);
            if (!nl) break;
            lineStart = size_t(static_cast<const char*>(nl) - text.data()) + 1;
            ++line;
        }
        const void* end = std::memchr(text.data() + r.start, '\n', text.size() - r.start);
        size_t lineEnd = end ? size_t(static_cast<const char*>(end) - text.data()) : text.size();
        if (lineEnd > lineStart && text[lineEnd - 1] == '\r') --lineEnd;
        if (r.start <= lineEnd) out.push_back({line, lineStart, lineEnd, r.start, std::max(r.start, std::min(r.end, lineEnd))});
        return out.size() < limit;
    }, kNoDeadline, cancel);
    return out;
}

}  // namespace plumacode::shared

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "shared/GitIgnore.h"

namespace plumacode::shared {

namespace {

enum Result { Match, NoMatch, AbortAll, AbortToStarStar };

using It = const char*;

// The character at `t` (one UTF-8 sequence) as a code point, and the position after it. Bytes
// that are not valid UTF-8 count as one character each.
char32_t next(It& t, It end) {
    const auto lead = static_cast<unsigned char>(*t);
    int length = 1;
    char32_t c = lead;
    if (lead >= 0xF0 && lead < 0xF8) length = 4, c = lead & 0x07;
    else if (lead >= 0xE0) length = 3, c = lead & 0x0F;
    else if (lead >= 0xC0) length = 2, c = lead & 0x1F;
    if (length == 1 || end - t < length) {
        ++t;
        return lead;
    }
    for (int i = 1; i < length; ++i) {
        const auto b = static_cast<unsigned char>(t[i]);
        if ((b & 0xC0) != 0x80) {
            ++t;
            return lead;
        }
        c = (c << 6) | (b & 0x3F);
    }
    t += length;
    return c;
}

// A character class at p ("[...]"), against c. Returns the position after "]", or nullptr if
// the class is not closed.
It matchClass(It p, It end, char32_t c, bool* matched) {
    ++p;  // "["
    bool negated = false;
    if (p < end && (*p == '!' || *p == '^')) {
        negated = true;
        ++p;
    }
    bool found = false;
    bool first = true;
    while (p < end && (*p != ']' || first)) {
        first = false;
        if (*p == '\\' && p + 1 < end) ++p;
        const char32_t lo = next(p, end);
        if (p + 1 < end && *p == '-' && p[1] != ']') {
            ++p;
            if (*p == '\\' && p + 1 < end) ++p;
            const char32_t hi = next(p, end);
            if (lo <= c && c <= hi) found = true;
        } else if (lo == c) {
            found = true;
        }
    }
    if (p >= end) return nullptr;
    *matched = found != negated;
    return p + 1;
}

// git's dowild(), on UTF-8.
Result doWild(It pBegin, It p, It pe, It t, It te, bool pathname) {
    while (p < pe) {
        const char pc = *p;
        if (t == te && pc != '*') return AbortAll;
        switch (pc) {
        case '\\': {
            if (p + 1 < pe) ++p;
            It q = p;
            if (next(q, pe) != next(t, te)) return NoMatch;
            p = q;
            continue;
        }
        case '?':
            if (pathname && *t == '/') return NoMatch;
            ++p;
            next(t, te);
            continue;
        case '*': {
            bool matchSlash = !pathname;
            if (p + 1 < pe && p[1] == '*') {
                const It first = p;
                while (p + 1 < pe && p[1] == '*') ++p;
                if (pathname) {
                    // "**" is special only as a whole path component.
                    const bool atStart = first == pBegin || first[-1] == '/';
                    if (atStart && (p + 1 == pe || p[1] == '/')) {
                        // "**/" may match no folder at all.
                        if (p + 1 < pe && doWild(pBegin, p + 2, pe, t, te, pathname) == Match) return Match;
                        matchSlash = true;
                    }
                }
            }
            ++p;
            if (p == pe) {  // a trailing star matches the rest, within the component unless "**"
                if (!matchSlash)
                    for (It s = t; s < te; ++s)
                        if (*s == '/') return AbortToStarStar;
                return Match;
            }
            for (;;) {
                const Result r = doWild(pBegin, p, pe, t, te, pathname);
                if (r != NoMatch && (!matchSlash || r != AbortToStarStar)) return r;
                if (t == te) return AbortAll;
                if (!matchSlash && *t == '/') return AbortToStarStar;
                next(t, te);
            }
        }
        case '[': {
            if (pathname && *t == '/') return NoMatch;
            bool matched = false;
            const It after = matchClass(p, pe, next(t, te), &matched);
            if (!after) return AbortAll;
            if (!matched) return NoMatch;
            p = after;
            continue;
        }
        default: {
            It q = p;
            if (next(q, pe) != next(t, te)) return NoMatch;
            p = q;
            continue;
        }
        }
    }
    return t == te ? Match : NoMatch;
}

bool startsWith(std::string_view s, std::string_view prefix) {
    return s.substr(0, prefix.size()) == prefix;
}

}  // namespace

bool wildmatch(std::string_view pattern, std::string_view text, bool pathname) {
    const It p = pattern.data();
    const It t = text.data();
    return doWild(p, p, p + pattern.size(), t, t + text.size(), pathname) == Match;
}

GitIgnore::GitIgnore(std::string_view text, std::string base) : base_(std::move(base)) {
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        std::string_view line = text.substr(0, nl);
        text = nl == std::string_view::npos ? std::string_view() : text.substr(nl + 1);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line.empty() || line.front() == '#') continue;
        // Trailing spaces go, unless escaped ("foo\ ").
        while (!line.empty() && line.back() == ' ' && !(line.size() >= 2 && line[line.size() - 2] == '\\'))
            line.remove_suffix(1);
        if (line.empty()) continue;
        Rule rule;
        if (line.front() == '!') {
            rule.negated = true;
            line.remove_prefix(1);
        } else if (startsWith(line, "\\!") || startsWith(line, "\\#")) {
            line.remove_prefix(1);
        }
        if (!line.empty() && line.back() == '/') {
            rule.dirOnly = true;
            line.remove_suffix(1);
        }
        if (line.empty()) continue;
        rule.anchored = line.find('/') != std::string_view::npos;
        if (line.front() == '/') line.remove_prefix(1);
        if (line.empty()) continue;
        rule.pattern = std::string(line);
        rules_.push_back(std::move(rule));
    }
}

GitIgnore::Match GitIgnore::match(std::string_view path, bool isDir) const {
    if (!startsWith(path, base_)) return Match::None;
    const std::string_view relative = path.substr(base_.size());
    const size_t slash = relative.rfind('/');
    const std::string_view name = slash == std::string_view::npos ? relative : relative.substr(slash + 1);
    for (auto rule = rules_.rbegin(); rule != rules_.rend(); ++rule) {
        if (rule->dirOnly && !isDir) continue;
        if (wildmatch(rule->pattern, rule->anchored ? relative : name))
            return rule->negated ? Match::Included : Match::Ignored;
    }
    return Match::None;
}

bool IgnoreRules::isIgnored(std::string_view path, bool isDir) const {
    for (auto it = stack_.rbegin(); it != stack_.rend(); ++it) {
        switch ((*it)->match(path, isDir)) {
        case GitIgnore::Match::Ignored: return true;
        case GitIgnore::Match::Included: return false;
        case GitIgnore::Match::None: break;
        }
    }
    return false;
}

}  // namespace plumacode::shared

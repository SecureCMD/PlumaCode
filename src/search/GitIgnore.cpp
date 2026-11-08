// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "search/GitIgnore.h"

namespace plumacode {

namespace {

enum Result { Match, NoMatch, AbortAll, AbortToStarStar };

// A character class at p ("[...]"), against c. Returns the position after "]", or nullptr if
// the class is not closed.
const QChar* matchClass(const QChar* p, const QChar* end, QChar c, bool* matched) {
    ++p;  // "["
    bool negated = false;
    if (p < end && (*p == u'!' || *p == u'^')) {
        negated = true;
        ++p;
    }
    bool found = false;
    bool first = true;
    while (p < end && (*p != u']' || first)) {
        first = false;
        QChar lo = *p;
        if (lo == u'\\' && p + 1 < end) lo = *++p;
        ++p;
        if (p + 1 < end && *p == u'-' && p[1] != u']') {
            QChar hi = p[1];
            p += 2;
            if (hi == u'\\' && p < end) hi = *p++;
            if (lo <= c && c <= hi) found = true;
        } else if (lo == c) {
            found = true;
        }
    }
    if (p >= end) return nullptr;
    *matched = found != negated;
    return p + 1;
}

// git's dowild(), on QChars.
Result doWild(const QChar* pBegin, const QChar* p, const QChar* pe, const QChar* t, const QChar* te, bool pathname) {
    for (; p < pe; ++p, ++t) {
        const QChar pc = *p;
        if (t == te && pc != u'*') return AbortAll;
        switch (pc.unicode()) {
        case u'\\':
            if (p + 1 < pe) ++p;
            if (*t != *p) return NoMatch;
            break;
        case u'?':
            if (pathname && *t == u'/') return NoMatch;
            break;
        case u'*': {
            bool matchSlash = !pathname;
            if (p + 1 < pe && p[1] == u'*') {
                const QChar* first = p;
                while (p + 1 < pe && p[1] == u'*') ++p;
                if (pathname) {
                    // "**" is special only as a whole path component.
                    const bool atStart = first == pBegin || first[-1] == u'/';
                    if (atStart && (p + 1 == pe || p[1] == u'/')) {
                        // "**/" may match no folder at all.
                        if (p + 1 < pe && doWild(pBegin, p + 2, pe, t, te, pathname) == Match) return Match;
                        matchSlash = true;
                    }
                }
            }
            ++p;
            if (p == pe) {  // a trailing star matches the rest, within the component unless "**"
                if (!matchSlash)
                    for (const QChar* s = t; s < te; ++s)
                        if (*s == u'/') return AbortToStarStar;
                return Match;
            }
            for (;; ++t) {
                const Result r = doWild(pBegin, p, pe, t, te, pathname);
                if (r != NoMatch && (!matchSlash || r != AbortToStarStar)) return r;
                if (t == te) return AbortAll;
                if (!matchSlash && *t == u'/') return AbortToStarStar;
            }
        }
        case u'[': {
            if (pathname && *t == u'/') return NoMatch;
            bool matched = false;
            const QChar* next = matchClass(p, pe, *t, &matched);
            if (!next) return AbortAll;
            if (!matched) return NoMatch;
            p = next - 1;
            break;
        }
        default:
            if (pc != *t) return NoMatch;
            break;
        }
    }
    return t == te ? Match : NoMatch;
}

}  // namespace

bool wildmatch(QStringView pattern, QStringView text, bool pathname) {
    const QChar* p = pattern.data();
    const QChar* t = text.data();
    return doWild(p, p, p + pattern.size(), t, t + text.size(), pathname) == Match;
}

GitIgnore::GitIgnore(QStringView text, const QString& base) : base_(base) {
    for (QStringView line : text.split(u'\n')) {
        if (line.endsWith(u'\r')) line.chop(1);
        if (line.isEmpty() || line.startsWith(u'#')) continue;
        // Trailing spaces go, unless escaped ("foo\ ").
        while (line.endsWith(u' ') && !(line.size() >= 2 && line[line.size() - 2] == u'\\')) line.chop(1);
        if (line.isEmpty()) continue;
        Rule rule;
        if (line.startsWith(u'!')) {
            rule.negated = true;
            line = line.mid(1);
        } else if (line.startsWith(u"\\!") || line.startsWith(u"\\#")) {
            line = line.mid(1);
        }
        if (line.endsWith(u'/')) {
            rule.dirOnly = true;
            line.chop(1);
        }
        if (line.isEmpty()) continue;
        rule.anchored = line.contains(u'/');
        if (line.startsWith(u'/')) line = line.mid(1);
        if (line.isEmpty()) continue;
        rule.pattern = line.toString();
        rules_.append(rule);
    }
}

GitIgnore::Match GitIgnore::match(QStringView path, bool isDir) const {
    if (!path.startsWith(base_)) return Match::None;
    const QStringView relative = path.mid(base_.size());
    const qsizetype slash = relative.lastIndexOf(u'/');
    const QStringView name = slash < 0 ? relative : relative.mid(slash + 1);
    for (qsizetype i = rules_.size() - 1; i >= 0; --i) {
        const Rule& rule = rules_[i];
        if (rule.dirOnly && !isDir) continue;
        if (wildmatch(rule.pattern, rule.anchored ? relative : name)) return rule.negated ? Match::Included : Match::Ignored;
    }
    return Match::None;
}

bool IgnoreRules::isIgnored(QStringView path, bool isDir) const {
    for (qsizetype i = stack_.size() - 1; i >= 0; --i) {
        switch (stack_[i]->match(path, isDir)) {
        case GitIgnore::Match::Ignored: return true;
        case GitIgnore::Match::Included: return false;
        case GitIgnore::Match::None: break;
        }
    }
    return false;
}

}  // namespace plumacode

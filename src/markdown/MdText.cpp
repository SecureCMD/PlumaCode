// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "markdown/MdText.h"

#include <algorithm>
#include <cstring>

namespace plumamd::text {

namespace {

struct Entity {
    const char* name;
    char32_t first;
    char32_t second;
};

constexpr Entity kEntities[] = {
#include "markdown/MdEntities.inc"
};

const Entity* findEntity(QStringView name) {
    // Names are ASCII; compare as Latin-1.
    auto less = [](const Entity& e, QStringView key) {
        const qsizetype n = qsizetype(std::strlen(e.name));
        for (qsizetype i = 0; i < std::min(n, key.size()); ++i) {
            const char16_t a = char16_t(uchar(e.name[i]));
            const char16_t b = key[i].unicode();
            if (a != b) return a < b;
        }
        return n < key.size();
    };
    const auto* end = std::end(kEntities);
    const auto* it = std::lower_bound(std::begin(kEntities), end, name, less);
    if (it == end || QLatin1StringView(it->name) != name) return nullptr;
    return it;
}

void appendCodePoint(QString* out, char32_t cp) {
    if (cp == 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) cp = 0xFFFD;
    if (QChar::requiresSurrogates(cp)) {
        out->append(QChar(QChar::highSurrogate(cp)));
        out->append(QChar(QChar::lowSurrogate(cp)));
    } else {
        out->append(QChar(char16_t(cp)));
    }
}

int hexValue(QChar c) {
    if (c >= u'0' && c <= u'9') return c.unicode() - u'0';
    if (c >= u'a' && c <= u'f') return c.unicode() - u'a' + 10;
    if (c >= u'A' && c <= u'F') return c.unicode() - u'A' + 10;
    return -1;
}

}  // namespace

bool isAsciiPunct(QChar c) {
    const char16_t u = c.unicode();
    return (u >= 0x21 && u <= 0x2F) || (u >= 0x3A && u <= 0x40) || (u >= 0x5B && u <= 0x60) ||
           (u >= 0x7B && u <= 0x7E);
}

bool isUnicodeWhitespace(char32_t c) {
    if (c == u'\t' || c == u'\n' || c == u'\f' || c == u'\r' || c == u' ') return true;
    return c > 0x7F && QChar::category(c) == QChar::Separator_Space;
}

bool isUnicodePunct(char32_t c) {
    if (c < 0x80) return isAsciiPunct(QChar(char16_t(c)));
    switch (QChar::category(c)) {
    case QChar::Punctuation_Connector:
    case QChar::Punctuation_Dash:
    case QChar::Punctuation_Open:
    case QChar::Punctuation_Close:
    case QChar::Punctuation_InitialQuote:
    case QChar::Punctuation_FinalQuote:
    case QChar::Punctuation_Other:
    case QChar::Symbol_Math:
    case QChar::Symbol_Currency:
    case QChar::Symbol_Modifier:
    case QChar::Symbol_Other:
        return true;
    default:
        return false;
    }
}

char32_t codePointAt(QStringView s, qsizetype pos) {
    if (pos < 0 || pos >= s.size()) return u'\n';
    const QChar c = s[pos];
    if (c.isHighSurrogate() && pos + 1 < s.size() && s[pos + 1].isLowSurrogate())
        return QChar::surrogateToUcs4(c, s[pos + 1]);
    return c.unicode();
}

char32_t codePointBefore(QStringView s, qsizetype pos) {
    if (pos <= 0 || pos > s.size()) return u'\n';
    const QChar c = s[pos - 1];
    if (c.isLowSurrogate() && pos >= 2 && s[pos - 2].isHighSurrogate())
        return QChar::surrogateToUcs4(s[pos - 2], c);
    return c.unicode();
}

qsizetype matchEntity(QStringView s, qsizetype pos, QString* out) {
    const qsizetype n = s.size();
    qsizetype i = pos + 1;
    if (i >= n) return 0;
    if (s[i] == u'#') {
        ++i;
        char32_t value = 0;
        qsizetype digits = 0;
        if (i < n && (s[i] == u'x' || s[i] == u'X')) {
            ++i;
            int h;
            while (i < n && digits < 7 && (h = hexValue(s[i])) >= 0) {
                value = value * 16 + char32_t(h);
                ++i;
                ++digits;
            }
            if (digits == 0 || digits > 6) return 0;
        } else {
            while (i < n && digits < 8 && isAsciiDigit(s[i])) {
                value = value * 10 + char32_t(s[i].unicode() - u'0');
                ++i;
                ++digits;
            }
            if (digits == 0 || digits > 7) return 0;
        }
        if (i >= n || s[i] != u';') return 0;
        if (out) appendCodePoint(out, value);
        return i + 1 - pos;
    }
    const qsizetype nameStart = i;
    while (i < n && i - nameStart <= 32 && isAsciiAlnum(s[i])) ++i;
    if (i >= n || s[i] != u';' || i == nameStart || !isAsciiAlpha(s[nameStart])) return 0;
    const Entity* e = findEntity(s.sliced(nameStart, i - nameStart));
    if (!e) return 0;
    if (out) {
        appendCodePoint(out, e->first);
        if (e->second) appendCodePoint(out, e->second);
    }
    return i + 1 - pos;
}

void sanitize(QString& s) {
    const qsizetype n = s.size();
    const char16_t* data = reinterpret_cast<const char16_t*>(s.constData());
    // Fast scan in blocks without early exit (vectorizable): most text needs no change and must
    // not be detached.
    auto suspicious = [](char16_t u) { return u == 0 || char16_t(u - 0xD800) < 0x800; };
    qsizetype i = 0;
    constexpr qsizetype kBlock = 32;
    for (; i + kBlock <= n; i += kBlock) {
        bool any = false;
        for (qsizetype k = 0; k < kBlock; ++k) any |= suspicious(data[i + k]);
        if (any) break;
    }
    for (; i < n && !suspicious(data[i]); ++i) {
    }
    for (; i < n; ++i) {
        const QChar c = s.at(i);
        if (c.isNull()) {
            s[i] = QChar(0xFFFD);
        } else if (c.isHighSurrogate() && i + 1 < n && s.at(i + 1).isLowSurrogate()) {
            ++i;
        } else if (c.isSurrogate()) {
            s[i] = QChar(0xFFFD);
        }
    }
}

QString unescape(QStringView s) {
    if (!s.contains(u'\\') && !s.contains(u'&')) return s.toString();
    QString out;
    out.reserve(s.size());
    for (qsizetype i = 0; i < s.size();) {
        const QChar c = s[i];
        if (c == u'\\' && i + 1 < s.size() && isAsciiPunct(s[i + 1])) {
            out.append(s[i + 1]);
            i += 2;
        } else if (c == u'&') {
            const qsizetype len = matchEntity(s, i, &out);
            if (len > 0) {
                i += len;
            } else {
                out.append(c);
                ++i;
            }
        } else {
            out.append(c);
            ++i;
        }
    }
    return out;
}

QString normalizeLabel(QStringView label) {
    QString collapsed;
    collapsed.reserve(label.size());
    bool space = false;
    for (QChar c : label) {
        if (c == u' ' || c == u'\t' || c == u'\n' || c == u'\r') {
            space = true;
        } else {
            if (space && !collapsed.isEmpty()) collapsed.append(u' ');
            space = false;
            collapsed.append(c);
        }
    }
    // Unicode case fold. Lower-then-upper maps both "ẞ" and "SS" to "SS" (full case mapping).
    return collapsed.toLower().toUpper();
}

QString encodeUrl(QStringView url) {
    static constexpr char kSafe[] = ";/?:@&=+$,-_.!~*'()#";
    static constexpr char kHex[] = "0123456789ABCDEF";
    QString out;
    out.reserve(url.size());
    for (qsizetype i = 0; i < url.size(); ++i) {
        const QChar c = url[i];
        const char16_t u = c.unicode();
        if (u < 0x80) {
            if (isAsciiAlnum(c) || (u != 0 && std::strchr(kSafe, char(u)))) {
                out.append(c);
                continue;
            }
            if (u == u'%' && i + 2 < url.size() && hexValue(url[i + 1]) >= 0 && hexValue(url[i + 2]) >= 0) {
                out.append(c);
                continue;
            }
        }
        char32_t cp = u;
        if (c.isHighSurrogate() && i + 1 < url.size() && url[i + 1].isLowSurrogate()) {
            cp = QChar::surrogateToUcs4(c, url[i + 1]);
            ++i;
        } else if (c.isSurrogate()) {
            cp = 0xFFFD;
        }
        const QByteArray utf8 = QString::fromUcs4(&cp, 1).toUtf8();
        for (char b : utf8) {
            out.append(u'%');
            out.append(QLatin1Char(kHex[uchar(b) >> 4]));
            out.append(QLatin1Char(kHex[uchar(b) & 0xF]));
        }
    }
    return out;
}

void escapeHtml(QString& out, QStringView s) {
    for (QChar c : s) {
        switch (c.unicode()) {
        case u'&': out.append(QLatin1StringView("&amp;")); break;
        case u'<': out.append(QLatin1StringView("&lt;")); break;
        case u'>': out.append(QLatin1StringView("&gt;")); break;
        case u'"': out.append(QLatin1StringView("&quot;")); break;
        default: out.append(c);
        }
    }
}

}  // namespace plumamd::text

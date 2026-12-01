// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Character classes and string helpers shared by the Markdown parser and renderers.

#pragma once

#include <QString>
#include <QStringView>

namespace plumamd::text {

inline bool isSpaceOrTab(QChar c) { return c == u' ' || c == u'\t'; }
inline bool isLineEnd(QChar c) { return c == u'\n' || c == u'\r'; }
inline bool isAsciiDigit(QChar c) { return c >= u'0' && c <= u'9'; }
inline bool isAsciiAlpha(QChar c) { return (c >= u'a' && c <= u'z') || (c >= u'A' && c <= u'Z'); }
inline bool isAsciiAlnum(QChar c) { return isAsciiAlpha(c) || isAsciiDigit(c); }
bool isAsciiPunct(QChar c);

// CommonMark "Unicode whitespace character": Zs, tab, line feed, form feed, carriage return.
bool isUnicodeWhitespace(char32_t c);
// CommonMark "Unicode punctuation character": general category P or S.
bool isUnicodePunct(char32_t c);

// Code point that starts at / ends just before `pos`, combining surrogate pairs.
// Returns '\n' outside the string (CommonMark treats the line edges as whitespace).
char32_t codePointAt(QStringView s, qsizetype pos);
char32_t codePointBefore(QStringView s, qsizetype pos);

// Entity or numeric character reference starting at s[pos] ('&'). Returns the number of
// characters consumed (0 if there is none) and appends the decoded text to `out`.
qsizetype matchEntity(QStringView s, qsizetype pos, QString* out);

// Replaces NUL and unpaired surrogates with U+FFFD, in place (lengths do not change).
void sanitize(QString& s);

// Resolves backslash escapes and character references.
QString unescape(QStringView s);

// Link label normalization for reference matching: case fold, collapse whitespace, trim.
QString normalizeLabel(QStringView label);

// Percent-encodes a link destination for HTML output (keeps existing %XX escapes).
QString encodeUrl(QStringView url);

// Appends `s` to `out` escaping &, <, > and ".
void escapeHtml(QString& out, QStringView s);

}  // namespace plumamd::text

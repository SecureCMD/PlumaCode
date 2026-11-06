// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "core/TextSearch.h"

#include <algorithm>

namespace plumacode {

namespace {

// UTF-8 byte offset of the UTF-16 index `utf16` in `line` (as QString::fromUtf8 decodes it).
qsizetype byteOffset(QByteArrayView line, qsizetype utf16) {
    qsizetype bytes = 0;
    qsizetype units = 0;
    while (units < utf16 && bytes < line.size()) {
        const auto lead = static_cast<unsigned char>(line[bytes]);
        qsizetype length = 1;
        if (lead >= 0xF0) length = 4;
        else if (lead >= 0xE0) length = 3;
        else if (lead >= 0xC0) length = 2;
        bytes = std::min(line.size(), bytes + length);
        units += length == 4 ? 2 : 1;
    }
    return bytes;
}

bool isAscii(QByteArrayView bytes) {
    for (const char c : bytes)
        if (static_cast<unsigned char>(c) >= 0x80) return false;
    return true;
}

}  // namespace

bool TextSearch::setPattern(const QString& pattern, const SearchOptions& options, QString* error) {
    options_ = options;
    empty_ = pattern.isEmpty();
    literal_ = !options.regex && options.matchCase && !options.wholeWord;
    bytes_ = pattern.toUtf8();
    re_ = QRegularExpression();
    if (empty_ || literal_) return true;

    QString source = options.regex ? pattern : QRegularExpression::escape(pattern);
    // A whole word is not preceded or followed by a word character (\b would need the
    // pattern itself to start and end with one).
    if (options.wholeWord) source = QStringLiteral("(?<!\\w)(?:%1)(?!\\w)").arg(source);
    QRegularExpression::PatternOptions flags = QRegularExpression::UseUnicodePropertiesOption;
    if (!options.matchCase) flags |= QRegularExpression::CaseInsensitiveOption;
    re_ = QRegularExpression(source, flags);
    if (!re_.isValid()) {
        if (error) *error = re_.errorString();
        empty_ = true;
        return false;
    }
    re_.optimize();
    return true;
}

void TextSearch::forEachInLine(QByteArrayView text, qsizetype lineStart, qsizetype lineEnd, qsizetype from,
                               qsizetype to, const MatchFn& found, bool* stop) const {
    const QByteArrayView line = text.sliced(lineStart, lineEnd - lineStart);
    const bool ascii = isAscii(line);
    const QString decoded = QString::fromUtf8(line);
    const qsizetype offset = ascii ? from - lineStart : QString::fromUtf8(line.first(from - lineStart)).size();
    QRegularExpressionMatchIterator it = re_.globalMatch(decoded, offset);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        const qsizetype start = lineStart + (ascii ? m.capturedStart() : byteOffset(line, m.capturedStart()));
        if (start >= to) return;
        const qsizetype end = lineStart + (ascii ? m.capturedEnd() : byteOffset(line, m.capturedEnd()));
        if (!found({start, end}, &m)) {
            *stop = true;
            return;
        }
    }
}

bool TextSearch::forEach(QByteArrayView text, qsizetype from, qsizetype to,
                         const std::function<bool(TextRange)>& found, QDeadlineTimer deadline) const {
    return forEachMatch(text, from, to, [&](TextRange match, const QRegularExpressionMatch*) { return found(match); },
                        deadline);
}

QList<std::pair<TextRange, QByteArray>> TextSearch::replacements(QByteArrayView text, const QString& replace,
                                                                 qsizetype from, qsizetype to) const {
    QList<std::pair<TextRange, QByteArray>> list;
    const QByteArray plain = replace.toUtf8();
    forEachMatch(text, from, to, [&](TextRange match, const QRegularExpressionMatch* m) {
        list.append({match, options_.regex && m ? expand(*m, replace) : plain});
        return true;
    }, QDeadlineTimer(QDeadlineTimer::Forever));
    return list;
}

bool TextSearch::forEachMatch(QByteArrayView text, qsizetype from, qsizetype to, const MatchFn& found,
                              QDeadlineTimer deadline) const {
    if (empty_) return true;
    to = to < 0 ? text.size() : std::min(to, text.size());
    from = std::clamp<qsizetype>(from, 0, text.size());

    if (literal_) {
        int sinceCheck = 0;
        for (qsizetype at = text.indexOf(bytes_, from); at >= 0 && at < to; at = text.indexOf(bytes_, at + bytes_.size())) {
            if (!found({at, at + bytes_.size()}, nullptr)) return true;
            if (++sinceCheck == 4096) {
                sinceCheck = 0;
                if (deadline.hasExpired()) return false;
            }
        }
        return true;
    }

    // Regular expressions run line by line: no match spans lines, and a line is never
    // decoded twice. An empty match at the very end of the text ("$") counts.
    if (to == text.size()) ++to;
    qsizetype lineStart = from > 0 ? text.first(from).lastIndexOf('\n') + 1 : 0;
    bool stop = false;
    while (lineStart < to && lineStart <= text.size()) {
        qsizetype lineEnd = text.indexOf('\n', lineStart);
        if (lineEnd < 0) lineEnd = text.size();
        forEachInLine(text, lineStart, lineEnd, std::max(from, lineStart), to, found, &stop);
        if (stop || lineEnd >= text.size()) return true;
        lineStart = lineEnd + 1;
        if (deadline.hasExpired()) return false;
    }
    return true;
}

std::optional<TextRange> TextSearch::findForward(QByteArrayView text, qsizetype from, qsizetype to) const {
    std::optional<TextRange> result;
    forEach(text, from, to, [&](TextRange match) {
        result = match;
        return false;
    });
    return result;
}

std::optional<TextRange> TextSearch::findBackward(QByteArrayView text, qsizetype before, qsizetype limit) const {
    if (empty_) return std::nullopt;
    before = std::clamp<qsizetype>(before, 0, text.size());
    limit = std::clamp<qsizetype>(limit, 0, before);
    if (literal_) {
        if (before <= limit) return std::nullopt;
        // A match starting before `before` may end after it.
        const qsizetype window = std::min(text.size(), before - 1 + bytes_.size());
        const qsizetype at = text.first(window).lastIndexOf(bytes_);
        if (at < limit) return std::nullopt;
        return TextRange{at, at + bytes_.size()};
    }
    // Line by line, from the line of `before` up: the last match of the first line that has one.
    qsizetype lineEnd = before;
    while (true) {
        const qsizetype lineStart = lineEnd > 0 ? text.first(lineEnd).lastIndexOf('\n') + 1 : 0;
        qsizetype fullEnd = text.indexOf('\n', lineStart);
        if (fullEnd < 0) fullEnd = text.size();
        std::optional<TextRange> last;
        bool stop = false;
        forEachInLine(text, lineStart, fullEnd, std::max(lineStart, limit), before,
                      [&](TextRange match, const QRegularExpressionMatch*) {
                          last = match;
                          return true;
                      }, &stop);
        if (last) return last;
        if (lineStart <= limit || lineStart == 0) return std::nullopt;
        lineEnd = lineStart - 1;
    }
}

QByteArray TextSearch::replacement(QByteArrayView text, TextRange match, const QString& replace) const {
    if (!options_.regex) return replace.toUtf8();

    // The groups come from matching the line again, at the match.
    const qsizetype lineStart = match.start > 0 ? text.first(match.start).lastIndexOf('\n') + 1 : 0;
    qsizetype lineEnd = text.indexOf('\n', lineStart);
    if (lineEnd < 0) lineEnd = text.size();
    const QByteArrayView line = text.sliced(lineStart, lineEnd - lineStart);
    const QString decoded = QString::fromUtf8(line);
    const qsizetype offset = QString::fromUtf8(line.first(match.start - lineStart)).size();
    const QRegularExpressionMatch m = re_.match(decoded, offset, QRegularExpression::NormalMatch,
                                                QRegularExpression::AnchorAtOffsetMatchOption);
    return expand(m, replace);
}

QByteArray TextSearch::expand(const QRegularExpressionMatch& m, const QString& replace) const {
    auto group = [&](int n) -> QString { return m.hasMatch() && n <= re_.captureCount() ? m.captured(n) : QString(); };
    QString out;
    out.reserve(replace.size());
    for (qsizetype i = 0; i < replace.size(); ++i) {
        const QChar c = replace[i];
        const QChar next = i + 1 < replace.size() ? replace[i + 1] : QChar();
        if (c == u'$' && next == u'$') {
            out += u'$';
            ++i;
        } else if (c == u'$' && next == u'&') {
            out += group(0);
            ++i;
        } else if (c == u'$' && next.isDigit()) {
            // $1…$99: two digits when that group exists.
            int n = next.digitValue();
            ++i;
            if (i + 1 < replace.size() && replace[i + 1].isDigit()) {
                const int two = n * 10 + replace[i + 1].digitValue();
                if (two <= re_.captureCount()) {
                    n = two;
                    ++i;
                }
            }
            out += group(n);
        } else if (c == u'\\' && next.isDigit()) {
            out += group(next.digitValue());
            ++i;
        } else if (c == u'\\' && next == u'n') {
            out += u'\n';
            ++i;
        } else if (c == u'\\' && next == u't') {
            out += u'\t';
            ++i;
        } else if (c == u'\\' && next == u'\\') {
            out += u'\\';
            ++i;
        } else {
            out += c;
        }
    }
    return out.toUtf8();
}

}  // namespace plumacode

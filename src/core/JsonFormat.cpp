// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "core/JsonFormat.h"

#include <QCoreApplication>

#include <algorithm>

namespace plumacode::json {

namespace {

bool isSpace(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

// Part of a number or a word (true, null, or what is not JSON): two of them keep a space.
bool isWordChar(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '.' || c == '-' ||
           c == '+' || c == '_' || static_cast<unsigned char>(c) >= 0x80;
}

qsizetype lineOf(QByteArrayView json, qsizetype at) {
    return std::count(json.begin(), json.begin() + at, '\n') + 1;
}

}  // namespace

FormatResult format(QByteArrayView json, const FormatOptions& options, const std::function<bool(qsizetype)>& progress) {
    constexpr qsizetype kProgressStep = 4 << 20;
    const char* p = json.data();
    const qsizetype n = json.size();
    const bool minify = options.minify;
    QByteArray out;
    out.reserve(minify ? n : n + n / 2);

    int depth = 0;
    bool opened = false;      // after { or [: the next token on a line of its own, unless it closes
    bool comma = false;       // after a comma: the next token on a line of its own
    bool topValue = false;    // a value ended outside any bracket: the next one on a new line
    bool lineComment = false; // after // …: a line end before anything else
    bool word = false;        // what was written last ends with a word character
    bool spaced = false;      // whitespace was skipped after it
    auto newLine = [&] {
        out += '\n';
        for (int i = 0; i < depth; ++i) out += options.indent;
    };
    qsizetype nextProgress = kProgressStep;

    for (qsizetype i = 0; i < n; ++i) {
        if (i >= nextProgress) {
            if (progress && !progress(i)) return {};
            nextProgress += kProgressStep;
        }
        const char c = p[i];
        if (isSpace(c)) {
            spaced = true;
            continue;
        }
        if (c == '}' || c == ']') {
            if (--depth < 0)
                return {std::nullopt, QCoreApplication::translate("JsonFormat", "A closing bracket on line %1 has no opening one.").arg(lineOf(json, i))};
            if (!opened && (!minify || lineComment)) {
                if (minify) out += '\n';
                else newLine();
            }
            out += c;
            opened = comma = lineComment = word = spaced = false;
            topValue = depth == 0;
            continue;
        }
        // What goes before this token.
        if (!minify && (opened || comma || lineComment || topValue)) newLine();
        else if (minify && (lineComment || topValue)) out += '\n';
        else if (word && spaced && isWordChar(c)) out += ' ';
        opened = comma = lineComment = topValue = spaced = false;
        word = false;

        switch (c) {
        case '"': {
            qsizetype j = i + 1;
            for (;; ++j) {
                if (j >= n || p[j] == '\n' || p[j] == '\r')
                    return {std::nullopt, QCoreApplication::translate("JsonFormat", "A string on line %1 does not end.").arg(lineOf(json, i))};
                if (p[j] == '\\') ++j;
                else if (p[j] == '"') break;
            }
            out.append(p + i, j - i + 1);
            i = j;
            break;
        }
        case '{':
        case '[':
            out += c;
            ++depth;
            opened = true;
            break;
        case ',':
            out += c;
            comma = true;
            break;
        case ':':
            out += c;
            if (!minify) out += ' ';
            break;
        case '/':
            if (i + 1 < n && p[i + 1] == '/') {
                qsizetype j = i;
                while (j < n && p[j] != '\n' && p[j] != '\r') ++j;
                out.append(p + i, j - i);
                i = j - 1;
                lineComment = true;
                break;
            }
            if (i + 1 < n && p[i + 1] == '*') {
                const qsizetype end = json.indexOf("*/", i + 2);
                const qsizetype j = end < 0 ? n : end + 2;
                out.append(p + i, j - i);
                i = j - 1;
                break;
            }
            out += c;
            break;
        default:
            out += c;
            word = isWordChar(c);
            break;
        }
    }
    if (depth > 0)
        return {std::nullopt, depth == 1 ? QCoreApplication::translate("JsonFormat", "A bracket is not closed.")
                                      : QCoreApplication::translate("JsonFormat", "%1 brackets are not closed.").arg(depth)};
    if (!out.isEmpty() && n > 0 && (p[n - 1] == '\n' || !minify)) out += '\n';
    if (progress && !progress(n)) return {};
    return {std::move(out), {}};
}

}  // namespace plumacode::json

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "core/Jsonc.h"

#include <QCoreApplication>
#include <QJsonParseError>

namespace plumacode {

QByteArray stripJsonc(const QByteArray& in) {
    QByteArray out;
    out.reserve(in.size());
    bool inString = false;
    for (qsizetype i = 0; i < in.size(); ++i) {
        const char c = in[i];
        if (inString) {
            out += c;
            if (c == '\\' && i + 1 < in.size()) {
                out += in[++i];
            } else if (c == '"') {
                inString = false;
            }
            continue;
        }
        if (c == '"') {
            inString = true;
            out += c;
        } else if (c == '/' && i + 1 < in.size() && in[i + 1] == '/') {
            while (i < in.size() && in[i] != '\n') ++i;
            if (i < in.size()) out += '\n';
        } else if (c == '/' && i + 1 < in.size() && in[i + 1] == '*') {
            i += 2;
            while (i + 1 < in.size() && !(in[i] == '*' && in[i + 1] == '/')) {
                if (in[i] == '\n') out += '\n';
                ++i;
            }
            ++i;  // the '/'
        } else if (c == '}' || c == ']') {
            // Trailing comma: the last significant character before the closing bracket.
            qsizetype j = out.size() - 1;
            while (j >= 0 && (out[j] == ' ' || out[j] == '\t' || out[j] == '\n' || out[j] == '\r')) --j;
            if (j >= 0 && out[j] == ',') out[j] = ' ';
            out += c;
        } else {
            out += c;
        }
    }
    return out;
}

QJsonDocument parseJsonc(const QByteArray& jsonc, QString* error) {
    const QByteArray json = stripJsonc(jsonc);
    QJsonParseError parseError;
    QJsonDocument doc = QJsonDocument::fromJson(json, &parseError);
    if (parseError.error != QJsonParseError::NoError && error) {
        const int line = int(json.left(parseError.offset).count('\n')) + 1;
        *error = QCoreApplication::translate("Jsonc", "line %1: %2").arg(line).arg(parseError.errorString());
    }
    return doc;
}

}  // namespace plumacode

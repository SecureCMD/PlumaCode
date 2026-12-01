// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "core/Jsonc.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonParseError>

#include <map>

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

namespace {

// The text with every comment turned into spaces (line breaks kept): the same length, so a
// position in it is the same position in the original.
QByteArray blankComments(const QByteArray& in) {
    QByteArray out = in;
    bool inString = false;
    for (qsizetype i = 0; i < out.size(); ++i) {
        const char c = out[i];
        if (inString) {
            if (c == '\\') ++i;
            else if (c == '"') inString = false;
        } else if (c == '"') {
            inString = true;
        } else if (c == '/' && i + 1 < out.size() && out[i + 1] == '/') {
            for (; i < out.size() && out[i] != '\n'; ++i) out[i] = ' ';
        } else if (c == '/' && i + 1 < out.size() && out[i + 1] == '*') {
            const qsizetype end = out.indexOf("*/", i + 2);
            const qsizetype stop = end < 0 ? out.size() : end + 2;
            for (; i < stop; ++i)
                if (out[i] != '\n') out[i] = ' ';
            --i;
        }
    }
    return out;
}

// Finds where the objects and the members' values are, by their path ("a\x1f" "b").
class Locator {
public:
    explicit Locator(const QByteArray& text) : s_(text) {}

    struct Span {
        qsizetype start = -1, end = -1;
    };
    std::map<QString, Span> objects;  // from '{' to after '}'
    std::map<QString, Span> values;

    bool run() {
        skip();
        if (at() != '{' || !value(QString())) return false;
        skip();
        return i_ == s_.size();
    }

private:
    char at() const { return i_ < s_.size() ? s_[i_] : '\0'; }
    void skip() {
        while (i_ < s_.size() && QByteArrayView(" \t\r\n").contains(s_[i_])) ++i_;
    }
    bool string(QString* text = nullptr) {
        const qsizetype start = i_++;
        for (; i_ < s_.size() && s_[i_] != '"'; ++i_)
            if (s_[i_] == '\\') ++i_;
        if (i_ >= s_.size()) return false;
        ++i_;
        if (text) {
            const QJsonDocument doc = QJsonDocument::fromJson("[" + s_.mid(start, i_ - start) + "]");
            *text = doc.array().at(0).toString();
        }
        return true;
    }
    bool value(const QString& path) {
        const qsizetype start = i_;
        if (at() == '{') {
            ++i_;
            for (;;) {
                skip();
                if (at() == '}') break;
                QString key;
                if (at() != '"' || !string(&key)) return false;
                skip();
                if (at() != ':') return false;
                ++i_;
                skip();
                const QString member = path.isEmpty() ? key : path + QChar(0x1f) + key;
                const qsizetype valueStart = i_;
                if (!value(member)) return false;
                values[member] = {valueStart, i_};
                skip();
                if (at() == ',') ++i_;
                else if (at() != '}') return false;
            }
            ++i_;
            objects[path] = {start, i_};
            return true;
        }
        if (at() == '[') {
            ++i_;
            for (;;) {
                skip();
                if (at() == ']') break;
                if (!value(QStringLiteral("\x1e"))) return false;  // arrays' members are not looked for
                skip();
                if (at() == ',') ++i_;
                else if (at() != ']') return false;
            }
            ++i_;
            return true;
        }
        if (at() == '"') return string();
        while (i_ < s_.size() && !QByteArrayView(" \t\r\n,}]").contains(s_[i_])) ++i_;
        return i_ > start;
    }

    const QByteArray s_;
    qsizetype i_ = 0;
};

QByteArray toJson(const QJsonValue& value) {
    QByteArray json = QJsonDocument(QJsonArray{value}).toJson(QJsonDocument::Compact);
    return json.mid(1, json.size() - 2);
}

}  // namespace

std::optional<QByteArray> setJsoncValue(const QByteArray& jsonc, const QStringList& path, const QJsonValue& value) {
    if (path.isEmpty() || parseJsonc(jsonc).isNull()) return std::nullopt;
    Locator locator(blankComments(jsonc));
    if (!locator.run()) return std::nullopt;
    const QString key = path.join(QChar(0x1f));
    QByteArray out = jsonc;
    if (const auto found = locator.values.find(key); found != locator.values.end()) {
        out.replace(found->second.start, found->second.end - found->second.start, toJson(value));
        return out;
    }
    // The deepest object of the path that is there.
    qsizetype depth = path.size() - 1;
    for (; depth > 0; --depth) {
        const QString prefix = QStringList(path.mid(0, depth)).join(QChar(0x1f));
        if (locator.objects.count(prefix)) break;
        if (locator.values.count(prefix)) return std::nullopt;  // there, but not an object
    }
    const auto object = locator.objects.find(QStringList(path.mid(0, depth)).join(QChar(0x1f)));
    if (object == locator.objects.end()) return std::nullopt;
    const qsizetype brace = object->second.start;
    const qsizetype lineStart = out.lastIndexOf('\n', brace) + 1;
    QByteArray indent;
    for (qsizetype i = lineStart; i < brace && (out[i] == ' ' || out[i] == '\t'); ++i) indent += out[i];
    // From the innermost member out: "b": value, then "a": { "b": value }.
    QByteArray member = toJson(value);
    for (qsizetype i = path.size() - 1; i >= depth; --i) {
        const QByteArray inner(4 * (i - depth + 1), ' ');
        const QByteArray name = toJson(path[i]) + ": ";
        if (i == path.size() - 1) {
            member = name + member;
        } else {
            member = name + "{\n" + indent + inner + "    " + member + ",\n" + indent + inner + "}";
        }
    }
    out.insert(brace + 1, "\n" + indent + "    " + member + ",");
    return out;
}

}  // namespace plumacode

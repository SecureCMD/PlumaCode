// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "github/WorkflowDispatch.h"

#include <QStringList>

namespace plumacode::github {

namespace {

struct Line {
    int indent = 0;
    QString text;  // without the indentation and the comment
    int raw = 0;   // its number among all the lines (for block scalars)
};

// The text up to a comment (a '#' after a space, outside quotes).
QString withoutComment(const QString& s) {
    QChar quote;
    for (qsizetype i = 0; i < s.size(); ++i) {
        const QChar c = s[i];
        if (!quote.isNull()) {
            if (c == quote) quote = QChar();
            continue;
        }
        if (c == u'"' || c == u'\'') {
            if (i == 0 || s[i - 1] == u' ' || s[i - 1] == u'[' || s[i - 1] == u',' || s[i - 1] == u':') quote = c;
        } else if (c == u'#' && (i == 0 || s[i - 1].isSpace())) {
            return s.left(i);
        }
    }
    return s;
}

QString unquoted(QString s) {
    s = s.trimmed();
    if (s.size() >= 2 && s.startsWith(u'"') && s.endsWith(u'"')) {
        s = s.mid(1, s.size() - 2);
        s.replace(QLatin1String("\\\""), QLatin1String("\""));
        s.replace(QLatin1String("\\n"), QLatin1String("\n"));
        s.replace(QLatin1String("\\\\"), QLatin1String("\\"));
        return s;
    }
    if (s.size() >= 2 && s.startsWith(u'\'') && s.endsWith(u'\'')) return s.mid(1, s.size() - 2).replace(QLatin1String("''"), QLatin1String("'"));
    return s;
}

// Splits at `sep` outside quotes and brackets.
QStringList splitOutside(const QString& s, QChar sep) {
    QStringList out;
    QChar quote;
    int depth = 0;
    qsizetype start = 0;
    for (qsizetype i = 0; i < s.size(); ++i) {
        const QChar c = s[i];
        if (!quote.isNull()) {
            if (c == quote) quote = QChar();
        } else if (c == u'"' || c == u'\'') {
            quote = c;
        } else if (c == u'[' || c == u'{') {
            ++depth;
        } else if (c == u']' || c == u'}') {
            --depth;
        } else if (c == sep && depth == 0) {
            out << s.mid(start, i - start);
            start = i + 1;
        }
    }
    out << s.mid(start);
    return out;
}

QVariant scalar(const QString& text) {
    const QString t = text.trimmed();
    if (t.isEmpty() || t == QLatin1String("~") || t == QLatin1String("null")) return {};
    if (t.startsWith(u'[') && t.endsWith(u']')) {
        QVariantList list;
        const QString inner = t.mid(1, t.size() - 2).trimmed();
        if (!inner.isEmpty())
            for (const QString& part : splitOutside(inner, u',')) list << scalar(part);
        return list;
    }
    if (t.startsWith(u'{') && t.endsWith(u'}')) {
        QVariantMap map;
        QStringList keys;
        const QString inner = t.mid(1, t.size() - 2).trimmed();
        if (!inner.isEmpty())
            for (const QString& part : splitOutside(inner, u',')) {
                const qsizetype colon = part.indexOf(u':');
                const QString key = unquoted(colon < 0 ? part : part.left(colon));
                keys << key;
                map.insert(key, colon < 0 ? QVariant() : scalar(part.mid(colon + 1)));
            }
        map.insert(kYamlKeys, keys);
        return map;
    }
    return unquoted(t);
}

// Where "key: value" splits: the first ':' followed by a space or the end, outside quotes.
qsizetype keyColon(const QString& s) {
    QChar quote;
    for (qsizetype i = 0; i < s.size(); ++i) {
        const QChar c = s[i];
        if (!quote.isNull()) {
            if (c == quote) quote = QChar();
            continue;
        }
        if ((c == u'"' || c == u'\'') && i == 0) quote = c;
        else if (c == u'[' || c == u'{') return -1;  // a flow value, not a key
        else if (c == u':' && (i + 1 == s.size() || s[i + 1] == u' ')) return i;
    }
    return -1;
}

class Reader {
public:
    explicit Reader(const QString& text) {
        raw_ = text.split(u'\n');
        for (int i = 0; i < raw_.size(); ++i) {
            QString r = raw_[i];
            if (r.endsWith(u'\r')) r.chop(1);
            raw_[i] = r;
            const QString t = withoutComment(r);
            if (t.trimmed().isEmpty()) continue;
            int indent = 0;
            while (indent < t.size() && t[indent] == u' ') ++indent;
            lines_ << Line{indent, t.mid(indent).trimmed(), i};
        }
    }

    QVariant read() { return lines_.isEmpty() ? QVariant() : block(lines_.first().indent); }

private:
    // The block of lines at `indent` from the current one.
    QVariant block(int indent) {
        if (at_ >= lines_.size()) return {};
        if (isItem(lines_[at_].text)) return list(indent);
        return map(indent);
    }

    static bool isItem(const QString& t) { return t == QLatin1String("-") || t.startsWith(QLatin1String("- ")); }

    QVariant list(int indent) {
        QVariantList out;
        while (at_ < lines_.size() && lines_[at_].indent == indent && isItem(lines_[at_].text)) {
            Line& line = lines_[at_];
            const QString rest = line.text.mid(1).trimmed();
            if (rest.isEmpty()) {
                ++at_;
                out << (at_ < lines_.size() && lines_[at_].indent > indent ? block(lines_[at_].indent) : QVariant());
                continue;
            }
            // "- key: value" opens a map whose keys line up after the dash.
            const int inner = indent + int(line.text.indexOf(rest));
            if (keyColon(rest) > 0 || isItem(rest)) {
                line.indent = inner;
                line.text = rest;
                out << block(inner);
                continue;
            }
            out << scalar(rest);
            ++at_;
        }
        return out;
    }

    QVariant map(int indent) {
        QVariantMap out;
        QStringList keys;
        while (at_ < lines_.size() && lines_[at_].indent == indent && !isItem(lines_[at_].text)) {
            const Line line = lines_[at_];
            const qsizetype colon = keyColon(line.text);
            if (colon <= 0) {  // not a map after all: a lone scalar
                ++at_;
                if (keys.isEmpty()) return scalar(line.text);
                continue;
            }
            const QString key = unquoted(line.text.left(colon));
            const QString rest = line.text.mid(colon + 1).trimmed();
            ++at_;
            QVariant value;
            if (rest.startsWith(u'|') || rest.startsWith(u'>')) {
                value = blockScalar(line, rest.startsWith(u'>'));
            } else if (!rest.isEmpty()) {
                value = scalar(rest);
            } else if (at_ < lines_.size() && (lines_[at_].indent > indent || (lines_[at_].indent == indent && isItem(lines_[at_].text)))) {
                value = block(lines_[at_].indent);
            }
            if (!out.contains(key)) keys << key;
            out.insert(key, value);
        }
        out.insert(kYamlKeys, keys);
        return out;
    }

    // The lines after `owner` indented more than it, as they are (`folded`: joined by spaces).
    QString blockScalar(const Line& owner, bool folded) {
        QStringList parts;
        int indent = -1;
        int r = owner.raw + 1;
        for (; r < raw_.size(); ++r) {
            const QString& s = raw_[r];
            if (s.trimmed().isEmpty()) {
                parts << QString();
                continue;
            }
            int n = 0;
            while (n < s.size() && s[n] == u' ') ++n;
            if (n <= owner.indent) break;
            if (indent < 0) indent = n;
            parts << s.mid(std::min(n, indent));
        }
        while (!parts.isEmpty() && parts.last().isEmpty()) parts.removeLast();
        // The parsed lines inside it are not keys: skip them.
        while (at_ < lines_.size() && lines_[at_].raw < r) ++at_;
        return parts.join(folded ? u' ' : u'\n');
    }

    QStringList raw_;
    QList<Line> lines_;
    int at_ = 0;
};

QString text(const QVariant& v) {
    if (v.typeId() == QMetaType::QString) return v.toString();
    return {};
}

}  // namespace

QVariant readYaml(const QString& text) { return Reader(text).read(); }

std::optional<QList<WorkflowInput>> dispatchInputs(const QString& yaml) {
    // Only the "on:" part, from its line to the next key at the left margin.
    const QStringList lines = yaml.split(u'\n');
    qsizetype from = -1;
    QString inlineValue;
    for (qsizetype i = 0; i < lines.size(); ++i) {
        const QString l = withoutComment(lines[i]);
        for (const QString key : {QStringLiteral("on:"), QStringLiteral("\"on\":"), QStringLiteral("'on':"), QStringLiteral("true:")}) {
            if (l.startsWith(key)) {
                from = i;
                inlineValue = l.mid(key.size()).trimmed();
                break;
            }
        }
        if (from >= 0) break;
    }
    if (from < 0) return std::nullopt;
    QVariant on;
    if (!inlineValue.isEmpty()) {
        on = scalar(inlineValue);
    } else {
        QStringList part;
        for (qsizetype i = from + 1; i < lines.size(); ++i) {
            const QString& l = lines[i];
            if (!l.isEmpty() && !l[0].isSpace() && !l.startsWith(u'#') && !l.startsWith(u'-')) break;
            part << l;
        }
        on = readYaml(part.join(u'\n'));
    }
    // "on: workflow_dispatch", "on: [push, workflow_dispatch]", a list, or a map.
    if (on.typeId() == QMetaType::QString) {
        if (on.toString() == QLatin1String("workflow_dispatch")) return QList<WorkflowInput>{};
        return std::nullopt;
    }
    if (on.typeId() == QMetaType::QVariantList) {
        for (const QVariant& v : on.toList())
            if (text(v) == QLatin1String("workflow_dispatch")) return QList<WorkflowInput>{};
        return std::nullopt;
    }
    const QVariantMap events = on.toMap();
    if (!events.contains(QStringLiteral("workflow_dispatch"))) return std::nullopt;
    QList<WorkflowInput> out;
    const QVariantMap dispatch = events.value(QStringLiteral("workflow_dispatch")).toMap();
    const QVariantMap inputs = dispatch.value(QStringLiteral("inputs")).toMap();
    for (const QString& name : inputs.value(kYamlKeys).toStringList()) {
        const QVariantMap spec = inputs.value(name).toMap();
        WorkflowInput in;
        in.name = name;
        in.description = text(spec.value(QStringLiteral("description")));
        const QString type = text(spec.value(QStringLiteral("type")));
        if (!type.isEmpty()) in.type = type;
        in.required = text(spec.value(QStringLiteral("required"))) == QLatin1String("true");
        in.defaultValue = text(spec.value(QStringLiteral("default")));
        for (const QVariant& o : spec.value(QStringLiteral("options")).toList()) in.options << text(o);
        out << in;
    }
    return out;
}

}  // namespace plumacode::github

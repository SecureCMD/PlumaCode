// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "core/SvgCss.h"

#include <QHash>
#include <QRegularExpression>

#include <algorithm>
#include <cctype>
#include <cstring>

namespace plumacode::svgcss {

namespace {

using Variables = QHash<QByteArray, QByteArray>;

bool isSpace(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

// Past a comment or quoted string starting at `i`, or `i` itself.
qsizetype skipOpaque(const QByteArray& css, qsizetype i) {
    if (css.mid(i, 2) == "/*") {
        const qsizetype end = css.indexOf("*/", i + 2);
        return end < 0 ? css.size() : end + 2;
    }
    if (css[i] == '"' || css[i] == '\'') {
        const char quote = css[i];
        for (qsizetype j = i + 1; j < css.size(); ++j) {
            if (css[j] == '\\') ++j;
            else if (css[j] == quote) return j + 1;
        }
        return css.size();
    }
    return i;
}

// The first of `stops` at or after `from`, outside comments and strings; -1 if none.
qsizetype findOutside(const QByteArray& css, qsizetype from, const char* stops) {
    for (qsizetype i = from; i < css.size();) {
        const qsizetype past = skipOpaque(css, i);
        if (past != i) {
            i = past;
            continue;
        }
        if (std::strchr(stops, css[i])) return i;
        ++i;
    }
    return -1;
}

// The '}' that closes the '{' at `open`; -1 if it is not closed.
qsizetype closing(const QByteArray& css, qsizetype open) {
    int depth = 0;
    for (qsizetype i = open; i < css.size();) {
        const qsizetype past = skipOpaque(css, i);
        if (past != i) {
            i = past;
            continue;
        }
        if (css[i] == '{') ++depth;
        else if (css[i] == '}' && --depth == 0) return i;
        ++i;
    }
    return -1;
}

// Takes the "--name: value" declarations out of a rule's body into `out`, and returns the
// rest: Qt's CSS parser drops the whole style sheet when it meets one.
QByteArray collect(const QByteArray& body, Variables& out) {
    QByteArrayList kept;
    for (const QByteArray& part : body.split(';')) {
        const QByteArray d = part.trimmed();
        if (!d.startsWith("--")) {
            if (!d.isEmpty()) kept.append(d);
            continue;
        }
        const qsizetype colon = d.indexOf(':');
        if (colon < 0) continue;
        QByteArray value = d.mid(colon + 1).trimmed();
        if (value.endsWith("!important")) value = value.chopped(10).trimmed();
        out.insert(d.left(colon).trimmed(), value);
    }
    return kept.join(';');
}

// Whether an @media prelude asks for the light or dark appearance: 1 dark, 0 light, -1 neither.
int appearanceOf(const QByteArray& prelude) {
    QByteArray p = prelude.toLower();
    p.replace(' ', "");
    if (!p.contains("prefers-color-scheme")) return -1;
    if (p.contains("prefers-color-scheme:dark")) return 1;
    if (p.contains("prefers-color-scheme:light")) return 0;
    return -1;
}

// The rules of `css` for the wanted appearance: rules outside @media as they are, the rules of
// a prefers-color-scheme block that matches as plain rules, those of one that does not
// dropped. Their custom properties go to `base` and `chosen`.
QByteArray rules(const QByteArray& css, bool dark, Variables& base, Variables& chosen, bool inChosen = false) {
    QByteArray out;
    qsizetype i = 0;
    while (i < css.size()) {
        const qsizetype open = findOutside(css, i, "{;");
        if (open < 0) {
            out += css.mid(i);
            break;
        }
        if (css[open] == ';') {  // @import, @charset…
            out += css.mid(i, open + 1 - i);
            i = open + 1;
            continue;
        }
        const qsizetype close = closing(css, open);
        if (close < 0) {
            out += css.mid(i);
            break;
        }
        const QByteArray prelude = css.mid(i, open - i);
        const QByteArray body = css.mid(open + 1, close - open - 1);
        const QByteArray trimmed = prelude.trimmed();
        if (trimmed.startsWith('@')) {
            const int appearance = trimmed.toLower().startsWith("@media") ? appearanceOf(trimmed) : -1;
            if (appearance < 0) out += css.mid(i, close + 1 - i);  // another @-rule, kept
            else if (appearance == int(dark)) out += rules(body, dark, base, chosen, true);
            // else: the other appearance, dropped
        } else {
            const QByteArray rest = collect(body, inChosen ? chosen : base);
            if (!rest.isEmpty()) out += prelude + '{' + rest + '}';
        }
        i = close + 1;
    }
    return out;
}

// `text` with each var(--name[, fallback]) replaced by its value.
QByteArray substitute(const QByteArray& text, const Variables& vars, int depth = 0) {
    if (depth > 16 || !text.contains("var(")) return text;
    QByteArray out;
    qsizetype i = 0;
    for (;;) {
        const qsizetype at = text.indexOf("var(", i);
        // "var(" alone, not the end of another name ("somevar(").
        if (at < 0) break;
        if (at > 0 && (std::isalnum(uchar(text[at - 1])) || text[at - 1] == '-' || text[at - 1] == '_')) {
            out += text.mid(i, at + 4 - i);
            i = at + 4;
            continue;
        }
        int parens = 0;
        qsizetype end = -1, comma = -1;
        for (qsizetype j = at + 3; j < text.size(); ++j) {
            if (text[j] == '(') ++parens;
            else if (text[j] == ')' && --parens == 0) {
                end = j;
                break;
            } else if (text[j] == ',' && parens == 1 && comma < 0) {
                comma = j;
            }
        }
        if (end < 0) break;
        const QByteArray name = text.mid(at + 4, (comma < 0 ? end : comma) - at - 4).trimmed();
        QByteArray value;
        if (const auto it = vars.constFind(name); it != vars.cend()) value = *it;
        else if (comma >= 0) value = text.mid(comma + 1, end - comma - 1).trimmed();
        out += text.mid(i, at - i);
        if (value.isNull()) out += text.mid(at, end + 1 - at);  // unknown: left as it is
        else out += substitute(value, vars, depth + 1);
        i = end + 1;
    }
    out += text.mid(i);
    return out;
}

// A colour with alpha as rgb() and its opacity ("0.12"); false if `value` has no alpha or is
// not one Qt misreads (rgba(), rgb() with "/ alpha", #RRGGBBAA, #RGBA).
bool splitAlpha(const QByteArray& value, QByteArray& rgb, QByteArray& opacity) {
    const QByteArray v = value.trimmed().toLower();
    auto channel = [](QByteArray c, double scale) -> double {
        c = c.trimmed();
        if (c.endsWith('%')) return c.chopped(1).toDouble() * scale / 100;
        return c.toDouble();
    };
    if (v.startsWith('#') && (v.size() == 9 || v.size() == 5)) {
        bool ok = false;
        const QByteArray hex = v.mid(1);
        const bool shortForm = hex.size() == 4;
        auto digit = [&](int i) {
            return shortForm ? hex.mid(i, 1).repeated(2).toInt(&ok, 16) : hex.mid(i * 2, 2).toInt(&ok, 16);
        };
        const int r = digit(0), g = digit(1), b = digit(2), a = digit(3);
        if (!ok) return false;
        rgb = QByteArray("rgb(") + QByteArray::number(r) + ',' + QByteArray::number(g) + ',' + QByteArray::number(b) + ')';
        opacity = QByteArray::number(a / 255.0, 'g', 3);
        return true;
    }
    if (!(v.startsWith("rgba(") || v.startsWith("rgb(")) || !v.endsWith(')')) return false;
    const QByteArray inside = v.mid(v.indexOf('(') + 1).chopped(1);
    const QList<QByteArray> parts = inside.simplified().replace('/', ' ').replace(',', ' ').simplified().split(' ');
    if (parts.size() != 4) return false;
    const double r = channel(parts[0], 255), g = channel(parts[1], 255), b = channel(parts[2], 255);
    const double a = std::clamp(channel(parts[3], 1), 0.0, 1.0);
    rgb = QByteArray("rgb(") + QByteArray::number(qRound(r)) + ',' + QByteArray::number(qRound(g)) + ',' +
          QByteArray::number(qRound(b)) + ')';
    opacity = QByteArray::number(a, 'g', 3);
    return true;
}

QByteArray opacityOf(const QByteArray& property) {
    if (property == "fill" || property == "stroke") return property + "-opacity";
    return property.left(property.indexOf('-')) + "-opacity";  // stop-color, flood-color
}

// Colours with alpha, which Qt draws black: as rgb() and an opacity, in style sheets and
// attributes alike.
QByteArray splitAlphaColours(const QByteArray& svg) {
    static const QRegularExpression declaration(
        QStringLiteral(R"re((?<![\w-])(fill|stroke|stop-color|flood-color)\s*:\s*(rgba?\([^)]*\)|#[0-9a-fA-F]{8}\b|#[0-9a-fA-F]{4}\b))re"));
    static const QRegularExpression attribute(
        QStringLiteral(R"re((?<![\w-])(fill|stroke|stop-color|flood-color)\s*=\s*"(rgba?\([^)"]*\)|#[0-9a-fA-F]{8}|#[0-9a-fA-F]{4})")re"));
    QString text = QString::fromUtf8(svg);
    if (!text.contains(QLatin1String("rgb")) && !text.contains(u'#')) return svg;
    bool changed = false;
    for (const QRegularExpression* re : {&declaration, &attribute}) {
        const bool isAttribute = re == &attribute;
        QString out;
        qsizetype at = 0;
        for (auto it = re->globalMatch(text); it.hasNext();) {
            const QRegularExpressionMatch m = it.next();
            QByteArray rgb, opacity;
            if (!splitAlpha(m.captured(2).toUtf8(), rgb, opacity)) continue;
            const QByteArray property = m.captured(1).toUtf8();
            const QByteArray other = opacityOf(property);
            out += text.mid(at, m.capturedStart() - at);
            if (isAttribute) {
                // Its opacity as another attribute, unless the element already has one.
                const qsizetype open = text.lastIndexOf(u'<', m.capturedStart());
                const qsizetype close = text.indexOf(u'>', m.capturedEnd());
                const QString tag = text.mid(open, close - open);
                out += QString::fromUtf8(property + "=\"" + rgb + '"');
                if (!tag.contains(QString::fromUtf8(other + '=')))
                    out += QString::fromUtf8(' ' + other + "=\"" + opacity + '"');
            } else {
                out += QString::fromUtf8(property + ':' + rgb + ';' + other + ':' + opacity);
            }
            at = m.capturedEnd();
            changed = true;
        }
        if (at > 0) text = out + text.mid(at);
    }
    return changed ? text.toUtf8() : svg;
}

// feDropShadow, which Qt draws as a black shape, as the primitives it is made of (blur the
// shape's alpha, move it, colour it, and put the shape over it), which Qt draws.
QByteArray expandDropShadows(const QByteArray& svg) {
    if (!svg.contains("<feDropShadow")) return svg;
    static const QRegularExpression shadow(QStringLiteral(R"re(<feDropShadow\b([^>]*?)/?>(\s*</feDropShadow>)?)re"));
    static const QRegularExpression attribute(QStringLiteral(R"re(([\w:-]+)\s*=\s*"([^"]*)")re"));
    QString text = QString::fromUtf8(svg);
    QString out;
    qsizetype at = 0;
    int n = 0;
    for (auto it = shadow.globalMatch(text); it.hasNext();) {
        const QRegularExpressionMatch m = it.next();
        QHash<QString, QString> a;
        for (auto attrs = attribute.globalMatch(m.captured(1)); attrs.hasNext();) {
            const QRegularExpressionMatch am = attrs.next();
            a.insert(am.captured(1), am.captured(2));
        }
        const QString id = QStringLiteral("plumaShadow%1").arg(++n);
        const QString source = a.value(QStringLiteral("in"), QStringLiteral("SourceGraphic"));
        const QString alpha = source == u"SourceGraphic" ? QStringLiteral("SourceAlpha") : source;
        QString result = a.value(QStringLiteral("result"));
        out += text.mid(at, m.capturedStart() - at);
        out += QStringLiteral("<feGaussianBlur in=\"%1\" stdDeviation=\"%2\" result=\"%3b\"/>")
                   .arg(alpha, a.value(QStringLiteral("stdDeviation"), QStringLiteral("2")), id);
        out += QStringLiteral("<feOffset in=\"%1b\" dx=\"%2\" dy=\"%3\" result=\"%1o\"/>")
                   .arg(id, a.value(QStringLiteral("dx"), QStringLiteral("2")), a.value(QStringLiteral("dy"), QStringLiteral("2")));
        out += QStringLiteral("<feFlood flood-color=\"%1\" flood-opacity=\"%2\" result=\"%3f\"/>")
                   .arg(a.value(QStringLiteral("flood-color"), QStringLiteral("black")),
                        a.value(QStringLiteral("flood-opacity"), QStringLiteral("1")), id);
        out += QStringLiteral("<feComposite in=\"%1f\" in2=\"%1o\" operator=\"in\" result=\"%1s\"/>").arg(id);
        out += QStringLiteral("<feMerge%1><feMergeNode in=\"%2s\"/><feMergeNode in=\"%3\"/></feMerge>")
                   .arg(result.isEmpty() ? QString() : QStringLiteral(" result=\"%1\"").arg(result), id, source);
        at = m.capturedEnd();
    }
    out += text.mid(at);
    return out.toUtf8();
}

// <clipPath> and <mask> outside <defs>, which Qt draws as black shapes, inside one.
QByteArray wrapClipPaths(const QByteArray& svg) {
    if (!svg.contains("<clipPath") && !svg.contains("<mask")) return svg;
    static const QRegularExpression element(
        QStringLiteral(R"re(<(clipPath|mask)\b[^>]*?(/>|>.*?</\1\s*>))re"), QRegularExpression::DotMatchesEverythingOption);
    const QString text = QString::fromUtf8(svg);
    QString out;
    qsizetype at = 0;
    for (auto it = element.globalMatch(text); it.hasNext();) {
        const QRegularExpressionMatch m = it.next();
        // Inside a <defs> already: a <defs> opened before it and not closed since.
        const qsizetype open = text.lastIndexOf(QLatin1String("<defs"), m.capturedStart());
        const qsizetype close = text.lastIndexOf(QLatin1String("</defs"), m.capturedStart());
        if (open >= 0 && open > close) continue;
        out += text.mid(at, m.capturedStart() - at);
        out += QLatin1String("<defs>") + m.captured(0) + QLatin1String("</defs>");
        at = m.capturedEnd();
    }
    if (at == 0) return svg;
    out += text.mid(at);
    return out.toUtf8();
}

using Declarations = QList<QPair<QString, QString>>;

Declarations declarationsOf(const QString& body) {
    Declarations out;
    for (const QString& part : body.split(u';')) {
        const qsizetype colon = part.indexOf(u':');
        if (colon < 0) continue;
        const QString name = part.left(colon).trimmed();
        const QString value = part.mid(colon + 1).trimmed();
        if (!name.isEmpty() && !value.isEmpty()) out.append({name, value});
    }
    return out;
}

// Rules with simple selectors ("text", ".muted", "rect.card", "*") written into the style
// attribute of each element they match. Qt applies a class's colour, but drops it when the
// element sets a stroke or fill property of its own (class="muted" stroke-width="2" draws
// nothing); from the style attribute it draws both.
QByteArray inlineSimpleRules(const QByteArray& svg, const QList<QByteArray>& sheets) {
    struct Rule {
        int specificity;
        int order;
        QString tag;    // empty: any
        QString klass;  // empty: none
        Declarations declarations;
    };
    static const QRegularExpression simple(QStringLiteral(R"re(^(\*|[A-Za-z][\w-]*)?(?:\.([\w-]+))?$)re"));
    QList<Rule> rules;
    for (const QByteArray& sheet : sheets) {
        const QString css = QString::fromUtf8(sheet);
        static const QRegularExpression rule(QStringLiteral(R"re(([^{}@]+)\{([^{}]*)\})re"));
        for (auto it = rule.globalMatch(css); it.hasNext();) {
            const QRegularExpressionMatch m = it.next();
            const Declarations declarations = declarationsOf(m.captured(2));
            if (declarations.isEmpty()) continue;
            for (const QString& selector : m.captured(1).split(u',')) {
                const QString sel = selector.trimmed();
                const QRegularExpressionMatch sm = simple.match(sel);
                if (sel.isEmpty() || !sm.hasMatch()) continue;
                QString tag = sm.captured(1);
                if (tag == u"*") tag.clear();
                const QString klass = sm.captured(2);
                rules.append({(klass.isEmpty() ? 0 : 10) + (tag.isEmpty() ? 0 : 1), int(rules.size()), tag, klass, declarations});
            }
        }
    }
    if (rules.isEmpty()) return svg;
    std::stable_sort(rules.begin(), rules.end(), [](const Rule& a, const Rule& b) {
        return a.specificity != b.specificity ? a.specificity < b.specificity : a.order < b.order;
    });

    static const QRegularExpression startTag(QStringLiteral(R"re(<([A-Za-z][\w:-]*)((?:\s+[\w:-]+\s*=\s*(?:"[^"]*"|'[^']*'))*)\s*(/?)>)re"));
    static const QRegularExpression classAttr(QStringLiteral(R"re(\sclass\s*=\s*(?:"([^"]*)"|'([^']*)'))re"));
    static const QRegularExpression styleAttr(QStringLiteral(R"re(\sstyle\s*=\s*(?:"([^"]*)"|'([^']*)'))re"));
    const QString text = QString::fromUtf8(svg);
    QString out;
    qsizetype at = 0;
    for (auto it = startTag.globalMatch(text); it.hasNext();) {
        const QRegularExpressionMatch m = it.next();
        const QString tag = m.captured(1);
        if (tag == u"style" || tag == u"script") continue;
        QString attributes = m.captured(2);
        const QRegularExpressionMatch cm = classAttr.match(attributes);
        const QStringList classes =
            cm.hasMatch() ? (cm.captured(1) + cm.captured(2)).split(u' ', Qt::SkipEmptyParts) : QStringList();
        Declarations merged;
        auto set = [&merged](const QString& name, const QString& value) {
            for (auto& d : merged)
                if (d.first == name) {
                    d.second = value;
                    return;
                }
            merged.append({name, value});
        };
        bool matched = false;
        for (const Rule& r : rules) {
            if (!r.tag.isEmpty() && r.tag != tag) continue;
            if (!r.klass.isEmpty() && !classes.contains(r.klass)) continue;
            if (r.tag.isEmpty() && r.klass.isEmpty() && tag == u"svg") continue;
            matched = true;
            for (const auto& [name, value] : r.declarations) set(name, value);
        }
        if (!matched) continue;
        // The element's own style attribute comes last: it wins.
        const QRegularExpressionMatch stm = styleAttr.match(attributes);
        if (stm.hasMatch()) {
            for (const auto& [name, value] : declarationsOf(stm.captured(1) + stm.captured(2))) set(name, value);
            attributes.remove(stm.capturedStart(), stm.capturedLength());
        }
        QStringList style;
        for (const auto& [name, value] : merged) style.append(name + u':' + QString(value).replace(u'"', u'\''));
        out += text.mid(at, m.capturedStart() - at);
        out += u'<' + tag + attributes + QStringLiteral(" style=\"") + style.join(u';') + u'"' + m.captured(3) + u'>';
        at = m.capturedEnd();
    }
    if (at == 0) return svg;
    out += text.mid(at);
    return out.toUtf8();
}

struct Style {
    qsizetype start = 0;  // of the CSS text, inside <style>
    qsizetype end = 0;
};

// The CSS texts of the <style> elements.
QList<Style> styles(const QByteArray& svg) {
    QList<Style> out;
    const QByteArray lower = svg.toLower();
    qsizetype i = 0;
    for (;;) {
        const qsizetype tag = lower.indexOf("<style", i);
        if (tag < 0) break;
        const qsizetype open = lower.indexOf('>', tag);
        if (open < 0) break;
        if (lower[open - 1] == '/') {  // <style/>
            i = open + 1;
            continue;
        }
        const qsizetype close = lower.indexOf("</style", open);
        if (close < 0) break;
        out.append({open + 1, close});
        i = close;
    }
    return out;
}

}  // namespace

bool dependsOnAppearance(const QByteArray& svg) {
    return svg.contains("prefers-color-scheme");
}

QByteArray resolve(const QByteArray& svg, bool dark) {
    if (svg.startsWith("\x1f\x8b")) return svg;  // gzip: Qt reads .svgz itself

    // The rules of every <style>, and the custom properties they set.
    Variables base, chosen;
    const QList<Style> found = styles(svg);
    QList<QByteArray> sheets;
    for (const Style& s : found) {
        QByteArray css = svg.mid(s.start, s.end - s.start);
        if (css.trimmed().startsWith("<![CDATA[")) {
            css = css.trimmed();
            css = css.mid(9, css.endsWith("]]>") ? css.size() - 12 : -1);
        }
        sheets.append(rules(css, dark, base, chosen));
    }
    for (auto it = chosen.cbegin(); it != chosen.cend(); ++it) base.insert(it.key(), it.value());

    QByteArray out;
    qsizetype at = 0;
    for (qsizetype n = 0; n < found.size(); ++n) {
        out += svg.mid(at, found[n].start - at);
        out += "<![CDATA[" + sheets[n] + "]]>";
        at = found[n].end;
    }
    out += svg.mid(at);
    if (!base.isEmpty()) {
        out = substitute(out, base);
        for (QByteArray& sheet : sheets) sheet = substitute(sheet, base);
    }
    out = splitAlphaColours(out);
    for (QByteArray& sheet : sheets) sheet = splitAlphaColours(sheet);
    out = wrapClipPaths(expandDropShadows(inlineSimpleRules(out, sheets)));
    return out == svg ? svg : out;
}

}  // namespace plumacode::svgcss

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "core/ThemeImport.h"

#include <QCoreApplication>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QHash>
#include <QList>
#include <QSet>
#include <QXmlStreamReader>

#include "core/Jsonc.h"
#include "core/Theme.h"

namespace plumacode::themeimport {

namespace {

// "#RRGGBB" from "#RGB", "#RRGGBB" or "#RRGGBBAA" (the alpha is dropped); "" if not a colour.
QString colour(const QString& value) {
    QString v = value.trimmed();
    if (!v.startsWith(u'#')) return {};
    v = v.mid(1);
    if (v.size() == 3) v = QString(v[0]) + v[0] + v[1] + v[1] + v[2] + v[2];
    if (v.size() == 8) v.truncate(6);
    bool ok = false;
    v.toUInt(&ok, 16);
    return ok && v.size() == 6 ? QStringLiteral("#") + v.toUpper() : QString();
}

// A colour with its transparency (#RGBA, #RRGGBBAA) laid over `background` (#RRGGBB), as it
// shows: for the faint ones (white space, E-30), which are mostly transparency.
QString blended(const QString& value, const QString& background) {
    QString v = value.trimmed();
    if (!v.startsWith(u'#')) return {};
    v = v.mid(1);
    if (v.size() == 4) v = QString(v[0]) + v[0] + v[1] + v[1] + v[2] + v[2] + v[3] + v[3];
    if (v.size() != 8 || background.size() != 7) return colour(value);
    bool ok = false;
    const uint rgba = v.toUInt(&ok, 16);
    const uint under = background.mid(1).toUInt(nullptr, 16);
    if (!ok) return {};
    const int alpha = int(rgba & 0xFF);
    auto channel = [&](int shift) {
        const int f = int((rgba >> (shift + 8)) & 0xFF), b = int((under >> shift) & 0xFF);
        return (b * (255 - alpha) + f * alpha + 127) / 255;
    };
    return QStringLiteral("#%1%2%3").arg(channel(16), 2, 16, QLatin1Char('0')).arg(channel(8), 2, 16, QLatin1Char('0')).arg(channel(0), 2, 16, QLatin1Char('0')).toUpper();
}

// The PlumaCode syntax category of a TextMate scope, or "".
QString category(const QString& scope) {
    static const QList<std::pair<const char*, const char*>> prefixes = {
        {"comment", "comment"},
        {"string", "string"},
        {"constant.numeric", "number"},
        {"keyword.operator", "operator"},
        {"keyword.control.directive", "preprocessor"},
        {"meta.preprocessor", "preprocessor"},
        {"keyword", "keyword"},
        {"storage", "keyword"},
        {"markup.heading", "heading"},
        {"entity.name.section", "heading"},
        {"markup.italic", "emphasis"},
        {"markup.bold", "emphasis"},
        {"markup.underline.link", "link"},
        {"string.other.link", "link"},
    };
    const QString s = scope.trimmed();
    for (const auto& [prefix, name] : prefixes)
        if (s == QLatin1String(prefix) || s.startsWith(QLatin1String(prefix) + u'.')) return QString::fromLatin1(name);
    return {};
}

// Luminance under one half: a dark background.
bool isDark(const QString& background) {
    const uint rgb = background.mid(1).toUInt(nullptr, 16);
    const double l = (0.299 * ((rgb >> 16) & 0xFF) + 0.587 * ((rgb >> 8) & 0xFF) + 0.114 * (rgb & 0xFF)) / 255;
    return l < 0.5;
}

class Builder {
public:
    explicit Builder(const QString& name) : name_(name) {}
    void set(const QStringList& path, const QJsonValue& value) {
        if (!value.isString() || !value.toString().isEmpty()) values_.append({path, value});
    }
    QByteArray text(bool dark, const QString& from) const {
        QByteArray out = QStringLiteral("// %1: imported from %2 by PlumaCode. What it does not set comes from the built-in %3 theme.\n{\n}\n")
                             .arg(name_, from, dark ? QStringLiteral("dark") : QStringLiteral("light"))
                             .toUtf8();
        QList<std::pair<QStringList, QJsonValue>> all{{{QStringLiteral("name")}, name_},
                                                      {{QStringLiteral("base")}, dark ? QStringLiteral("dark") : QStringLiteral("light")},
                                                      {{QStringLiteral("dark")}, dark}};
        all += values_;
        // Written in reverse: setJsoncValue adds a new member at the start of its object.
        for (qsizetype i = all.size() - 1; i >= 0; --i)
            if (const auto edited = setJsoncValue(out, all[i].first, all[i].second)) out = *edited;
        return out;
    }

private:
    QString name_;
    QList<std::pair<QStringList, QJsonValue>> values_;
};

void setStyle(Builder& b, const QString& token, const QString& fg, const QString& fontStyle) {
    if (!fg.isEmpty()) b.set({QStringLiteral("syntax"), token, QStringLiteral("color")}, fg);
    if (!fontStyle.isNull()) {
        b.set({QStringLiteral("syntax"), token, QStringLiteral("bold")}, fontStyle.contains(QLatin1String("bold")));
        b.set({QStringLiteral("syntax"), token, QStringLiteral("italic")}, fontStyle.contains(QLatin1String("italic")));
    }
}

}  // namespace

namespace {

struct TmRule {
    QString scope;
    QHash<QString, QString> settings;
};

// A TextMate theme: an XML property list, <dict> with "name" and "settings" (an <array> of
// <dict>s, the first without "scope": the editor's colours).
std::optional<QList<TmRule>> parseTmTheme(const QByteArray& xml, QString* themeName, QString* error) {
    using Rule = TmRule;
    QList<Rule> rules;
    QXmlStreamReader r(xml);
    QString key;
    int depth = 0;           // of <dict>s
    bool inSettingsArray = false;
    Rule rule;
    bool inRuleSettings = false;
    while (!r.atEnd()) {
        r.readNext();
        if (r.isStartElement()) {
            const QStringView tag = r.name();
            if (tag == QLatin1String("dict")) {
                ++depth;
                if (inSettingsArray && depth == 2) rule = {};
                if (inSettingsArray && depth == 3) inRuleSettings = true;
            } else if (tag == QLatin1String("array")) {
                if (depth == 1 && key == QLatin1String("settings")) inSettingsArray = true;
            } else if (tag == QLatin1String("key")) {
                key = r.readElementText();
            } else if (tag == QLatin1String("string")) {
                const QString text = r.readElementText();
                if (depth == 1 && key == QLatin1String("name")) {
                    if (themeName) *themeName = text;
                } else if (inSettingsArray && depth == 2 && key == QLatin1String("scope")) {
                    rule.scope = text;
                } else if (inRuleSettings) {
                    rule.settings.insert(key, text);
                }
            }
        } else if (r.isEndElement()) {
            const QStringView tag = r.name();
            if (tag == QLatin1String("dict")) {
                if (inSettingsArray && depth == 3) inRuleSettings = false;
                if (inSettingsArray && depth == 2) rules.append(rule);
                --depth;
            } else if (tag == QLatin1String("array") && depth == 1) {
                inSettingsArray = false;
            }
        }
    }
    if (r.hasError() || rules.isEmpty()) {
        if (error) *error = r.hasError() ? r.errorString() : QCoreApplication::translate("Theme", "not a TextMate theme");
        return std::nullopt;
    }
    return rules;
}

// T-17: VS Code's tokenColors from a TextMate theme's rules (the first, the editor's, left out).
QJsonArray tokenColorsOf(const QList<TmRule>& rules) {
    QJsonArray out;
    for (qsizetype i = 1; i < rules.size(); ++i) {
        QJsonObject settings;
        for (auto it = rules[i].settings.cbegin(); it != rules[i].settings.cend(); ++it) settings.insert(it.key(), it.value());
        out.append(QJsonObject{{QStringLiteral("scope"), rules[i].scope}, {QStringLiteral("settings"), settings}});
    }
    return out;
}

// T-17: the theme with what it includes, as VS Code reads it: its colours over theirs, its
// rules first (here, the first rule of a category wins).
std::optional<QJsonObject> resolveVsCode(QJsonObject root, const QString& path, const Loader& load, int depth, QString* error) {
    auto fail = [error](const QString& message) -> std::optional<QJsonObject> {
        if (error) *error = message;
        return std::nullopt;
    };
    if (depth > 8) return fail(QCoreApplication::translate("Theme", "the themes include each other"));
    auto loadFile = [&](const QString& relative) -> std::optional<QByteArray> {
        if (!load) return std::nullopt;
        return load(resolvePath(path, relative));
    };
    // "tokenColors": "./file": its rules.
    if (const QJsonValue tokens = root.value(QLatin1String("tokenColors")); tokens.isString()) {
        const std::optional<QByteArray> data = loadFile(tokens.toString());
        if (!data) return fail(QCoreApplication::translate("Theme", "%1 is not there").arg(tokens.toString()));
        QJsonArray rules;
        if (tokens.toString().endsWith(QLatin1String(".tmTheme"), Qt::CaseInsensitive)) {
            const std::optional<QList<TmRule>> tm = parseTmTheme(*data, nullptr, error);
            if (!tm) return std::nullopt;
            rules = tokenColorsOf(*tm);
        } else {
            const QJsonDocument doc = parseJsonc(*data);
            rules = doc.isArray() ? doc.array() : doc.object().value(QLatin1String("tokenColors")).toArray();
        }
        root.insert(QStringLiteral("tokenColors"), rules);
    }
    const QString include = root.value(QLatin1String("include")).toString();
    if (include.isEmpty()) return root;
    const std::optional<QByteArray> data = loadFile(include);
    if (!data) return fail(QCoreApplication::translate("Theme", "%1, which it includes, is not there").arg(include));
    QString parseError;
    const QJsonObject included = parseJsonc(*data, &parseError).object();
    if (included.isEmpty()) return fail(QStringLiteral("%1: %2").arg(include, parseError));
    const std::optional<QJsonObject> base = resolveVsCode(included, resolvePath(path, include), load, depth + 1, error);
    if (!base) return std::nullopt;
    QJsonObject colors = base->value(QLatin1String("colors")).toObject();
    const QJsonObject own = root.value(QLatin1String("colors")).toObject();
    for (auto it = own.begin(); it != own.end(); ++it) colors.insert(it.key(), it.value());
    QJsonArray rules = root.value(QLatin1String("tokenColors")).toArray();
    for (const QJsonValue& v : base->value(QLatin1String("tokenColors")).toArray()) rules.append(v);
    QJsonObject merged = root;
    merged.remove(QStringLiteral("include"));
    merged.insert(QStringLiteral("colors"), colors);
    merged.insert(QStringLiteral("tokenColors"), rules);
    if (!merged.contains(QLatin1String("type")) && base->contains(QLatin1String("type"))) merged.insert(QStringLiteral("type"), base->value(QLatin1String("type")));
    return merged;
}

}  // namespace

std::optional<QByteArray> fromVsCode(const QByteArray& json, const QString& name, QString* error, const QString& path, const Loader& load) {
    QString parseError;
    const QJsonObject file = parseJsonc(json, &parseError).object();
    if (file.isEmpty() || (!file.contains(QLatin1String("colors")) && !file.contains(QLatin1String("tokenColors")) &&
                           !file.contains(QLatin1String("include")))) {
        if (error) *error = parseError.isEmpty() ? QCoreApplication::translate("Theme", "not a VS Code colour theme") : parseError;
        return std::nullopt;
    }
    const std::optional<QJsonObject> resolved = resolveVsCode(file, path, load, 0, error);
    if (!resolved) return std::nullopt;
    const QJsonObject& root = *resolved;
    const QJsonObject colors = root.value(QLatin1String("colors")).toObject();
    auto c = [&colors](const char* key) { return colour(colors.value(QLatin1String(key)).toString()); };
    const QString background = c("editor.background");
    const QString type = root.value(QLatin1String("type")).toString();
    // The editor's background says it best: some themes declare the wrong "type" (Tokyo Night
    // Light says "dark"; VS Code goes by the extension's package.json instead).
    const bool dark = !background.isEmpty() ? isDark(background) : type == QLatin1String("dark") || type == QLatin1String("hc");
    Builder b(name.isEmpty() ? root.value(QLatin1String("name")).toString() : name);
    const QList<std::pair<const char*, const char*>> editor = {
        {"editor.background", "background"},           {"editor.foreground", "foreground"},
        {"editorCursor.foreground", "caret"},          {"editor.selectionBackground", "selection"},
        {"editor.lineHighlightBackground", "currentLine"}, {"editorLineNumber.foreground", "lineNumber"},
        {"editorGutter.background", "lineNumberBackground"}, {"editorGutter.addedBackground", "diffAdded"},
        {"editorGutter.modifiedBackground", "diffModified"}, {"editorGutter.deletedBackground", "diffDeleted"},
    };
    // Colours with transparency (a selection, the current line: #RRGGBBAA) as they show over the
    // editor, not opaque: Catppuccin Latte's current line came out dark on its light editor.
    for (const auto& [from, to] : editor) {
        const QString value = colors.value(QLatin1String(from)).toString();
        b.set({QStringLiteral("editor"), QString::fromLatin1(to)},
              background.isEmpty() || QLatin1String(from) == QLatin1String("editor.background") ? c(from) : blended(value, background));
    }
    if (c("editorGutter.background").isEmpty()) b.set({QStringLiteral("editor"), QStringLiteral("lineNumberBackground")}, background);
    // E-30: the dots and lines of white space, as they show over the editor.
    if (const QString whitespace = colors.value(QLatin1String("editorWhitespace.foreground")).toString(); !whitespace.isEmpty() && !background.isEmpty())
        b.set({QStringLiteral("editor"), QStringLiteral("whitespace")}, blended(whitespace, background));
    // E-31: the bracket pairs' colours, as many as the theme gives in a row (VS Code has six).
    QJsonArray brackets;
    for (int i = 1; i <= 6; ++i) {
        const QString value = c(QStringLiteral("editorBracketHighlight.foreground%1").arg(i).toLatin1().constData());
        if (value.isEmpty()) break;
        brackets.append(value);
    }
    if (!brackets.isEmpty()) b.set({QStringLiteral("editor"), QStringLiteral("brackets")}, brackets);
    b.set({QStringLiteral("editor"), QStringLiteral("unmatchedBracket")}, c("editorBracketHighlight.unexpectedBracket.foreground"));
    // TM-04: the terminal's colours (its selection as it shows over the terminal).
    const QString terminalBackground = c("terminal.background").isEmpty() ? background : c("terminal.background");
    b.set({QStringLiteral("terminal"), QStringLiteral("background")}, c("terminal.background"));
    b.set({QStringLiteral("terminal"), QStringLiteral("foreground")}, c("terminal.foreground"));
    b.set({QStringLiteral("terminal"), QStringLiteral("cursor")}, c("terminalCursor.foreground"));
    if (const QString selection = colors.value(QLatin1String("terminal.selectionBackground")).toString(); !selection.isEmpty())
        b.set({QStringLiteral("terminal"), QStringLiteral("selection")},
              terminalBackground.isEmpty() ? colour(selection) : blended(selection, terminalBackground));
    for (const char* name : Theme::ansiNames()) {
        QString key = QString::fromLatin1(name);
        key[0] = key[0].toUpper();
        b.set({QStringLiteral("terminal"), QString::fromLatin1(name)}, c(("terminal.ansi" + key).toLatin1().constData()));
    }
    // The window, when the theme colours it.
    const QList<std::pair<const char*, const char*>> ui = {
        {"sideBar.background", "background"},     {"sideBar.foreground", "text"},
        {"list.activeSelectionBackground", "highlight"}, {"list.activeSelectionForeground", "highlightText"},
        {"editorWidget.background", "panel"},     {"editorWidget.foreground", "panelText"},
        {"input.background", "field"},            {"input.foreground", "fieldText"},
        {"button.background", "button"},         {"button.foreground", "buttonText"},
        {"tab.activeBackground", "activeTab"},    {"tab.activeForeground", "activeTabText"},
        {"statusBar.background", "statusBar"},    {"statusBar.foreground", "statusBarText"},
        {"menu.background", "menu"},              {"menu.foreground", "menuText"},
        {"panel.border", "border"},               {"focusBorder", "activeBorder"},
        {"scrollbarSlider.background", "scrollBarHandle"},
    };
    for (const auto& [from, to] : ui) b.set({QStringLiteral("ui"), QString::fromLatin1(to)}, c(from));
    // The syntax: the first rule of each category wins, as the most general one comes first.
    QSet<QString> done;
    for (const QJsonValue& v : root.value(QLatin1String("tokenColors")).toArray()) {
        const QJsonObject rule = v.toObject();
        const QJsonObject settings = rule.value(QLatin1String("settings")).toObject();
        QStringList scopes;
        const QJsonValue scope = rule.value(QLatin1String("scope"));
        if (scope.isArray())
            for (const QJsonValue& s : scope.toArray()) scopes << s.toString();
        else
            scopes = scope.toString().split(u',');
        const QString fg = colour(settings.value(QLatin1String("foreground")).toString());
        const QJsonValue font = settings.value(QLatin1String("fontStyle"));
        for (const QString& s : scopes) {
            const QString token = category(s);
            if (token.isEmpty() || done.contains(token)) continue;
            done.insert(token);
            setStyle(b, token, fg, font.isString() ? font.toString() : QString());
        }
    }
    return b.text(dark, QStringLiteral("VS Code"));
}

QString resolvePath(const QString& from, const QString& relative) {
    const qsizetype slash = from.lastIndexOf(u'/');
    const QString folder = slash < 0 ? QString() : from.left(slash + 1);
    QString path = QDir::cleanPath(folder + relative);
    if (path.startsWith(QLatin1String("./"))) path = path.mid(2);
    return path;
}

QList<ExtensionTheme> extensionThemes(const QByteArray& packageJson, const QString& folder) {
    QList<ExtensionTheme> out;
    const QJsonObject package = parseJsonc(packageJson).object();
    const QString base = folder.isEmpty() || folder.endsWith(u'/') ? folder : folder + u'/';
    for (const QJsonValue& v : package.value(QLatin1String("contributes")).toObject().value(QLatin1String("themes")).toArray()) {
        const QJsonObject theme = v.toObject();
        const QString path = theme.value(QLatin1String("path")).toString();
        if (path.isEmpty()) continue;
        QString label = theme.value(QLatin1String("label")).toString();
        if (label.isEmpty()) label = theme.value(QLatin1String("id")).toString();
        if (label.isEmpty()) label = path.section(u'/', -1).section(u'.', 0, 0);
        out.append({label, resolvePath(base, path)});
    }
    return out;
}

std::optional<QByteArray> fromTmTheme(const QByteArray& xml, const QString& name, QString* error) {
    QString themeName;
    const std::optional<QList<TmRule>> parsed = parseTmTheme(xml, &themeName, error);
    if (!parsed) return std::nullopt;
    const QList<TmRule>& rules = *parsed;
    Builder b(name.isEmpty() ? themeName : name);
    const QHash<QString, QString>& general = rules.first().settings;
    auto g = [&general](const char* key) { return colour(general.value(QLatin1String(key))); };
    const QString background = g("background");
    b.set({QStringLiteral("editor"), QStringLiteral("background")}, background);
    b.set({QStringLiteral("editor"), QStringLiteral("foreground")}, g("foreground"));
    b.set({QStringLiteral("editor"), QStringLiteral("caret")}, g("caret"));
    b.set({QStringLiteral("editor"), QStringLiteral("selection")}, g("selection"));
    b.set({QStringLiteral("editor"), QStringLiteral("currentLine")}, g("lineHighlight"));
    b.set({QStringLiteral("editor"), QStringLiteral("lineNumber")}, g("gutterForeground"));
    b.set({QStringLiteral("editor"), QStringLiteral("lineNumberBackground")}, g("gutter").isEmpty() ? background : g("gutter"));
    QSet<QString> done;
    for (qsizetype i = 1; i < rules.size(); ++i) {
        for (const QString& s : rules[i].scope.split(u',')) {
            const QString token = category(s);
            if (token.isEmpty() || done.contains(token)) continue;
            done.insert(token);
            setStyle(b, token, colour(rules[i].settings.value(QStringLiteral("foreground"))),
                     rules[i].settings.contains(QStringLiteral("fontStyle")) ? rules[i].settings.value(QStringLiteral("fontStyle"))
                                                                             : QString());
        }
    }
    return b.text(!background.isEmpty() && isDark(background), QStringLiteral("TextMate"));
}

std::optional<QByteArray> convert(const QByteArray& data, const QString& name, QString* error, const QString& path, const Loader& load) {
    const QByteArray start = data.trimmed().left(200);
    if (start.startsWith("<?xml") || start.startsWith("<plist") || start.contains("<!DOCTYPE plist")) return fromTmTheme(data, name, error);
    const QJsonObject root = parseJsonc(data).object();
    if (root.contains(QLatin1String("tokenColors")) || root.contains(QLatin1String("colors")) || root.contains(QLatin1String("include")))
        return fromVsCode(data, name, error, path, load);
    if (error) error->clear();
    return std::nullopt;  // a PlumaCode theme (or not a theme: Theme::load says)
}

}  // namespace plumacode::themeimport

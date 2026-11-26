// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "core/ThemeImport.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QHash>
#include <QList>
#include <QSet>
#include <QXmlStreamReader>

#include "core/Jsonc.h"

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

std::optional<QByteArray> fromVsCode(const QByteArray& json, const QString& name, QString* error) {
    QString parseError;
    const QJsonObject root = parseJsonc(json, &parseError).object();
    if (root.isEmpty() || (!root.contains(QLatin1String("colors")) && !root.contains(QLatin1String("tokenColors")))) {
        if (error) *error = parseError.isEmpty() ? QCoreApplication::translate("Theme", "not a VS Code colour theme") : parseError;
        return std::nullopt;
    }
    const QJsonObject colors = root.value(QLatin1String("colors")).toObject();
    auto c = [&colors](const char* key) { return colour(colors.value(QLatin1String(key)).toString()); };
    const QString background = c("editor.background");
    const QString type = root.value(QLatin1String("type")).toString();
    const bool dark = type == QLatin1String("dark") || type == QLatin1String("hc") ||
                      (type.isEmpty() && !background.isEmpty() && isDark(background));
    Builder b(name.isEmpty() ? root.value(QLatin1String("name")).toString() : name);
    const QList<std::pair<const char*, const char*>> editor = {
        {"editor.background", "background"},           {"editor.foreground", "foreground"},
        {"editorCursor.foreground", "caret"},          {"editor.selectionBackground", "selection"},
        {"editor.lineHighlightBackground", "currentLine"}, {"editorLineNumber.foreground", "lineNumber"},
        {"editorGutter.background", "lineNumberBackground"}, {"editorGutter.addedBackground", "diffAdded"},
        {"editorGutter.modifiedBackground", "diffModified"}, {"editorGutter.deletedBackground", "diffDeleted"},
    };
    for (const auto& [from, to] : editor) b.set({QStringLiteral("editor"), QString::fromLatin1(to)}, c(from));
    if (c("editorGutter.background").isEmpty()) b.set({QStringLiteral("editor"), QStringLiteral("lineNumberBackground")}, background);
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

std::optional<QByteArray> fromTmTheme(const QByteArray& xml, const QString& name, QString* error) {
    // An XML property list: <dict> with "name" and "settings" (an <array> of <dict>s, the first
    // without "scope": the editor's colours).
    struct Rule {
        QString scope;
        QHash<QString, QString> settings;
    };
    QList<Rule> rules;
    QString themeName;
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
                if (depth == 1 && key == QLatin1String("name")) themeName = text;
                else if (inSettingsArray && depth == 2 && key == QLatin1String("scope")) rule.scope = text;
                else if (inRuleSettings) rule.settings.insert(key, text);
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

std::optional<QByteArray> convert(const QByteArray& data, const QString& name, QString* error) {
    const QByteArray start = data.trimmed().left(200);
    if (start.startsWith("<?xml") || start.startsWith("<plist") || start.contains("<!DOCTYPE plist")) return fromTmTheme(data, name, error);
    const QJsonObject root = parseJsonc(data).object();
    if (root.contains(QLatin1String("tokenColors")) || root.contains(QLatin1String("colors"))) return fromVsCode(data, name, error);
    if (error) error->clear();
    return std::nullopt;  // a PlumaCode theme (or not a theme: Theme::load says)
}

}  // namespace plumacode::themeimport

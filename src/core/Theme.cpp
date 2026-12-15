// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "core/Theme.h"

#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>

#include <cmath>

#include "core/Jsonc.h"

namespace plumacode {

namespace {

// "#RRGGBB" or "#RGB".
std::optional<Rgb> parseColor(const QString& text) {
    if (!text.startsWith(u'#')) return std::nullopt;
    QString hex = text.mid(1);
    if (hex.size() == 3) {
        const QChar short3[3] = {hex[0], hex[1], hex[2]};
        hex.clear();
        for (QChar ch : short3) hex += QString(2, ch);
    }
    if (hex.size() != 6) return std::nullopt;
    bool ok = false;
    const uint value = hex.toUInt(&ok, 16);
    return ok ? std::optional<Rgb>(value) : std::nullopt;
}

class Reader {
public:
    explicit Reader(QString* error) : error_(error) {}
    bool ok() const { return ok_; }

    void color(const QJsonObject& o, const char* key, Rgb& out) {
        const QJsonValue v = o.value(QLatin1StringView(key));
        if (v.isUndefined()) return;
        const auto c = parseColor(v.toString());
        if (c)
            out = *c;
        else
            fail(QStringLiteral("\"%1\" is not a colour (#RRGGBB)").arg(QLatin1StringView(key)));
    }
    void number(const QJsonObject& o, const char* key, double& out, double min, double max) {
        const QJsonValue v = o.value(QLatin1StringView(key));
        if (v.isUndefined()) return;
        if (!v.isDouble() || v.toDouble() < min || v.toDouble() > max)
            fail(QStringLiteral("\"%1\" must be a number between %2 and %3").arg(QLatin1StringView(key)).arg(min).arg(max));
        else
            out = v.toDouble();
    }
    void string(const QJsonObject& o, const char* key, QString& out) {
        const QJsonValue v = o.value(QLatin1StringView(key));
        if (v.isString()) out = v.toString();
    }
    void style(const QJsonObject& o, const char* key, TextStyle& out) {
        const QJsonValue v = o.value(QLatin1StringView(key));
        if (!v.isObject()) return;
        const QJsonObject s = v.toObject();
        if (s.contains(QLatin1StringView("color"))) {
            color(s, "color", out.color);
            out.hasColor = true;
        }
        if (s.contains(QLatin1StringView("bold"))) out.bold = s.value(QLatin1StringView("bold")).toBool();
        if (s.contains(QLatin1StringView("italic"))) out.italic = s.value(QLatin1StringView("italic")).toBool();
    }

    void fail(const QString& message) {
        if (ok_ && error_) *error_ = message;
        ok_ = false;
    }

private:
    QString* error_;
    bool ok_ = true;
};

Theme loadBuiltin(bool dark) {
    QFile file(dark ? QStringLiteral(":/themes/dark.jsonc") : QStringLiteral(":/themes/light.jsonc"));
    Theme fallback;
    fallback.dark = dark;
    if (!file.open(QIODevice::ReadOnly)) return fallback;
    QString error;
    const auto theme = Theme::fromJsonc(file.readAll(), &error, &fallback);
    Q_ASSERT_X(theme, "Theme::builtin", qPrintable(error));
    return theme ? *theme : fallback;
}

}  // namespace

const Theme& Theme::dos() {
    static const Theme theme = [] {
        QFile file(QStringLiteral(":/themes/dos.jsonc"));
        const Theme& base = builtin(true);
        if (!file.open(QIODevice::ReadOnly)) return base;
        QString error;
        const auto loaded = Theme::fromJsonc(file.readAll(), &error, &base);
        Q_ASSERT_X(loaded, "Theme::dos", qPrintable(error));
        return loaded ? *loaded : base;
    }();
    return theme;
}

Rgb Theme::Editor::whitespaceColor() const {
    if (whitespace) return *whitespace;
    // The text, faint: a quarter of the way from the background.
    auto mix = [this](int shift) {
        const int b = int((background >> shift) & 0xFF), f = int((foreground >> shift) & 0xFF);
        return Rgb((b + (f - b) * 28 / 100) & 0xFF) << shift;
    };
    return mix(16) | mix(8) | mix(0);
}

std::vector<Rgb> Theme::Editor::bracketColors(bool dark) const {
    if (!brackets.empty()) return brackets;
    // VS Code's editorBracketHighlight.foreground1..3.
    return dark ? std::vector<Rgb>{0xFFD700, 0xDA70D6, 0x179FFF} : std::vector<Rgb>{0x0431FA, 0x319331, 0x7B3814};
}

const QList<Theme::Bundled>& Theme::bundledThemes() {
    static const QList<Bundled> themes = {
        {QStringLiteral("one-dark-pro"), QStringLiteral("One Dark Pro"), true},
        {QStringLiteral("dracula"), QStringLiteral("Dracula"), true},
        {QStringLiteral("github-dark"), QStringLiteral("GitHub Dark"), true},
        {QStringLiteral("github-light"), QStringLiteral("GitHub Light"), false},
        {QStringLiteral("monokai"), QStringLiteral("Monokai"), true},
        {QStringLiteral("tokyo-night"), QStringLiteral("Tokyo Night"), true},
        {QStringLiteral("tokyo-night-storm"), QStringLiteral("Tokyo Night Storm"), true},
        {QStringLiteral("tokyo-night-light"), QStringLiteral("Tokyo Night Light"), false},
        {QStringLiteral("catppuccin-mocha"), QStringLiteral("Catppuccin Mocha"), true},
        {QStringLiteral("catppuccin-latte"), QStringLiteral("Catppuccin Latte"), false},
        {QStringLiteral("night-owl"), QStringLiteral("Night Owl"), true},
        {QStringLiteral("night-owl-light"), QStringLiteral("Night Owl Light"), false},
        {QStringLiteral("nord"), QStringLiteral("Nord"), true},
        {QStringLiteral("gruvbox-dark"), QStringLiteral("Gruvbox Dark"), true},
        {QStringLiteral("gruvbox-light"), QStringLiteral("Gruvbox Light"), false},
        {QStringLiteral("ayu-dark"), QStringLiteral("Ayu Dark"), true},
        {QStringLiteral("ayu-mirage"), QStringLiteral("Ayu Mirage"), true},
        {QStringLiteral("ayu-light"), QStringLiteral("Ayu Light"), false},
        {QStringLiteral("solarized-dark"), QStringLiteral("Solarized Dark"), true},
        {QStringLiteral("solarized-light"), QStringLiteral("Solarized Light"), false},
        {QStringLiteral("cobalt2"), QStringLiteral("Cobalt2"), true},
    };
    return themes;
}

std::optional<Theme::Bundled> Theme::findBundled(const QString& idOrName) {
    for (const Bundled& b : bundledThemes())
        if (b.id.compare(idOrName, Qt::CaseInsensitive) == 0 || b.name.compare(idOrName, Qt::CaseInsensitive) == 0) return b;
    return std::nullopt;
}

std::optional<Theme> Theme::bundled(const QString& id) {
    const std::optional<Bundled> found = findBundled(id);
    if (!found) return std::nullopt;
    QFile file(QStringLiteral(":/themes/bundled/%1.jsonc").arg(found->id));
    if (!file.open(QIODevice::ReadOnly)) return std::nullopt;
    return Theme::fromJsonc(file.readAll());
}

const Theme& Theme::builtin(bool dark) {
    static const Theme light = loadBuiltin(false);
    static const Theme darkTheme = loadBuiltin(true);
    return dark ? darkTheme : light;
}

namespace {

// `over`'s members on top of `under`'s, objects merged member by member.
QJsonObject merged(QJsonObject under, const QJsonObject& over) {
    for (auto it = over.begin(); it != over.end(); ++it) {
        if (it->isObject() && under.value(it.key()).isObject()) under.insert(it.key(), merged(under.value(it.key()).toObject(), it->toObject()));
        else under.insert(it.key(), *it);
    }
    return under;
}

}  // namespace

namespace {

// `percent` of the way from `a` to `b`.
Rgb mixed(Rgb a, Rgb b, int percent) {
    Rgb out = 0;
    for (int shift : {16, 8, 0}) {
        const int x = int((a >> shift) & 0xFF), y = int((b >> shift) & 0xFF);
        out |= Rgb((x + (y - x) * percent / 100) & 0xFF) << shift;
    }
    return out;
}

double luminance(Rgb c) {
    return (0.299 * ((c >> 16) & 0xFF) + 0.587 * ((c >> 8) & 0xFF) + 0.114 * (c & 0xFF)) / 255.0;
}

// The text for `background`: `preferred` if it reads there, else a grey that does.
Rgb readableOn(Rgb background, Rgb preferred) {
    if (std::abs(luminance(preferred) - luminance(background)) >= 0.4) return preferred;
    return luminance(background) < 0.5 ? 0xCCCCCC : 0x333333;
}

}  // namespace

std::optional<Theme> Theme::fromJsonc(const QByteArray& jsonc, QString* error, const Theme* base, std::optional<bool> systemDark) {
    QString parseError;
    const QJsonDocument doc = parseJsonc(jsonc, &parseError);
    if (!doc.isObject()) {
        if (error) *error = parseError.isEmpty() ? QCoreApplication::translate("Theme", "a theme must be a JSON object") : parseError;
        return std::nullopt;
    }
    QJsonObject root = doc.object();
    // T-11: the variant of the system's appearance, on top of the rest.
    const QJsonObject variant = systemDark ? root.value(*systemDark ? QStringLiteral("dark") : QStringLiteral("light")).toObject() : QJsonObject();
    for (const char* key : {"light", "dark"})
        if (root.value(QLatin1StringView(key)).isObject()) root.remove(QLatin1StringView(key));
    root = merged(root, variant);
    // T-07: "base" names the built-in theme the file changes ("dos", "light", "dark"); without
    // it, the built-in theme of the kind "dark" says.
    const QString baseName = root.value(QLatin1StringView("base")).toString();
    const Theme* named = baseName == QLatin1String("dos")     ? &dos()
                         : baseName == QLatin1String("dark")  ? &builtin(true)
                         : baseName == QLatin1String("light") ? &builtin(false)
                                                              : nullptr;
    if (!base) base = named;
    const bool dark = root.value(QLatin1StringView("dark")).toBool(base ? base->dark : false);
    Theme theme = base ? *base : builtin(dark);
    theme.dark = dark;
    Reader r(error);
    r.string(root, "name", theme.name);

    const QJsonObject editor = root.value(QLatin1StringView("editor")).toObject();
    r.color(editor, "background", theme.editor.background);
    r.color(editor, "foreground", theme.editor.foreground);
    r.color(editor, "caret", theme.editor.caret);
    r.color(editor, "selection", theme.editor.selection);
    r.color(editor, "currentLine", theme.editor.currentLine);
    r.color(editor, "lineNumber", theme.editor.lineNumber);
    r.color(editor, "diffAdded", theme.editor.diffAdded);
    r.color(editor, "diffModified", theme.editor.diffModified);
    r.color(editor, "diffDeleted", theme.editor.diffDeleted);
    r.string(editor, "fontFamily", theme.editor.fontFamily);
    r.number(editor, "fontSize", theme.editor.fontSize, 0, 72);
    r.color(editor, "lineNumberBackground", theme.editor.lineNumberBackground);
    if (editor.contains(QLatin1StringView("whitespace"))) {
        Rgb whitespace = 0;
        r.color(editor, "whitespace", whitespace);
        theme.editor.whitespace = whitespace;
    }
    if (const QJsonValue brackets = editor.value(QLatin1StringView("brackets")); brackets.isArray()) {
        std::vector<Rgb> colours;
        for (const QJsonValue& v : brackets.toArray()) {
            if (const auto c = parseColor(v.toString())) colours.push_back(*c);
            else r.fail(QStringLiteral("\"brackets\" must be a list of colours (#RRGGBB)"));
        }
        theme.editor.brackets = colours;
    }
    if (editor.contains(QLatin1StringView("unmatchedBracket"))) {
        Rgb unmatched = 0;
        r.color(editor, "unmatchedBracket", unmatched);
        theme.editor.unmatchedBracket = unmatched;
    }

    const QJsonObject syntax = root.value(QLatin1StringView("syntax")).toObject();
    static const char* const kTokens[kTokenKinds] = {"default",  "comment",      "keyword", "string",   "number",
                                                     "operator", "preprocessor", "heading", "emphasis", "link"};
    for (int i = 0; i < kTokenKinds; ++i) r.style(syntax, kTokens[i], theme.syntax[size_t(i)]);

    if (root.value(QLatin1StringView("ui")).isObject()) {
        const QJsonObject ui = root.value(QLatin1StringView("ui")).toObject();
        Ui& u = theme.ui;
        // A "ui" section that gives only some colours (a VS Code theme's, T-20) has the rest from
        // the editor's, not the DOS theme's grey panels with black text. On top of a styled
        // theme ("base": "dos"), that theme's.
        const bool own = !u.styled;
        if (own) {
            const Editor& e = theme.editor;
            u.background = u.panel = u.activeTab = u.statusBar = u.menu = e.background;
            u.text = u.panelText = u.activeTabText = u.statusBarText = u.menuText = u.highlightText = u.buttonText = e.foreground;
            u.fieldText = e.foreground;
            u.highlight = u.button = e.selection;
            u.field = mixed(e.background, e.foreground, 8);
            u.border = mixed(e.background, e.foreground, 20);
            u.activeBorder = mixed(e.background, e.foreground, 50);
        }
        u.styled = true;
        r.string(ui, "fontFamily", u.fontFamily);
        r.number(ui, "fontSize", u.fontSize, 0, 72);
        r.color(ui, "background", u.background);
        r.color(ui, "text", u.text);
        r.color(ui, "highlight", u.highlight);
        r.color(ui, "highlightText", u.highlightText);
        r.color(ui, "panel", u.panel);
        r.color(ui, "panelText", u.panelText);
        r.color(ui, "field", u.field);
        r.color(ui, "fieldText", u.fieldText);
        r.color(ui, "button", u.button);
        r.color(ui, "buttonText", u.buttonText);
        r.color(ui, "activeTab", u.activeTab);
        r.color(ui, "activeTabText", u.activeTabText);
        r.color(ui, "statusBar", u.statusBar);
        r.color(ui, "statusBarText", u.statusBarText);
        r.color(ui, "menu", u.menu);
        r.color(ui, "menuText", u.menuText);
        r.color(ui, "border", u.border);
        r.color(ui, "activeBorder", u.activeBorder);
        for (auto [key, out] : {std::pair{"scrollBar", &u.scrollBar}, std::pair{"scrollBarHandle", &u.scrollBarHandle}}) {
            if (!ui.contains(QLatin1StringView(key))) continue;
            Rgb c = 0;
            r.color(ui, key, c);
            *out = c;
        }
        r.number(ui, "scrollBarWidth", u.scrollBarWidth, 2, 64);
        // A text colour not given reads on its background, given or not.
        if (own) {
            const std::pair<const char*, std::pair<Rgb*, Rgb>> texts[] = {
                {"text", {&u.text, u.background}},           {"highlightText", {&u.highlightText, u.highlight}},
                {"panelText", {&u.panelText, u.panel}},      {"fieldText", {&u.fieldText, u.field}},
                {"buttonText", {&u.buttonText, u.button}},   {"activeTabText", {&u.activeTabText, u.activeTab}},
                {"statusBarText", {&u.statusBarText, u.statusBar}}, {"menuText", {&u.menuText, u.menu}},
            };
            for (const auto& [key, textOn] : texts)
                if (!ui.contains(QLatin1StringView(key))) *textOn.first = readableOn(textOn.second, theme.editor.foreground);
        }
    }

    // TM-04: the terminal's colours, each one on its own.
    const QJsonObject term = root.value(QLatin1StringView("terminal")).toObject();
    auto optional = [&r, &term](const char* key, std::optional<Rgb>& out) {
        if (!term.contains(QLatin1StringView(key))) return;
        Rgb c = 0;
        r.color(term, key, c);
        out = c;
    };
    optional("background", theme.terminal.background);
    optional("foreground", theme.terminal.foreground);
    optional("cursor", theme.terminal.cursor);
    optional("selection", theme.terminal.selection);
    for (size_t i = 0; i < 16; ++i) optional(ansiNames()[i], theme.terminal.ansi[i]);

    const QJsonObject md = root.value(QLatin1StringView("markdown")).toObject();
    Markdown& m = theme.markdown;
    r.string(md, "fontFamily", m.fontFamily);
    r.number(md, "fontSize", m.fontSize, 6, 72);
    r.string(md, "monoFontFamily", m.monoFontFamily);
    r.number(md, "monoFontSize", m.monoFontSize, 6, 72);
    r.number(md, "lineHeight", m.lineHeight, 1, 3);
    r.number(md, "codeLineHeight", m.codeLineHeight, 1, 3);
    r.number(md, "maxWidth", m.maxWidth, 200, 10000);
    const QJsonArray scale = md.value(QLatin1StringView("headingScale")).toArray();
    for (qsizetype i = 0; i < scale.size() && i < 6; ++i) m.headingScale[size_t(i)] = scale[i].toDouble(m.headingScale[size_t(i)]);
    const QJsonObject c = md.value(QLatin1StringView("colors")).toObject();
    r.color(c, "background", m.colors.background);
    r.color(c, "text", m.colors.text);
    r.color(c, "heading", m.colors.heading);
    r.color(c, "marker", m.colors.marker);
    r.color(c, "link", m.colors.link);
    r.color(c, "codeBackground", m.colors.codeBackground);
    r.color(c, "quoteBar", m.colors.quoteBar);
    r.color(c, "quoteText", m.colors.quoteText);
    r.color(c, "tableBorder", m.colors.tableBorder);
    r.color(c, "tableHeaderBackground", m.colors.tableHeaderBackground);
    r.color(c, "checkbox", m.colors.checkbox);
    r.color(c, "selection", m.colors.selection);

    if (!r.ok()) return std::nullopt;
    return theme;
}

std::optional<Theme> Theme::load(const QString& path, QString* error, std::optional<bool> systemDark) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error) *error = file.errorString();
        return std::nullopt;
    }
    return fromJsonc(file.readAll(), error, nullptr, systemDark);
}

const std::array<const char*, 16>& Theme::ansiNames() {
    static const std::array<const char*, 16> names = {
        "black",       "red",       "green",       "yellow",       "blue",       "magenta",       "cyan",       "white",
        "brightBlack", "brightRed", "brightGreen", "brightYellow", "brightBlue", "brightMagenta", "brightCyan", "brightWhite"};
    return names;
}

std::array<Rgb, 16> Theme::defaultAnsi(bool dark) {
    if (dark)
        return {0x000000, 0xCD3131, 0x0DBC79, 0xE5E510, 0x2472C8, 0xBC3FBC, 0x11A8CD, 0xE5E5E5,
                0x666666, 0xF14C4C, 0x23D18B, 0xF5F543, 0x3B8EEA, 0xD670D6, 0x29B8DB, 0xE5E5E5};
    return {0x000000, 0xCD3131, 0x00BC00, 0x949800, 0x0451A5, 0xBC05BC, 0x0598BC, 0x555555,
            0x666666, 0xCD3131, 0x14CE14, 0xB5BA00, 0x0451A5, 0xBC05BC, 0x0598BC, 0xA5A5A5};
}

std::array<Rgb, 16> Theme::terminalAnsi() const {
    std::array<Rgb, 16> colours = defaultAnsi(dark);
    for (size_t i = 0; i < 16; ++i)
        if (terminal.ansi[i]) colours[i] = *terminal.ansi[i];
    return colours;
}

bool markdownIsDark(const Theme& theme) {
    const Rgb c = theme.markdown.colors.background;
    // Perceived lightness (Rec. 601 luma) under half: dark.
    return 0.299 * ((c >> 16) & 0xFF) + 0.587 * ((c >> 8) & 0xFF) + 0.114 * (c & 0xFF) < 128;
}

}  // namespace plumacode

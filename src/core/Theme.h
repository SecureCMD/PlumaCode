// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Colours and typography of the editors, loaded from themes/*.jsonc (MD-05, U-03). The built-in
// light, dark and DOS themes are compiled into the binary. A user theme only lists what it
// changes; the rest comes from the built-in theme it names with "base", or else from the
// built-in theme of the same kind ("dark").

#pragma once

#include <QString>

#include <array>
#include <optional>
#include <vector>

#include "core/SyntaxHighlighter.h"

namespace plumacode {

using Rgb = quint32;  // 0xRRGGBB

struct TextStyle {
    Rgb color = 0;
    bool hasColor = false;  // false: the text colour
    bool bold = false;
    bool italic = false;
};

constexpr int kTokenKinds = int(Token::Link) + 1;

struct Theme {
    QString name;
    bool dark = false;

    struct Editor {
        Rgb background = 0xFFFFFF;
        Rgb foreground = 0x000000;
        Rgb caret = 0x000000;
        Rgb selection = 0xADD6FF;
        Rgb currentLine = 0xF5F5F5;
        Rgb lineNumber = 0x888888;
        Rgb lineNumberBackground = 0xFFFFFF;
        // DG-01: the change marks in the margin.
        Rgb diffAdded = 0x2EA043;
        Rgb diffModified = 0x1F6FEB;
        Rgb diffDeleted = 0xF85149;
        // E-30: the dots and lines of spaces and tabs; unset, the text faded into the background.
        std::optional<Rgb> whitespace;
        Rgb whitespaceColor() const;
        // E-31: the colours of bracket pairs by depth, in turn; unset, VS Code's. And of a
        // bracket without a pair.
        std::vector<Rgb> brackets;
        std::optional<Rgb> unmatchedBracket;
        std::vector<Rgb> bracketColors(bool dark) const;
        Rgb unmatchedBracketColor() const { return unmatchedBracket.value_or(0xFF1212); }
        // T-02: a theme may choose the editor's font; empty (0): the settings' "fontFamily"
        // ("fontSize").
        QString fontFamily;
        double fontSize = 0;
    } editor;

    std::array<TextStyle, kTokenKinds> syntax{};

    struct Markdown {
        QString fontFamily;      // empty: system UI font
        double fontSize = 15;
        QString monoFontFamily;  // empty: system fixed-width font
        double monoFontSize = 13;
        double lineHeight = 1.45;
        double codeLineHeight = 1.25;
        double maxWidth = 760;
        std::array<double, 6> headingScale{2.0, 1.6, 1.35, 1.15, 1.0, 0.95};
        struct Colors {
            Rgb background = 0xFFFFFF;
            Rgb text = 0x000000;
            Rgb heading = 0x000000;
            Rgb marker = 0x888888;
            Rgb link = 0x0000EE;
            Rgb codeBackground = 0xF6F8FA;
            Rgb quoteBar = 0xD0D7DE;
            Rgb quoteText = 0x59636E;
            Rgb tableBorder = 0xD0D7DE;
            Rgb tableHeaderBackground = 0xF6F8FA;
            Rgb checkbox = 0x0969DA;
            Rgb selection = 0xADD6FF;
        } colors;
    } markdown;

    // The window around the editors (tabs, side bar, panels, status bar). Only a theme with a
    // "ui" section styles it; otherwise it keeps the system's look.
    struct Ui {
        bool styled = false;
        QString fontFamily;  // empty: the system's
        double fontSize = 0;  // pixels; 0: the system's
        Rgb background = 0x0000AA;  // tab bar, side bar, lists
        Rgb text = 0xAAAAAA;
        Rgb highlight = 0x00AAAA;  // selected item
        Rgb highlightText = 0x000000;
        Rgb panel = 0xAAAAAA;  // find bar, go to line, palette, info bars: the dialogs
        Rgb panelText = 0x000000;
        Rgb field = 0x0000AA;  // text fields
        Rgb fieldText = 0xFFFFFF;
        Rgb button = 0x00AA00;
        Rgb buttonText = 0x000000;
        Rgb activeTab = 0xAAAAAA;
        Rgb activeTabText = 0x000000;
        Rgb statusBar = 0x00AAAA;
        Rgb statusBarText = 0x000000;
        Rgb menu = 0xAAAAAA;  // menu bar and menus (where the system does not draw them)
        Rgb menuText = 0x000000;
        Rgb border = 0xAAAAAA;  // frames (drawn double, like box-drawing lines)
        Rgb activeBorder = 0xFFFFFF;  // G-14: the frame of the current group, when there are several
        // The scroll bars: the track, the handle and the width in pixels. Unset (here and in the
        // themes this one is based on), the track takes `highlight` and the handle `background`.
        std::optional<Rgb> scrollBar;
        std::optional<Rgb> scrollBarHandle;
        double scrollBarWidth = 16;
        Rgb scrollBarColor() const { return scrollBar.value_or(highlight); }
        Rgb scrollBarHandleColor() const { return scrollBarHandle.value_or(background); }
    } ui;

    // TM-04: the integrated terminal's colours. Unset, the editor's background, text, caret and
    // selection, and VS Code's 16 ANSI colours for a light or dark theme. In the file:
    // "terminal": { "background", "foreground", "cursor", "selection", "black", "red", "green",
    // "yellow", "blue", "magenta", "cyan", "white", "brightBlack", … "brightWhite" }.
    struct Terminal {
        std::optional<Rgb> background;
        std::optional<Rgb> foreground;
        std::optional<Rgb> cursor;
        std::optional<Rgb> selection;
        std::array<std::optional<Rgb>, 16> ansi{};
    } terminal;
    // The names of the 16 ANSI colours in a theme file, in their order.
    static const std::array<const char*, 16>& ansiNames();
    // VS Code's 16 ANSI colours for a light or dark theme.
    static std::array<Rgb, 16> defaultAnsi(bool dark);
    Rgb terminalBackground() const { return terminal.background.value_or(editor.background); }
    Rgb terminalForeground() const { return terminal.foreground.value_or(editor.foreground); }
    Rgb terminalCursor() const { return terminal.cursor.value_or(editor.caret); }
    Rgb terminalSelection() const { return terminal.selection.value_or(editor.selection); }
    std::array<Rgb, 16> terminalAnsi() const;

    const TextStyle& style(Token token) const { return syntax[size_t(token)]; }

    // The built-in light or dark theme.
    static const Theme& builtin(bool dark);
    // The built-in DOS theme (VGA colours; its Markdown preview is the dark theme's).
    static const Theme& dos();
    // Parses a theme. Keys that are not set come from `base` (by default the built-in theme of
    // the kind the file declares with "dark").
    // T-11: a theme can have a variant for each appearance of the system: "light": {…} and
    // "dark": {…} change, for that appearance, what the rest of the file says. `systemDark`
    // chooses one (none: the file without them).
    static std::optional<Theme> fromJsonc(const QByteArray& jsonc, QString* error = nullptr,
                                          const Theme* base = nullptr, std::optional<bool> systemDark = std::nullopt);
    static std::optional<Theme> load(const QString& path, QString* error = nullptr,
                                     std::optional<bool> systemDark = std::nullopt);

    // T-20: popular VS Code themes that come with PlumaCode, converted (resources/themes/bundled),
    // chosen with "theme": "<id>" (or the name). Their order is the selector's.
    struct Bundled {
        QString id;    // "dracula"
        QString name;  // "Dracula"
        bool dark = true;
    };
    static const QList<Bundled>& bundledThemes();
    // The bundled theme with that id or name (case aside), if there is one.
    static std::optional<Bundled> findBundled(const QString& idOrName);
    static std::optional<Theme> bundled(const QString& id);
};

// MD-18: whether a theme's Markdown preview is dark (its background is).
bool markdownIsDark(const Theme& theme);

}  // namespace plumacode

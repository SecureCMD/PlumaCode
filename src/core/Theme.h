// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD
//
// Colours and typography of the editors, loaded from themes/*.jsonc (MD-05, U-03). The built-in
// light and dark themes are compiled into the binary. A user theme only lists what it changes;
// the rest comes from the built-in theme of the same kind.

#pragma once

#include <QString>

#include <array>
#include <optional>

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

    const TextStyle& style(Token token) const { return syntax[size_t(token)]; }

    // The built-in light or dark theme.
    static const Theme& builtin(bool dark);
    // The built-in DOS theme (VGA colours; its Markdown preview is the dark theme's).
    static const Theme& dos();
    // Parses a theme. Keys that are not set come from `base` (by default the built-in theme of
    // the kind the file declares with "dark").
    static std::optional<Theme> fromJsonc(const QByteArray& jsonc, QString* error = nullptr,
                                          const Theme* base = nullptr);
    static std::optional<Theme> load(const QString& path, QString* error = nullptr);
};

}  // namespace plumacode

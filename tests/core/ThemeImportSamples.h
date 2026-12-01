// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Themes of other editors for tst_themeimport (apart: moc does not read raw strings with XML).

#pragma once

inline constexpr char kVsCodeTheme[] = R"({
            // VS Code themes are JSON with comments
            "name": "Midnight", "type": "dark",
            "colors": { "editor.background": "#101820", "editor.foreground": "#D0D0D0",
                        "editorCursor.foreground": "#FFCC00", "statusBar.background": "#334455ff" },
            "tokenColors": [
                { "scope": ["comment", "punctuation.definition.comment"], "settings": { "foreground": "#6A9955", "fontStyle": "italic" } },
                { "scope": "keyword.control, storage.type", "settings": { "foreground": "#C586C0" } },
                { "scope": "string.quoted", "settings": { "foreground": "#CE9178" } },
                { "scope": "constant.numeric", "settings": { "foreground": "#B5CEA8", "fontStyle": "bold" } },
                { "scope": "comment.line", "settings": { "foreground": "#FF0000" } }
            ]
        })";

inline constexpr char kTmTheme[] = R"(<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
  <key>name</key><string>Paper</string>
  <key>settings</key>
  <array>
    <dict><key>settings</key><dict>
      <key>background</key><string>#FAFAF0</string>
      <key>foreground</key><string>#202020</string>
      <key>caret</key><string>#000</string>
      <key>lineHighlight</key><string>#F0F0E0</string>
    </dict></dict>
    <dict><key>scope</key><string>comment</string>
      <key>settings</key><dict><key>foreground</key><string>#808080</string><key>fontStyle</key><string>italic</string></dict></dict>
    <dict><key>scope</key><string>keyword, storage</string>
      <key>settings</key><dict><key>foreground</key><string>#0000C0</string></dict></dict>
  </array>
</dict></plist>)";

// T-17: themes that include others, and a VS Code extension's package.json.
inline constexpr const char* kIncludedBase = R"({
                "type": "dark",
                "colors": { "editor.background": "#101010", "editor.foreground": "#EEEEEE" },
                "tokenColors": [
                    { "scope": "comment", "settings": { "foreground": "#111111" } },
                    { "scope": "string", "settings": { "foreground": "#222222" } }
                ]
            })";
inline constexpr const char* kIncludedRules = R"(<?xml version="1.0"?><plist version="1.0"><dict>
                <key>settings</key><array>
                    <dict><key>settings</key><dict><key>background</key><string>#FFFFFF</string></dict></dict>
                    <dict><key>scope</key><string>constant.numeric</string>
                          <key>settings</key><dict><key>foreground</key><string>#333333</string></dict></dict>
                </array></dict></plist>)";
inline constexpr const char* kIncludeLoop = R"({ "include": "./loop.json" })";
inline constexpr const char* kIncluding = R"({
            "include": "./base.json",
            "colors": { "editor.background": "#202020" },
            "tokenColors": [ { "scope": "comment", "settings": { "foreground": "#AAAAAA" } } ]
        })";
inline constexpr const char* kRulesElsewhere = R"({ "type": "light", "colors": {}, "tokenColors": "./rules.tmTheme" })";
inline constexpr const char* kIncludeMissing = R"({ "include": "./gone.json" })";
inline constexpr const char* kExtensionPackage = R"({
            "name": "pack",
            "contributes": { "themes": [
                { "label": "Night", "uiTheme": "vs-dark", "path": "./themes/night.json" },
                { "id": "Day", "path": "themes/day.json" },
                { "label": "no path" }
            ] }
        })";

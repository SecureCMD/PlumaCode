// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD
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

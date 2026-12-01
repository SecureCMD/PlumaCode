// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QList>
#include <QString>

#include <QByteArrayView>

// Maps a file to the Lexilla lexer used to highlight it, and to its comment markers (E-04).
// A built-in table; it may later be loaded from resources/languages/*.jsonc.
struct Language {
    QString name;        // Display name, e.g. "C++"
    const char* lexer;   // Lexilla lexer name, e.g. "cpp"; nullptr for plain text
    const char* keywords;  // Primary keyword list (word list 0), may be empty
    const char* lineComment = nullptr;        // "//", "#"…; nullptr if the language has none
    const char* blockCommentStart = nullptr;  // "/*", "<!--"…
    const char* blockCommentEnd = nullptr;    // "*/", "-->"…
};

class LanguageRegistry {
public:
    static Language forPath(const QString& path);
    // Like forPath(), and for files without a known extension, the language named by a
    // shebang on the first line ("#!/usr/bin/env python3", "#!/bin/sh").
    static Language forFile(const QString& path, QByteArrayView firstLine);
    // Language named in a Markdown code fence info string ("cpp", "c++", "python", "js"…).
    static Language forName(const QString& name);
    static Language plainText();
    // Every language, sorted by name, with Plain Text first (for the language menu).
    static QList<Language> all();
};

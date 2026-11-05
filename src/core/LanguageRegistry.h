// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#pragma once

#include <QList>
#include <QString>

// Maps a file to the Lexilla lexer used to highlight it.
// Phase 0: a built-in table. Later it will be loaded from resources/languages/*.jsonc.
struct Language {
    QString name;        // Display name, e.g. "C++"
    const char* lexer;   // Lexilla lexer name, e.g. "cpp"; nullptr for plain text
    const char* keywords;  // Primary keyword list (word list 0), may be empty
};

class LanguageRegistry {
public:
    static Language forPath(const QString& path);
    // Language named in a Markdown code fence info string ("cpp", "c++", "python", "js"…).
    static Language forName(const QString& name);
    static Language plainText();
    // Every language, sorted by name, with Plain Text first (for the language menu).
    static QList<Language> all();
};

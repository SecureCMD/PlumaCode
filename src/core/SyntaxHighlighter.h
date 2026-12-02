// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Syntax highlighting with Lexilla outside Scintilla (e.g. code blocks in the Markdown view),
// and the mapping from Lexilla styles to theme token kinds shared by every view.

#pragma once

#include <QByteArrayView>
#include <QString>

#include <vector>

#include "core/LanguageRegistry.h"

namespace plumacode {

// What a piece of code is, independently of the lexer. Themes give each kind a colour.
enum class Token : quint8 {
    Default,
    Comment,
    Keyword,
    String,
    Number,
    Operator,
    Preprocessor,
    Heading,   // markup languages
    Emphasis,
    Link,
};

// Token kind of Lexilla style `style` of lexer `lexer` (e.g. "cpp", SCE_C_COMMENT).
Token tokenForStyle(const char* lexer, int style);

// Lexes UTF-8 text with the language's lexer. Returns one token kind per byte (empty when the
// language has no lexer).
std::vector<Token> highlight(QByteArrayView utf8, const Language& language);

// Same, for a QString: one token kind per UTF-16 code unit.
std::vector<Token> highlight(const QString& text, const Language& language);

}  // namespace plumacode

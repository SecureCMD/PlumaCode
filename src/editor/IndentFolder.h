// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

namespace Scintilla {
class ILexer5;
}

// E-07: folding by indentation for documents whose language has no lexer (plain text and the
// like). A Scintilla lexer that colours nothing and gives each line the fold level of its
// indentation: a line folds the lines below it that are indented more. A blank line takes the
// level of the next line with text, so blank lines inside a block do not end it (as Python's
// lexer does).
Scintilla::ILexer5* createIndentFolder();

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// JS-01: JSON of hundreds of MB, coloured at once wherever it is shown. Lexilla's JSON lexer
// colours from the start of the document up to what is shown, so jumping to the end of a large
// file waits for all of it. Here it colours only what is shown: a JSON string cannot go on to
// the next line, so a line is coloured the same whatever comes before it (only a /* comment */
// of JSONC crosses lines, and a quick scan of the bytes knows where those are).
//
// A long line (minified) is coloured whole, as Lexilla did: Scintilla lays it out whole at each
// change anyway, and is much slower with long runs of one style (see Lex()).
//
// The fold levels (the depth of the brackets) come from that scan too, without reading the
// styles. Setting a line's level costs Scintilla more than reading it, so a few at a time: the
// lines shown first, then the rest in the background (kIdle, called by the view while it
// returns non-null). Folding a block waits for all of them (kFoldAll).
//
// The view tells the lexer what changed and colours the lines it shows that are not coloured
// yet, through SCI_PRIVATELEXERCALL:
//   kChanged:   `const Change*`: the text changed on the line that starts at `lineStart`, and
//               what comes before `from` on it keeps its colours (a long line).
//   kNextGap:   `Range*`: the first part of the range that is not coloured yet (empty if none);
//               the range is taken as the one shown.
//   kExact:     non-null: colour the whole of what is asked next (the lines shown), not only
//               its end.
//   kBrackets:  `Brackets*`: the brackets open before `from` and those from there to `to`, for
//               the view to colour their pairs (unknown while the scan has not got there).
//   kIdle:      a little of the folding left; non-null if there is more.
//   kFoldAll:   all of it.

#pragma once

#include <ILexer.h>

#include <string>
#include <utility>
#include <vector>

namespace jsonlexer {

constexpr int kChanged = 0x4A530001;
constexpr int kNextGap = 0x4A530002;
constexpr int kExact = 0x4A530003;
constexpr int kIdle = 0x4A530004;
constexpr int kFoldAll = 0x4A530005;
constexpr int kBrackets = 0x4A530006;

struct Range {
    Sci_Position from = 0;
    Sci_Position to = 0;
};

struct Change {
    Sci_Position lineStart = 0;
    Sci_Position from = 0;
};

struct Brackets {
    Sci_Position from = 0;
    Sci_Position to = 0;
    bool known = false;
    std::string open;
    std::vector<std::pair<Sci_Position, char>> found;
};

// Wraps Lexilla's JSON lexer (`inner`, owned from then on).
Scintilla::ILexer5* create(Scintilla::ILexer5* inner);

}  // namespace jsonlexer

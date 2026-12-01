// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// CommonMark 0.31 parser with the GitHub Flavored Markdown extensions (tables, task list
// items, strikethrough, extended autolinks). Produces a Tree with exact source positions.
//
// Two ways to use it:
//  - parse(): the whole text at once, block structure plus inline content (tests, export).
//  - parseChunk() + parseLeafInlines(): the editor's incremental path. The document is cut into
//    chunks at lines where every block is closed, so a chunk can be parsed again on its own
//    after an edit. Inline content is parsed lazily, one leaf block at a time.

#pragma once

#include <QHash>
#include <QString>
#include <QStringView>
#include <QVarLengthArray>

#include <functional>
#include <vector>

#include "markdown/MdTree.h"

namespace plumamd {

struct ParseOptions {
    bool gfm = true;           // tables, task lists, strikethrough, extended autolinks
    bool frontMatter = false;  // YAML front matter: "---" on the first line, closed by "---" or "..."
};

Tree parse(QStringView text, const ParseOptions& options = {});

// What the block parser learned about one line.
struct LineMeta {
    int node = 0;                 // block the line belongs to: a leaf, a table row, or a container
    int contentStart = 0;         // offset in the line where the block's content starts
    bool content = false;         // the line adds content to `node` (not a fence or underline line)
    int listMarker = -1;          // offset of a list item marker opened on this line, or -1
    int listMarkerLength = 0;
    QVarLengthArray<int, 2> quoteMarkers;  // offsets of the '>' markers of the line
};

// Link reference definition: "[label]: url "title"".
struct Definition {
    QString label;  // normalized
    QString url;
    QString title;
    int line = 0;   // first line of the definition
};

// A run of complete blocks. Before its first line and after its last one, only the document
// is open, so it can be parsed independently of the rest of the document.
struct Chunk {
    Tree tree;                    // block nodes only; positions are offsets into tree.source
    std::vector<int> lineStarts;  // offset of each line in tree.source
    std::vector<int> lineEnds;    // offset of the end of each line (without the line ending)
    std::vector<LineMeta> lines;
    std::vector<Definition> definitions;
    // True when the chunk ended at a cut (every block closed). A chunk that reached the end of
    // the document may end with blocks still open: text appended later continues them.
    bool endsAtCut = false;
    int lineCount() const { return int(lines.size()); }
    QStringView line(int i) const {
        return QStringView(tree.source).sliced(lineStarts[size_t(i)], lineEnds[size_t(i)] - lineStarts[size_t(i)]);
    }
};

// Text of line `i` of the document, without the line ending.
using LineProvider = std::function<QString(int i)>;

// Decides whether to end the chunk at a line boundary where every block is closed. Receives
// the number of the line that would start the next chunk.
using CutPredicate = std::function<bool(int nextLine)>;

// Parses the chunk that starts at `firstLine`: up to the first boundary accepted by `cut`, or
// to `lineCount`.
Chunk parseChunk(const LineProvider& lines, int firstLine, int lineCount, const CutPredicate& cut,
                 const ParseOptions& options = {});

struct LinkReference {
    QString url;
    QString title;
};
using References = QHash<QString, LinkReference>;  // key: normalized label

// Adds definitions that are not defined yet (the first definition of a label wins).
void addDefinitions(References& refs, const std::vector<Definition>& definitions);

// Parses the inline content of a leaf block of `chunk` (Paragraph, Heading or TableCell) into
// `out`, as children of `parent`. Positions are offsets into chunk.tree.source.
void parseLeafInlines(const Chunk& chunk, int leaf, const References& refs, const ParseOptions& options, Tree& out,
                      int parent);

}  // namespace plumamd

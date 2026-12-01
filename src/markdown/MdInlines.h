// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Internal: CommonMark inline parser (emphasis delimiter algorithm, links, code spans,
// autolinks, raw HTML, entities) plus the GFM strikethrough and extended autolinks.

#pragma once

#include <QHash>
#include <QString>

#include <vector>

#include "markdown/MdParser.h"
#include "markdown/MdTree.h"

namespace plumamd::detail {

using Reference = LinkReference;
using RefMap = References;  // key: normalizeLabel(label); first definition wins

// Maps positions of a leaf block's content string back to source offsets. The content is
// built from pieces of source text; each piece may start with `pad` synthetic spaces (from a
// partially consumed tab), which map to the tab itself.
class SourceMap {
public:
    void addPiece(int contentPos, int sourcePos, int pad = 0) { pieces_.push_back({contentPos, sourcePos, pad}); }
    int toSource(int contentPos) const;
    // Maps a [begin, end) content range.
    void mapRange(int& begin, int& end) const;

private:
    struct Piece {
        int content;
        int source;
        int pad;
    };
    std::vector<Piece> pieces_;
};

class InlineParser {
public:
    InlineParser(Tree& tree, const RefMap& refs, bool gfm) : tree_(tree), refs_(refs), gfm_(gfm) {}

    // Parses `subject` and appends the inline nodes to `parent`, which must have no children
    // yet. Position i of the subject is position `base + i` of the content that `map` describes.
    void parse(int parent, const QString& subject, int base, const SourceMap& map);

    // Link reference definition at subject[pos]. Returns the number of characters consumed
    // (0 if there is none) and adds the definition to `refs` unless the label already exists.
    // `definition` (optional) receives the parsed label, destination and title.
    int parseReference(const QString& subject, int pos, RefMap& refs, Definition* definition = nullptr);

private:
    struct Delimiter {
        int node;
        char16_t cc;
        int count;      // delimiters left
        int original;   // delimiters in the run
        bool canOpen;
        bool canClose;
        int prev;
        int next;
    };
    struct Bracket {
        int node;
        int prev;
        int prevDelimiter;
        int index;  // position of '['
        bool image;
        bool active;
        bool bracketAfter;
    };

    QChar peek(int offset = 0) const;
    int addText(int begin, int end, const QString& literal);
    int addText(int begin, int end) { return addText(begin, end, subject_->mid(begin, end - begin)); }
    int addNode(NodeType type, int begin, int end);

    void parseNewline();
    void parseBackslash();
    void parseBackticks();
    void parseDelimiterRun(char16_t cc);
    void parseOpenBracket();
    void parseBang();
    void parseCloseBracket();
    void parseLessThan();
    void parseEntity();
    void parseString();

    void processEmphasis(int stackBottom);
    void removeDelimiter(int d);
    void removeBracket() { brackets_.pop_back(); }

    void spnl();
    int linkLabelLength() const;  // length of a link label at pos_, 0 if none
    bool parseLinkDestination(QString& out);
    bool parseLinkTitle(QString& out);

    void extendedAutolinks(int parent);
    void mergeAdjacentText(int parent);
    void linkifyText(int textNode);

    Tree& tree_;
    const RefMap& refs_;
    bool gfm_;

    const QString* subject_ = nullptr;
    int pos_ = 0;
    int base_ = 0;
    int block_ = -1;
    std::vector<Delimiter> delimiters_;
    int lastDelimiter_ = -1;
    std::vector<Bracket> brackets_;
    // Code spans: once the subject has been scanned, the last position of each backtick run length.
    bool backticksScanned_ = false;
    QHash<int, int> lastBacktickRun_;
    // Last position of "-->", "?>" and "]]>" in the subject (-2 = not computed yet).
    int lastCommentEnd_ = -2;
    int lastPiEnd_ = -2;
    int lastCdataEnd_ = -2;
};

}  // namespace plumamd::detail

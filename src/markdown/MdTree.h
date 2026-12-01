// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Syntax tree produced by MdParser.
//
// Nodes live in a flat vector and link to each other by index, which keeps the tree compact
// and cheap to build. Every node records its exact range in the source text (UTF-16 offsets,
// end exclusive), so the editor can map any node back to the characters that produced it.
//
// Markers are not nodes: inside an inline container (Emph, Strong, Strike, Link, Image) every
// source character not covered by a child is syntax ("**", "[", "](url)"…).

#pragma once

#include <QString>

#include <vector>

namespace plumamd {

enum class NodeType : quint8 {
    // Blocks
    Document,
    BlockQuote,
    List,
    Item,
    CodeBlock,
    HtmlBlock,
    Paragraph,
    Heading,
    ThematicBreak,
    Table,
    TableRow,
    TableCell,
    FrontMatter,  // YAML front matter ("---" at the start of the document), when enabled
    // Inlines
    Text,
    SoftBreak,
    LineBreak,
    Code,
    HtmlInline,
    Emph,
    Strong,
    Strike,
    Link,
    Image,
};

bool isBlock(NodeType type);

enum class Align : quint8 { None, Left, Center, Right };

struct Node {
    NodeType type = NodeType::Document;

    // Tree links: indices into Tree::nodes, -1 when absent.
    int parent = -1;
    int firstChild = -1;
    int lastChild = -1;
    int prev = -1;
    int next = -1;

    // Source range [begin, end) and the lines it spans (0-based, inclusive).
    int begin = 0;
    int end = 0;
    int firstLine = 0;
    int lastLine = 0;

    // Inline content range for Paragraph, Heading and TableCell; code range for Code and CodeBlock.
    int contentBegin = 0;
    int contentEnd = 0;

    // Decoded text: Text, Code, HtmlInline, HtmlBlock and CodeBlock.
    QString literal;
    // Link and Image destination (unescaped, not URL-encoded) and title.
    QString url;
    QString title;
    // CodeBlock info string (unescaped).
    QString info;

    // Heading: level 1–6. List: start number of an ordered list. CodeBlock: fence length (0 = indented).
    // Table: number of columns (rows may have fewer cells; missing cells are empty).
    int level = 0;
    // List: '-', '+', '*', '.' or ')'. CodeBlock: fence character.
    char16_t marker = 0;
    bool ordered = false;   // List
    bool tight = true;      // List
    bool setext = false;    // Heading
    bool header = false;    // TableRow: header row
    bool task = false;      // Item: GFM task list item
    bool checked = false;   // Item: task is checked
    int taskBox = -1;       // Item: source offset of '[' in "[ ]"
    int htmlKind = 0;       // HtmlBlock: start condition 1–7
    Align align = Align::None;  // TableCell
};

class Tree {
public:
    std::vector<Node> nodes;  // nodes[0] is the Document
    QString source;           // the parsed text

    const Node& operator[](int index) const { return nodes[size_t(index)]; }
    Node& operator[](int index) { return nodes[size_t(index)]; }
    int root() const { return 0; }

    int add(NodeType type);
    void append(int parent, int child);
    void insertAfter(int sibling, int node);
    void unlink(int node);
};

// Depth-first walk that visits each node twice (entering and leaving), like cmark's iterator.
class Walker {
public:
    Walker(const Tree& tree, int root) : tree_(tree), root_(root), next_(root) {}
    // Returns false when the walk is finished.
    bool next(int& node, bool& entering);

private:
    const Tree& tree_;
    int root_;
    int next_;
    bool nextEntering_ = true;
};

}  // namespace plumamd

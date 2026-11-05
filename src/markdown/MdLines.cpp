// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "markdown/MdLines.h"

#include <algorithm>

namespace plumamd {

namespace {

class LineDescriber {
public:
    LineDescriber(const Chunk& chunk, int first, int last) : chunk_(chunk), first_(first), infos_(size_t(last - first + 1)) {}

    LineInfo& info(int line) { return infos_[size_t(line - first_)]; }
    std::vector<LineInfo>& infos() { return infos_; }

    // ORs `role` into the characters of source range [begin, end), which may span lines.
    void mark(int begin, int end, quint8 role) {
        if (role == 0) return;
        const auto& starts = chunk_.lineStarts;
        for (int p = begin; p < end;) {
            const int line = int(std::upper_bound(starts.begin(), starts.end(), p) - starts.begin()) - 1;
            const int lineEnd = chunk_.lineEnds[size_t(line)];
            const int e = std::min(end, lineEnd);
            if (line >= first_ && line < first_ + int(infos_.size())) {
                QList<quint8>& roles = info(line).roles;
                const int base = starts[size_t(line)];
                for (int i = p; i < e; ++i) roles[i - base] |= role;
            }
            p = (line + 1 < int(starts.size())) ? starts[size_t(line) + 1] : end;
        }
    }

    void describeBlock(int line);
    void applyInlines(const Tree& inlines, int root);

private:
    const Chunk& chunk_;
    int first_;
    std::vector<LineInfo> infos_;
};

int nearestAncestor(const Tree& t, int node, NodeType type) {
    for (int p = node; p >= 0; p = t[p].parent)
        if (t[p].type == type) return p;
    return -1;
}

void LineDescriber::describeBlock(int line) {
    const Tree& t = chunk_.tree;
    const LineMeta& m = chunk_.lines[size_t(line)];
    const Node& n = t[m.node];
    const int lineStart = chunk_.lineStarts[size_t(line)];
    const int lineEnd = chunk_.lineEnds[size_t(line)];
    LineInfo& li = info(line);
    li.roles.fill(RoleText, lineEnd - lineStart);
    // The document is not a block: its first line depends on where the chunk starts.
    li.blockStart = m.node != 0 && line == n.firstLine;

    // Containers.
    const bool linked = m.node == 0 || n.parent >= 0;
    if (linked) {
        for (int p = m.node; p >= 0; p = t[p].parent) {
            if (t[p].type == NodeType::BlockQuote) ++li.quoteDepth;
            if (t[p].type == NodeType::Item) ++li.listDepth;
        }
    } else {
        li.quoteDepth = int(m.quoteMarkers.size());
    }
    for (int q : m.quoteMarkers) {
        mark(lineStart + q, lineStart + q + 1, RoleMarker);
        if (q + 1 < lineEnd - lineStart && t.source[lineStart + q + 1] == u' ')
            mark(lineStart + q + 1, lineStart + q + 2, RoleMarker);
    }
    const int item = linked ? nearestAncestor(t, m.node, NodeType::Item) : -1;
    if (item >= 0 && t[item].task && t[item].taskBox >= lineStart && t[item].taskBox < lineEnd) {
        li.task = true;
        li.taskChecked = t[item].checked;
        li.taskBoxStart = t[item].taskBox - lineStart;
        // "- [ ] " is replaced by a drawn checkbox.
        const int from = m.listMarker >= 0 ? lineStart + m.listMarker : t[item].taskBox;
        int to = t[item].taskBox + 3;
        if (to < lineEnd && t.source[to] == u' ') ++to;
        mark(from, std::min(to, lineEnd), RoleMarker);
    }

    switch (n.type) {
    case NodeType::Paragraph:
        // Lines that only hold link reference definitions: the paragraph was dropped, or its
        // content starts after them.
        if (!linked || lineEnd <= n.contentBegin) {
            li.kind = LineKind::Definition;
            mark(lineStart + m.contentStart, lineEnd, RoleMeta);
        } else {
            li.kind = LineKind::Paragraph;
        }
        break;
    case NodeType::Heading:
        li.kind = LineKind::Heading;
        li.headingLevel = n.level;
        if (!m.content) {
            mark(lineStart + m.contentStart, lineEnd, RoleMarker);  // setext underline
        } else if (!n.setext) {
            mark(n.begin, n.contentBegin, RoleMarker);  // "## "
            mark(n.contentEnd, lineEnd, RoleMarker);    // optional closing "##"
        }
        break;
    case NodeType::CodeBlock:
        if (n.level > 0 && (line == n.firstLine || !m.content)) {
            li.kind = LineKind::FenceMarker;
            mark(line == n.firstLine ? n.begin : lineStart + m.contentStart, lineEnd, RoleMarker);
        } else {
            li.kind = LineKind::Code;
        }
        break;
    case NodeType::HtmlBlock: li.kind = LineKind::Html; break;
    case NodeType::ThematicBreak:
        li.kind = LineKind::Rule;
        mark(lineStart + m.contentStart, lineEnd, RoleMarker);
        break;
    case NodeType::Table: li.kind = LineKind::TableSeparator; break;
    case NodeType::TableRow:
        li.kind = LineKind::TableRow;
        li.tableHeader = n.header;
        break;
    default: li.kind = LineKind::Blank; break;
    }
}

void LineDescriber::applyInlines(const Tree& tree, int root) {
    const QString& src = chunk_.tree.source;
    struct Pending {
        int node;
        quint8 role;
    };
    std::vector<Pending> stack;
    for (int c = tree[root].lastChild; c >= 0; c = tree[c].prev) stack.push_back({c, RoleText});
    while (!stack.empty()) {
        const auto [index, role] = stack.back();
        stack.pop_back();
        const Node& n = tree[index];
        quint8 childRole = role;
        switch (n.type) {
        case NodeType::Text:
            // Backslash escape: the backslash is syntax.
            if (n.end - n.begin == 2 && n.literal.size() == 1 && src[n.begin] == u'\\') {
                mark(n.begin, n.begin + 1, role | RoleMarker);
                mark(n.begin + 1, n.end, role);
            } else {
                mark(n.begin, n.end, role);
            }
            continue;
        case NodeType::Code:
            mark(n.begin, n.contentBegin, role | RoleCode | RoleMarker);
            mark(n.contentBegin, n.contentEnd, role | RoleCode);
            mark(n.contentEnd, n.end, role | RoleCode | RoleMarker);
            continue;
        case NodeType::LineBreak:
            if (n.begin < n.end && src[n.begin] == u'\\') mark(n.begin, n.begin + 1, role | RoleMarker);
            continue;
        case NodeType::SoftBreak:
        case NodeType::HtmlInline: mark(n.begin, n.end, role); continue;
        case NodeType::Image: {
            mark(n.begin, n.end, role | RoleMarker);
            const int line = int(std::upper_bound(chunk_.lineStarts.begin(), chunk_.lineStarts.end(), n.begin) -
                                 chunk_.lineStarts.begin()) - 1;
            if (line >= first_ && line < first_ + int(infos_.size()) && info(line).imagePath.isEmpty()) {
                QString alt;
                for (int c = n.firstChild; c >= 0; c = tree[c].next)
                    if (tree[c].type == NodeType::Text) alt += tree[c].literal;
                info(line).imagePath = n.url;
                info(line).imageAlt = alt;
            }
            continue;
        }
        case NodeType::TableCell:  // holder of a cell's inlines (see describeLines)
            for (int c = n.lastChild; c >= 0; c = tree[c].prev) stack.push_back({c, role});
            continue;
        case NodeType::Emph: childRole |= RoleItalic; break;
        case NodeType::Strong: childRole |= RoleBold; break;
        case NodeType::Strike: childRole |= RoleStrike; break;
        case NodeType::Link: childRole |= RoleLink; break;
        default: break;
        }
        // Container inline: characters not covered by a child are its markers.
        int cursor = n.begin;
        for (int c = n.firstChild; c >= 0; c = tree[c].next) {
            mark(cursor, tree[c].begin, childRole | RoleMarker);
            cursor = tree[c].end;
        }
        mark(cursor, n.end, childRole | RoleMarker);
        for (int c = n.lastChild; c >= 0; c = tree[c].prev) stack.push_back({c, childRole});
    }
}

}  // namespace

void describeLines(const Chunk& chunk, int line, const References& refs, const ParseOptions& options,
                   const std::function<void(int, LineInfo&&)>& sink) {
    const Tree& t = chunk.tree;
    const int node = chunk.lines[size_t(line)].node;
    const Node& n = t[node];
    const bool leaf = (n.type == NodeType::Paragraph || n.type == NodeType::Heading) && n.parent >= 0;
    const int first = leaf ? n.firstLine : line;
    const int last = leaf ? n.lastLine : line;

    LineDescriber d(chunk, first, last);
    for (int l = first; l <= last; ++l) d.describeBlock(l);

    if (leaf || n.type == NodeType::TableRow) {
        Tree inlines;
        inlines.add(NodeType::Document);
        if (leaf) {
            parseLeafInlines(chunk, node, refs, options, inlines, 0);
        } else {
            // One parent per cell: the inline parser works on the children of its parent.
            for (int cell = n.firstChild; cell >= 0; cell = t[cell].next) {
                const int holder = inlines.add(NodeType::TableCell);
                inlines.append(0, holder);
                parseLeafInlines(chunk, cell, refs, options, inlines, holder);
            }
        }
        d.applyInlines(inlines, 0);
    }
    for (int l = first; l <= last; ++l) sink(l, std::move(d.info(l)));
}

QStringList tableCells(const QString& row) {
    QString t = row.trimmed();
    if (t.startsWith(QLatin1Char('|'))) t.remove(0, 1);
    if (t.endsWith(QLatin1Char('|')) && !t.endsWith(QLatin1String("\\|"))) t.chop(1);
    QStringList cells;
    QString cell;
    for (qsizetype i = 0; i < t.size(); ++i) {
        if (t[i] == u'\\' && i + 1 < t.size() && t[i + 1] == u'|') {
            cell += u'|';
            ++i;
        } else if (t[i] == u'|') {
            cells.append(cell.trimmed());
            cell.clear();
        } else {
            cell += t[i];
        }
    }
    cells.append(cell.trimmed());
    return cells;
}

}  // namespace plumamd

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Block structure follows the two-phase strategy of the CommonMark spec (appendix "A parsing
// strategy") and the commonmark.js reference implementation: each line first continues the
// open containers, then may open new blocks, and what remains is added to the innermost open
// leaf. Inline content is parsed afterwards, once all link reference definitions are known.

#include "markdown/MdParser.h"

#include <QRegularExpression>

#include "markdown/MdInlines.h"
#include "markdown/MdText.h"

namespace plumamd {

namespace {

using namespace text;
using detail::InlineParser;
using detail::RefMap;
using detail::SourceMap;

constexpr int kCodeIndent = 4;

// A piece of a leaf block's content: source[begin, end) preceded by `pad` synthetic spaces.
struct Segment {
    int begin;
    int end;
    int pad;
    int line;
};

struct BlockData {
    bool open = false;
    std::vector<Segment> lines;
    int markerOffset = 0;  // Item: indentation of the list marker
    int padding = 0;       // Item: marker width plus the spaces after it
    int markerLength = 0;  // Item: width of the list marker
    int fenceOffset = 0;   // fenced CodeBlock: indentation of the opening fence
    int contentSkip = 0;   // Paragraph: content characters taken by reference definitions
    std::vector<Align> aligns;  // Table
};

struct Content {
    QString text;
    SourceMap map;
};

Content buildContent(QStringView src, const std::vector<Segment>& lines) {
    Content c;
    for (size_t i = 0; i < lines.size(); ++i) {
        const Segment& s = lines[i];
        c.map.addPiece(int(c.text.size()), s.begin, s.pad);
        c.text.append(QString(s.pad, u' '));
        c.text.append(src.sliced(s.begin, s.end - s.begin));
        if (i + 1 < lines.size()) c.text.append(u'\n');
    }
    return c;
}

bool isBlankText(QStringView s) {
    for (QChar c : s)
        if (c != u' ' && c != u'\t' && c != u'\n') return false;
    return true;
}

const QRegularExpression& htmlBlockOpen(int kind) {
    static const QRegularExpression res[8] = {
        QRegularExpression(),
        QRegularExpression(QStringLiteral("^<(?:script|pre|textarea|style)(?:[ \\t>]|$)"),
                           QRegularExpression::CaseInsensitiveOption),
        QRegularExpression(QStringLiteral("^<!--")),
        QRegularExpression(QStringLiteral("^<[?]")),
        QRegularExpression(QStringLiteral("^<![A-Za-z]")),
        QRegularExpression(QStringLiteral("^<!\\[CDATA\\[")),
        QRegularExpression(
            QStringLiteral("^</?(?:address|article|aside|base|basefont|blockquote|body|caption|center|col|colgroup|"
                           "dd|details|dialog|dir|div|dl|dt|fieldset|figcaption|figure|footer|form|frame|frameset|"
                           "h[123456]|head|header|hr|html|iframe|legend|li|link|main|menu|menuitem|nav|noframes|ol|"
                           "optgroup|option|p|param|search|section|summary|table|tbody|td|tfoot|th|thead|title|tr|"
                           "track|ul)(?:[ \\t]|/?>|$)"),
            QRegularExpression::CaseInsensitiveOption),
        QRegularExpression([] {
            const QString ws = QStringLiteral("[ \\t]");
            const QString attrValue = QStringLiteral("(?:[^\"'=<>`\\x00-\\x20]+|'[^']*'|\"[^\"]*\")");
            const QString attr =
                QStringLiteral("(?:%1+[a-zA-Z_:][a-zA-Z0-9:._-]*(?:%1*=%1*%2)?)").arg(ws, attrValue);
            const QString openTag = QStringLiteral("<[A-Za-z][A-Za-z0-9-]*%1*%2*/?>").arg(attr, ws);
            const QString closeTag = QStringLiteral("</[A-Za-z][A-Za-z0-9-]*%1*>").arg(ws);
            return QStringLiteral("^(?:%1|%2)%3*$").arg(openTag, closeTag, ws);
        }()),
    };
    return res[kind];
}

const QRegularExpression& htmlBlockClose(int kind) {
    static const QRegularExpression res[6] = {
        QRegularExpression(),
        QRegularExpression(QStringLiteral("</(?:script|pre|textarea|style)>"), QRegularExpression::CaseInsensitiveOption),
        QRegularExpression(QStringLiteral("-->")),
        QRegularExpression(QStringLiteral("\\?>")),
        QRegularExpression(QStringLiteral(">")),
        QRegularExpression(QStringLiteral("\\]\\]>")),
    };
    return res[kind];
}

// Cell ranges of a table row, trimmed. `from`/`to` are offsets into `s`.
struct CellRange {
    int begin;
    int end;
};

std::vector<CellRange> splitRow(QStringView s, int from, int to) {
    std::vector<CellRange> cells;
    int i = from;
    while (i < to && isSpaceOrTab(s[i])) ++i;
    if (i < to && s[i] == u'|') ++i;
    auto push = [&](int b, int e) {
        while (b < e && isSpaceOrTab(s[b])) ++b;
        while (e > b && isSpaceOrTab(s[e - 1])) --e;
        cells.push_back({b, e});
    };
    int cellStart = i;
    while (i < to) {
        if (s[i] == u'\\' && i + 1 < to) {
            i += 2;
        } else if (s[i] == u'|') {
            push(cellStart, i);
            cellStart = ++i;
        } else {
            ++i;
        }
    }
    if (!isBlankText(s.sliced(cellStart, to - cellStart))) push(cellStart, to);
    return cells;
}

bool parseDelimiterRow(QStringView s, std::vector<Align>& aligns) {
    if (!s.contains(u'-')) return false;
    const auto cells = splitRow(s, 0, int(s.size()));
    if (cells.empty()) return false;
    aligns.clear();
    for (const CellRange& c : cells) {
        int b = c.begin;
        int e = c.end;
        const bool left = b < e && s[b] == u':';
        if (left) ++b;
        const bool right = e > b && s[e - 1] == u':';
        if (right) --e;
        if (b >= e) return false;
        for (int i = b; i < e; ++i)
            if (s[i] != u'-') return false;
        aligns.push_back(left && right ? Align::Center : left ? Align::Left : right ? Align::Right : Align::None);
    }
    return true;
}

// Inline content of a leaf block, rebuilt from the per-line metadata.
Content leafContent(const Tree& tree, const std::vector<LineMeta>& meta, const std::vector<int>& lineStarts,
                    const std::vector<int>& lineEnds, int leaf) {
    const QStringView src(tree.source);
    const Node& node = tree[leaf];
    Content c;
    if (node.type == NodeType::TableCell) {
        // "\|" is a literal pipe everywhere in a cell, even inside code spans.
        int i = node.contentBegin;
        c.map.addPiece(0, i);
        while (i < node.contentEnd) {
            if (src[i] == u'\\' && i + 1 < node.contentEnd && src[i + 1] == u'|') {
                c.map.addPiece(int(c.text.size()), i + 1);
                ++i;
            }
            c.text.append(src[i]);
            ++i;
        }
        return c;
    }
    bool first = true;
    for (int l = node.firstLine; l <= node.lastLine && l < int(meta.size()); ++l) {
        const LineMeta& m = meta[size_t(l)];
        if (m.node != leaf || !m.content) continue;
        const int b = std::max(lineStarts[size_t(l)] + m.contentStart, node.contentBegin);
        const int e = std::min(lineEnds[size_t(l)], node.contentEnd);
        if (e < b) continue;
        if (!first) c.text.append(u'\n');
        first = false;
        c.map.addPiece(int(c.text.size()), b);
        c.text.append(src.sliced(b, e - b));
    }
    return c;
}

// Parses the inline content of `leaf` into `out` under `parent`. Returns the trimmed content
// range (source offsets).
std::pair<int, int> parseInlinesOf(const Tree& tree, const std::vector<LineMeta>& meta,
                                   const std::vector<int>& lineStarts, const std::vector<int>& lineEnds, int leaf,
                                   InlineParser& parser, int parent) {
    const Content content = leafContent(tree, meta, lineStarts, lineEnds, leaf);
    int b = 0;
    int e = int(content.text.size());
    while (b < e && (isSpaceOrTab(content.text[b]) || content.text[b] == u'\n')) ++b;
    while (e > b && (isSpaceOrTab(content.text[e - 1]) || content.text[e - 1] == u'\n')) --e;
    int cb = b;
    int ce = e;
    content.map.mapRange(cb, ce);
    if (b < e) parser.parse(parent, content.text.mid(b, e - b), b, content.map);
    return {cb, ce};
}

class BlockParser {
public:
    // Whole text.
    BlockParser(QStringView text, bool gfm) : gfm_(gfm), inline_(tree_, refs_, gfm) {
        tree_.source = text.toString();
        sanitize(tree_.source);
        src_ = tree_.source;
    }
    // One chunk, reading lines from a provider.
    BlockParser(const LineProvider& provider, int firstLine, int lineCount, const CutPredicate& cut,
                const ParseOptions& options)
        : gfm_(options.gfm), inline_(tree_, refs_, options.gfm), provider_(&provider), cut_(&cut),
          firstLine_(firstLine), lineCount_(lineCount), frontMatter_(options.frontMatter) {}

    Tree run();
    Chunk runChunk();

private:
    enum class Start { None, Container, Leaf };

    NodeType type(int n) const { return tree_[n].type; }
    BlockData& data(int n) { return blockData_[size_t(n)]; }
    QChar peek(int i) const { return i < line_.size() ? line_[i] : QChar(); }

    void incorporateLine(int lineNumber);
    void findNextNonspace();
    void advanceNextNonspace();
    void advanceOffset(int count, bool columns);
    void addLine();
    int addChild(NodeType type, int offset);
    void closeUnmatchedBlocks();
    void finalize(int block, int lineNumber);
    int continueBlock(int container);
    Start tryStarts(int container);
    bool parseListMarker(int container, Node& list, BlockData& item);

    void finalizeParagraph(int block);
    void finalizeCode(int block);
    void finalizeList(int block);
    int extractReferences(int paragraph);
    void addTableRow(int table, int from, int to, int line, bool header);

    void processInlines();
    int frontMatterEnd() const;
    void begin();
    void finish(int lastLine);
    LineMeta& meta() { return meta_[size_t(lineNumber_)]; }
    int lineOf(int offset) const {
        return int(std::upper_bound(lineStarts_.begin(), lineStarts_.end(), offset) - lineStarts_.begin()) - 1;
    }

    bool gfm_;
    Tree tree_;
    RefMap refs_;
    InlineParser inline_;
    const LineProvider* provider_ = nullptr;
    const CutPredicate* cut_ = nullptr;
    int firstLine_ = 0;
    int lineCount_ = 0;
    bool frontMatter_ = false;
    bool endsAtCut_ = false;
    std::vector<LineMeta> meta_;
    std::vector<Definition> definitions_;
    QStringView src_;
    std::vector<BlockData> blockData_;
    std::vector<int> lineStarts_;
    std::vector<int> lineEnds_;

    QStringView line_;
    int lineStart_ = 0;
    int lineNumber_ = -1;
    int offset_ = 0;
    int column_ = 0;
    int nextNonspace_ = 0;
    int nextNonspaceColumn_ = 0;
    int indent_ = 0;
    bool indented_ = false;
    bool blank_ = false;
    bool partiallyConsumedTab_ = false;
    bool allClosed_ = true;
    int tip_ = 0;
    int oldtip_ = 0;
    int lastMatchedContainer_ = 0;
    int lastLineLength_ = 0;
    int nonspaceCacheLine_ = -1;
    int nonspaceCacheFrom_ = 0;
};

void BlockParser::begin() {
    tree_.add(NodeType::Document);
    blockData_.resize(1);
    blockData_[0].open = true;
}

void BlockParser::finish(int lastLine) {
    while (tip_ > 0) finalize(tip_, lastLine);
    Node& doc = tree_[0];
    doc.begin = 0;
    doc.end = int(src_.size());
    doc.firstLine = 0;
    doc.lastLine = lastLine;
}

Tree BlockParser::run() {
    begin();
    // Split lines on \n, \r\n or \r. A final line ending does not start another line.
    const int n = int(src_.size());
    for (int i = 0; i < n;) {
        lineStarts_.push_back(i);
        int e = i;
        while (e < n && src_[e] != u'\n' && src_[e] != u'\r') ++e;
        lineEnds_.push_back(e);
        i = (e + 1 < n && src_[e] == u'\r' && src_[e + 1] == u'\n') ? e + 2 : e + 1;
    }
    meta_.resize(lineStarts_.size());
    for (size_t i = 0; i < lineStarts_.size(); ++i) {
        lineStart_ = lineStarts_[i];
        line_ = src_.sliced(lineStart_, lineEnds_[i] - lineStart_);
        incorporateLine(int(i));
    }
    finish(std::max(0, int(lineStarts_.size()) - 1));
    processInlines();
    return std::move(tree_);
}

// Last line of the YAML front matter that starts the document, or -1. Only "---" on the first
// line opens it, and it needs a closing "---" or "..." within the first 1000 lines (otherwise the
// "---" is a thematic break, as in plain CommonMark).
int BlockParser::frontMatterEnd() const {
    if (!frontMatter_ || firstLine_ != 0 || lineCount_ < 2) return -1;
    auto fence = [](const QString& line, bool closing) {
        const QString t = line.trimmed();
        return line.startsWith(u'-') ? t == u"---" : closing && t == u"..." && line.startsWith(u'.');
    };
    if (!fence((*provider_)(0), false)) return -1;
    for (int i = 1; i < std::min(lineCount_, 1000); ++i)
        if (fence((*provider_)(i), true)) return i;
    return -1;
}

Chunk BlockParser::runChunk() {
    begin();
    QString& text = tree_.source;
    int local = 0;
    const int frontMatterLast = frontMatterEnd();
    int frontMatter = -1;
    if (frontMatterLast > 0) {
        frontMatter = tree_.add(NodeType::FrontMatter);
        blockData_.resize(tree_.nodes.size());
        tree_.append(0, frontMatter);
    }
    for (int i = firstLine_; i < lineCount_; ++i, ++local) {
        QString line = (*provider_)(i);
        sanitize(line);
        if (text.capacity() < text.size() + line.size() + 1) text.reserve((text.size() + line.size() + 1) * 2);
        if (local > 0) text.append(u'\n');
        lineStarts_.push_back(int(text.size()));
        text.append(line);
        lineEnds_.push_back(int(text.size()));
        meta_.emplace_back();
        src_ = text;  // the buffer may have moved
        lineStart_ = lineStarts_.back();
        line_ = src_.sliced(lineStart_, lineEnds_.back() - lineStart_);
        if (local <= frontMatterLast) {
            // Front matter lines are not Markdown.
            LineMeta& m = meta_.back();
            m.node = frontMatter;
            m.content = local > 0 && local < frontMatterLast;
            Node& fm = tree_[frontMatter];
            if (local == 0) fm.begin = lineStart_;
            fm.end = lineEnds_.back();
            fm.lastLine = local;
            if (local == frontMatterLast) {
                fm.contentBegin = lineStarts_[1];
                fm.contentEnd = lineStart_ > 0 ? lineStart_ - 1 : 0;
            }
            continue;
        }
        incorporateLine(local);
        // Cut when every block is closed: the next line starts from a fresh state. A top-level
        // ATX/setext heading or thematic break is closed by any following line, so it counts too.
        const bool closed = tip_ == 0 || (tree_[tip_].parent == 0 && (type(tip_) == NodeType::Heading ||
                                                                       type(tip_) == NodeType::ThematicBreak));
        if (closed && i + 1 < lineCount_ && (*cut_)(i + 1)) {
            ++local;
            endsAtCut_ = true;
            break;
        }
    }
    finish(std::max(0, local - 1));
    Chunk chunk;
    chunk.tree = std::move(tree_);
    chunk.lineStarts = std::move(lineStarts_);
    chunk.lineEnds = std::move(lineEnds_);
    chunk.lines = std::move(meta_);
    chunk.definitions = std::move(definitions_);
    chunk.endsAtCut = endsAtCut_;
    // MD-NF-5: the vectors grew by doubling; a chunk lives as long as its lines are unchanged,
    // so the spare capacity would stay (about a third of a 1 MB document's parse).
    chunk.tree.nodes.shrink_to_fit();
    chunk.tree.source.squeeze();
    chunk.lineStarts.shrink_to_fit();
    chunk.lineEnds.shrink_to_fit();
    chunk.lines.shrink_to_fit();
    chunk.definitions.shrink_to_fit();
    return chunk;
}

void BlockParser::findNextNonspace() {
    // Deeply nested containers call this once per container on the same line; reuse the last
    // scan while the offset is still inside the same run of whitespace. Columns of tab stops
    // are absolute, so the cached column stays valid.
    if (nonspaceCacheLine_ == lineNumber_ && offset_ >= nonspaceCacheFrom_ && offset_ <= nextNonspace_) {
        indent_ = nextNonspaceColumn_ - column_;
        indented_ = indent_ >= kCodeIndent;
        return;
    }
    nonspaceCacheLine_ = lineNumber_;
    nonspaceCacheFrom_ = offset_;
    int i = offset_;
    int cols = column_;
    QChar c;
    while (i < line_.size()) {
        c = line_[i];
        if (c == u' ') {
            ++i;
            ++cols;
        } else if (c == u'\t') {
            ++i;
            cols += 4 - (cols % 4);
        } else {
            break;
        }
    }
    blank_ = i >= line_.size();
    nextNonspace_ = i;
    nextNonspaceColumn_ = cols;
    indent_ = nextNonspaceColumn_ - column_;
    indented_ = indent_ >= kCodeIndent;
}

void BlockParser::advanceNextNonspace() {
    offset_ = nextNonspace_;
    column_ = nextNonspaceColumn_;
    partiallyConsumedTab_ = false;
}

void BlockParser::advanceOffset(int count, bool columns) {
    while (count > 0 && offset_ < line_.size()) {
        if (line_[offset_] == u'\t') {
            const int charsToTab = 4 - (column_ % 4);
            if (columns) {
                partiallyConsumedTab_ = charsToTab > count;
                const int charsToAdvance = std::min(charsToTab, count);
                column_ += charsToAdvance;
                offset_ += partiallyConsumedTab_ ? 0 : 1;
                count -= charsToAdvance;
            } else {
                partiallyConsumedTab_ = false;
                column_ += charsToTab;
                offset_ += 1;
                count -= 1;
            }
        } else {
            partiallyConsumedTab_ = false;
            offset_ += 1;
            column_ += 1;
            count -= 1;
        }
    }
}

void BlockParser::addLine() {
    Segment s{0, lineStart_ + int(line_.size()), 0, lineNumber_};
    if (partiallyConsumedTab_) {
        offset_ += 1;  // skip the tab; its remaining columns become spaces
        s.pad = 4 - (column_ % 4);
    }
    s.begin = lineStart_ + std::min(offset_, int(line_.size()));
    data(tip_).lines.push_back(s);
    meta().node = tip_;
    meta().contentStart = s.begin - lineStart_;
    meta().content = true;
}

int BlockParser::addChild(NodeType t, int offset) {
    auto canContain = [](NodeType parent, NodeType child) {
        switch (parent) {
        case NodeType::Document:
        case NodeType::BlockQuote:
        case NodeType::Item: return child != NodeType::Item;
        case NodeType::List: return child == NodeType::Item;
        default: return false;
        }
    };
    while (!canContain(type(tip_), t)) finalize(tip_, lineNumber_ - 1);
    const int n = tree_.add(t);
    blockData_.resize(tree_.nodes.size());
    data(n).open = true;
    tree_[n].begin = lineStart_ + offset;
    tree_[n].firstLine = lineNumber_;
    tree_.append(tip_, n);
    tip_ = n;
    return n;
}

void BlockParser::closeUnmatchedBlocks() {
    if (allClosed_) return;
    while (oldtip_ != lastMatchedContainer_) {
        const int parent = tree_[oldtip_].parent;
        finalize(oldtip_, lineNumber_ - 1);
        oldtip_ = parent;
    }
    allClosed_ = true;
}

void BlockParser::incorporateLine(int lineNumber) {
    lineNumber_ = lineNumber;
    offset_ = 0;
    column_ = 0;
    blank_ = false;
    partiallyConsumedTab_ = false;
    oldtip_ = tip_;
    meta().node = -1;

    // 1. Continue the open containers.
    int container = 0;
    for (;;) {
        const int last = tree_[container].lastChild;
        if (last < 0 || !data(last).open) break;
        container = last;
        findNextNonspace();
        const int r = continueBlock(container);
        if (r == 2) {  // the line closed a fenced code block
            meta().node = container;
            meta().contentStart = nextNonspace_;
            return;
        }
        if (r == 1) {
            container = tree_[container].parent;
            break;
        }
    }
    allClosed_ = container == oldtip_;
    lastMatchedContainer_ = container;

    // 2. Open new blocks (unless we are inside a code or HTML block).
    bool matchedLeaf = type(container) == NodeType::CodeBlock || type(container) == NodeType::HtmlBlock;
    while (!matchedLeaf) {
        findNextNonspace();
        if (!indented_) {
            const QChar c = peek(nextNonspace_);
            const bool maybeSpecial = c == u'#' || c == u'`' || c == u'~' || c == u'*' || c == u'+' || c == u'_' ||
                                      c == u'=' || c == u'<' || c == u'>' || c == u'-' || isAsciiDigit(c) ||
                                      (gfm_ && (c == u'|' || c == u':'));
            if (!maybeSpecial) {
                advanceNextNonspace();
                break;
            }
        }
        const Start r = tryStarts(container);
        if (r == Start::None) {
            advanceNextNonspace();
            break;
        }
        container = tip_;
        if (r == Start::Leaf) matchedLeaf = true;
    }

    // 3. Add the rest of the line to the innermost block.
    if (!allClosed_ && !blank_ && type(tip_) == NodeType::Paragraph) {
        addLine();  // lazy paragraph continuation
    } else {
        closeUnmatchedBlocks();
        const NodeType t = type(container);
        if (t == NodeType::Paragraph || t == NodeType::CodeBlock || t == NodeType::HtmlBlock) {
            addLine();
            const int kind = tree_[container].htmlKind;
            if (t == NodeType::HtmlBlock && kind >= 1 && kind <= 5 &&
                htmlBlockClose(kind)
                    .matchView(line_.sliced(std::min(offset_, int(line_.size()))), 0, QRegularExpression::NormalMatch,
                               QRegularExpression::DontCheckSubjectStringMatchOption)
                    .hasMatch()) {
                lastLineLength_ = int(line_.size());
                finalize(container, lineNumber_);
            }
        } else if (t == NodeType::Table) {
            if (offset_ < line_.size() && !blank_)
                addTableRow(container, lineStart_ + offset_, lineStart_ + int(line_.size()), lineNumber_, false);
        } else if (offset_ < line_.size() && !blank_) {
            container = addChild(NodeType::Paragraph, offset_);
            advanceNextNonspace();
            addLine();
        }
    }
    if (meta().node < 0) {  // blank line, or a line that only holds container markers
        meta().node = container;
        meta().contentStart = std::min(offset_, int(line_.size()));
    }
    lastLineLength_ = int(line_.size());
}

int BlockParser::continueBlock(int container) {
    Node& node = tree_[container];
    switch (node.type) {
    case NodeType::BlockQuote:
        if (!indented_ && peek(nextNonspace_) == u'>') {
            meta().quoteMarkers.append(nextNonspace_);
            advanceNextNonspace();
            advanceOffset(1, false);
            if (isSpaceOrTab(peek(offset_))) advanceOffset(1, true);
            return 0;
        }
        return 1;
    case NodeType::Item: {
        const BlockData& d = data(container);
        if (blank_) {
            if (node.firstChild < 0) return 1;  // a list item can begin with at most one blank line
            advanceNextNonspace();
        } else if (indent_ >= d.markerOffset + d.padding) {
            advanceOffset(d.markerOffset + d.padding, true);
        } else {
            return 1;
        }
        return 0;
    }
    case NodeType::Heading:
    case NodeType::ThematicBreak: return 1;
    case NodeType::CodeBlock:
        if (node.level > 0) {  // fenced
            if (indent_ <= 3 && peek(nextNonspace_) == node.marker) {
                int i = nextNonspace_;
                while (i < line_.size() && line_[i] == node.marker) ++i;
                const int length = i - nextNonspace_;
                int j = i;
                while (j < line_.size() && isSpaceOrTab(line_[j])) ++j;
                if (length >= node.level && j == line_.size()) {
                    lastLineLength_ = int(line_.size());
                    finalize(container, lineNumber_);
                    return 2;
                }
            }
            for (int i = data(container).fenceOffset; i > 0 && isSpaceOrTab(peek(offset_)); --i) advanceOffset(1, true);
            return 0;
        }
        if (indent_ >= kCodeIndent) {
            advanceOffset(kCodeIndent, true);
        } else if (blank_) {
            advanceNextNonspace();
        } else {
            return 1;
        }
        return 0;
    case NodeType::HtmlBlock: return blank_ && (node.htmlKind == 6 || node.htmlKind == 7) ? 1 : 0;
    case NodeType::Paragraph:
    case NodeType::Table: return blank_ ? 1 : 0;
    default: return 0;
    }
}

bool BlockParser::parseListMarker(int container, Node& list, BlockData& item) {
    if (indent_ >= 4) return false;
    const QStringView rest = line_.sliced(nextNonspace_);
    int markerLength = 0;
    const QChar c = peek(nextNonspace_);
    if (c == u'*' || c == u'+' || c == u'-') {
        list.ordered = false;
        list.marker = c.unicode();
        markerLength = 1;
    } else {
        int digits = 0;
        while (digits < rest.size() && digits < 10 && isAsciiDigit(rest[digits])) ++digits;
        if (digits == 0 || digits > 9 || digits >= rest.size() || (rest[digits] != u'.' && rest[digits] != u')'))
            return false;
        const int start = rest.first(digits).toInt();
        if (type(container) == NodeType::Paragraph && start != 1) return false;
        list.ordered = true;
        list.level = start;
        list.marker = rest[digits].unicode();
        markerLength = digits + 1;
    }
    item.markerLength = markerLength;
    // The marker must be followed by a space, a tab or the end of the line.
    const QChar next = peek(nextNonspace_ + markerLength);
    if (!(next.isNull() || next == u'\t' || next == u' ')) return false;
    // A list item that interrupts a paragraph cannot start with a blank line.
    if (type(container) == NodeType::Paragraph && isBlankText(line_.sliced(nextNonspace_ + markerLength))) return false;

    advanceNextNonspace();
    advanceOffset(markerLength, true);
    const int spacesStartCol = column_;
    const int spacesStartOffset = offset_;
    do {
        advanceOffset(1, true);
    } while (column_ - spacesStartCol < 5 && isSpaceOrTab(peek(offset_)));
    const bool blankItem = offset_ >= line_.size();
    const int spacesAfterMarker = column_ - spacesStartCol;
    item.markerOffset = indent_;
    if (spacesAfterMarker >= 5 || spacesAfterMarker < 1 || blankItem) {
        item.padding = markerLength + 1;
        column_ = spacesStartCol;
        offset_ = spacesStartOffset;
        partiallyConsumedTab_ = false;
        if (isSpaceOrTab(peek(offset_))) advanceOffset(1, true);
    } else {
        item.padding = markerLength + spacesAfterMarker;
    }
    return true;
}

BlockParser::Start BlockParser::tryStarts(int container) {
    const QStringView rest = line_.sliced(nextNonspace_);
    const QChar c = peek(nextNonspace_);

    if (!indented_) {
        // Block quote
        if (c == u'>') {
            meta().quoteMarkers.append(nextNonspace_);
            advanceNextNonspace();
            advanceOffset(1, false);
            if (isSpaceOrTab(peek(offset_))) advanceOffset(1, true);
            closeUnmatchedBlocks();
            addChild(NodeType::BlockQuote, nextNonspace_);
            return Start::Container;
        }

        // ATX heading
        if (c == u'#') {
            int level = 0;
            while (level < rest.size() && rest[level] == u'#') ++level;
            if (level <= 6 && (level == rest.size() || isSpaceOrTab(rest[level]))) {
                advanceNextNonspace();
                int markerEnd = level;
                while (markerEnd < rest.size() && isSpaceOrTab(rest[markerEnd])) ++markerEnd;
                advanceOffset(markerEnd, false);
                closeUnmatchedBlocks();
                const int heading = addChild(NodeType::Heading, nextNonspace_);
                tree_[heading].level = level;
                // Content without the optional closing sequence of #s.
                const int b = offset_;
                int e = int(line_.size());
                while (e > b && isSpaceOrTab(line_[e - 1])) --e;
                int h = e;
                while (h > b && line_[h - 1] == u'#') --h;
                if (h < e) {
                    if (h == b) {
                        e = b;
                    } else if (isSpaceOrTab(line_[h - 1])) {
                        e = h;
                        while (e > b && isSpaceOrTab(line_[e - 1])) --e;
                    }
                }
                data(heading).lines.push_back({lineStart_ + b, lineStart_ + e, 0, lineNumber_});
                tree_[heading].contentBegin = lineStart_ + b;
                tree_[heading].contentEnd = lineStart_ + e;
                meta().node = heading;
                meta().contentStart = b;
                meta().content = true;
                advanceOffset(int(line_.size()) - offset_, false);
                return Start::Leaf;
            }
        }

        // Fenced code block
        if (c == u'`' || c == u'~') {
            int length = 0;
            while (length < rest.size() && rest[length] == c) ++length;
            if (length >= 3 && !(c == u'`' && rest.sliced(length).contains(u'`'))) {
                closeUnmatchedBlocks();
                const int code = addChild(NodeType::CodeBlock, nextNonspace_);
                tree_[code].level = length;
                tree_[code].marker = c.unicode();
                data(code).fenceOffset = indent_;
                advanceNextNonspace();
                advanceOffset(length, false);
                return Start::Leaf;
            }
        }

        // HTML block
        if (c == u'<') {
            for (int kind = 1; kind <= 7; ++kind) {
                if (!htmlBlockOpen(kind)
                         .matchView(rest, 0, QRegularExpression::NormalMatch,
                                    QRegularExpression::DontCheckSubjectStringMatchOption)
                         .hasMatch())
                    continue;
                if (kind == 7 && (type(container) == NodeType::Paragraph ||
                                  (!allClosed_ && !blank_ && type(tip_) == NodeType::Paragraph)))
                    continue;  // type 7 cannot interrupt a paragraph
                closeUnmatchedBlocks();
                const int html = addChild(NodeType::HtmlBlock, offset_);
                tree_[html].htmlKind = kind;
                return Start::Leaf;
            }
        }

        // Setext heading underline
        if ((c == u'=' || c == u'-') && type(container) == NodeType::Paragraph) {
            int i = 0;
            while (i < rest.size() && rest[i] == c) ++i;
            int j = i;
            while (j < rest.size() && isSpaceOrTab(rest[j])) ++j;
            if (j == rest.size()) {
                closeUnmatchedBlocks();
                extractReferences(container);
                const Content content = buildContent(src_, data(container).lines);
                if (!isBlankText(QStringView(content.text).sliced(data(container).contentSkip))) {
                    Node& heading = tree_[container];
                    heading.type = NodeType::Heading;
                    heading.level = c == u'=' ? 1 : 2;
                    heading.setext = true;
                    heading.contentBegin = content.map.toSource(data(container).contentSkip);
                    heading.contentEnd = data(container).lines.back().end;
                    meta().node = container;
                    meta().contentStart = nextNonspace_;
                    advanceOffset(int(line_.size()) - offset_, false);
                    return Start::Leaf;
                }
            }
        }

        // Thematic break
        if (c == u'*' || c == u'-' || c == u'_') {
            int count = 0;
            bool ok = true;
            for (QChar x : rest) {
                if (x == c)
                    ++count;
                else if (!isSpaceOrTab(x)) {
                    ok = false;
                    break;
                }
            }
            if (ok && count >= 3) {
                closeUnmatchedBlocks();
                meta().node = addChild(NodeType::ThematicBreak, nextNonspace_);
                meta().contentStart = nextNonspace_;
                advanceOffset(int(line_.size()) - offset_, false);
                return Start::Leaf;
            }
        }
    }

    // List item
    if (!indented_ || type(container) == NodeType::List) {
        Node marker;
        BlockData itemData;
        const int saveOffset = offset_;
        const int saveColumn = column_;
        const int markerStart = nextNonspace_;
        if (parseListMarker(container, marker, itemData)) {
            meta().listMarker = markerStart;
            meta().listMarkerLength = itemData.markerLength;
            closeUnmatchedBlocks();
            const Node& tip = tree_[tip_];
            if (tip.type != NodeType::List || tip.ordered != marker.ordered || tip.marker != marker.marker) {
                const int list = addChild(NodeType::List, nextNonspace_);
                tree_[list].ordered = marker.ordered;
                tree_[list].marker = marker.marker;
                tree_[list].level = marker.level;
            }
            const int item = addChild(NodeType::Item, nextNonspace_);
            tree_[item].ordered = marker.ordered;
            tree_[item].marker = marker.marker;
            tree_[item].level = marker.level;
            data(item).markerOffset = itemData.markerOffset;
            data(item).padding = itemData.padding;
            return Start::Container;
        }
        offset_ = saveOffset;
        column_ = saveColumn;
    }

    // Indented code block
    if (indented_ && type(tip_) != NodeType::Paragraph && !blank_) {
        advanceOffset(kCodeIndent, true);
        closeUnmatchedBlocks();
        addChild(NodeType::CodeBlock, offset_);
        return Start::Leaf;
    }

    // GFM table: the paragraph's last line is the header row, this line the delimiter row.
    if (gfm_ && !indented_ && type(container) == NodeType::Paragraph && container == tip_) {
        std::vector<Align> aligns;
        if (parseDelimiterRow(rest, aligns)) {
            const Segment header = data(container).lines.back();
            const auto headerCells = splitRow(src_, header.begin, header.end);
            // The header must not be a line already taken by a link reference definition.
            const int headerContentPos =
                int(buildContent(src_, data(container).lines).text.size()) - (header.end - header.begin);
            const bool hasPipe = rest.contains(u'|') || src_.sliced(header.begin, header.end - header.begin).contains(u'|');
            if (headerCells.size() == aligns.size() && hasPipe && headerContentPos >= data(container).contentSkip) {
                closeUnmatchedBlocks();
                data(container).lines.pop_back();
                if (data(container).lines.empty()) {
                    tip_ = tree_[container].parent;
                    tree_.unlink(container);
                    data(container).open = false;
                } else {
                    finalize(container, data(container).lines.back().line);
                }
                // The paragraph may have been unlinked: attach the table to its former parent.
                const int table = addChild(NodeType::Table, nextNonspace_);
                tree_[table].begin = header.begin;
                tree_[table].firstLine = header.line;
                data(table).aligns = aligns;
                tree_[table].level = int(aligns.size());
                addTableRow(table, header.begin, header.end, header.line, true);
                meta().node = table;
                meta().contentStart = nextNonspace_;
                advanceOffset(int(line_.size()) - offset_, false);
                return Start::Leaf;
            }
        }
    }
    return Start::None;
}

void BlockParser::addTableRow(int table, int from, int to, int line, bool header) {
    const int row = tree_.add(NodeType::TableRow);
    blockData_.resize(tree_.nodes.size());
    tree_[row].begin = from;
    tree_[row].end = to;
    tree_[row].firstLine = tree_[row].lastLine = line;
    tree_[row].header = header;
    tree_.append(table, row);
    LineMeta& m = meta_[size_t(line)];
    m.node = row;
    m.contentStart = from - lineStarts_[size_t(line)];
    m.content = false;
    // Cells beyond the header's column count are dropped. Missing cells are not created (a
    // hostile table could otherwise produce rows x columns empty nodes); renderers pad them.
    const auto cells = splitRow(src_, from, to);
    const std::vector<Align> aligns = data(table).aligns;  // copy: blockData_ grows below
    for (size_t i = 0; i < cells.size() && i < aligns.size(); ++i) {
        const int cell = tree_.add(NodeType::TableCell);
        blockData_.resize(tree_.nodes.size());
        Node& n = tree_[cell];
        n.begin = n.contentBegin = cells[i].begin;
        n.end = n.contentEnd = cells[i].end;
        n.firstLine = n.lastLine = line;
        n.align = aligns[i];
        tree_.append(row, cell);
    }
}

void BlockParser::finalize(int block, int lineNumber) {
    const int above = tree_[block].parent;
    data(block).open = false;
    {
        Node& n = tree_[block];
        n.lastLine = lineNumber;
        n.end = lineStarts_.empty() ? 0 : lineStarts_[size_t(std::max(0, lineNumber))] + lastLineLength_;
    }
    switch (type(block)) {
    case NodeType::Paragraph: finalizeParagraph(block); break;
    case NodeType::CodeBlock: finalizeCode(block); break;
    case NodeType::HtmlBlock: {
        QString literal = buildContent(src_, data(block).lines).text;
        // Drop trailing blank lines.
        int e = int(literal.size());
        int keep = e;
        for (int i = e - 1; i >= 0; --i) {
            if (literal[i] == u'\n')
                keep = i;
            else if (literal[i] != u' ')
                break;
        }
        literal.truncate(keep);
        tree_[block].literal = literal;
        break;
    }
    case NodeType::List: finalizeList(block); break;
    case NodeType::Item: {
        Node& item = tree_[block];
        if (item.lastChild >= 0) {
            item.end = tree_[item.lastChild].end;
            item.lastLine = tree_[item.lastChild].lastLine;
        } else {
            // Empty item: the marker and the spaces after it, within its line.
            item.lastLine = item.firstLine;
            item.end = std::min(lineEnds_[size_t(item.firstLine)], item.begin + data(block).padding);
        }
        break;
    }
    case NodeType::Table: {
        Node& table = tree_[block];
        if (table.lastChild >= 0) {
            table.end = tree_[table.lastChild].end;
            table.lastLine = std::max(tree_[table.lastChild].lastLine, table.firstLine + 1);
        }
        break;
    }
    default: break;
    }
    tip_ = above >= 0 ? above : 0;
}

int BlockParser::extractReferences(int paragraph) {
    BlockData& d = data(paragraph);
    const Content content = buildContent(src_, d.lines);
    int skip = d.contentSkip;
    while (skip < content.text.size() && content.text[skip] == u'[') {
        Definition definition;
        const int consumed = inline_.parseReference(content.text, skip, refs_, &definition);
        if (consumed == 0) break;
        definition.line = lineOf(content.map.toSource(skip));
        definitions_.push_back(std::move(definition));
        skip += consumed;
    }
    d.contentSkip = skip;
    return skip;
}

void BlockParser::finalizeParagraph(int block) {
    BlockData& d = data(block);
    const Content content = buildContent(src_, d.lines);
    const int skip = std::min(extractReferences(block), int(content.text.size()));
    d.contentSkip = skip;
    const QStringView rest = QStringView(content.text).sliced(skip);
    if (skip > 0 && isBlankText(rest)) {
        tree_.unlink(block);
        return;
    }
    Node& para = tree_[block];
    if (!d.lines.empty()) {
        para.end = d.lines.back().end;
        para.lastLine = d.lines.back().line;
    }
    para.contentBegin = content.map.toSource(skip);
    para.contentEnd = para.end;

    // GFM task list item: "[ ]", "[x]" or "[X]" at the start of the item's first paragraph.
    const int parent = para.parent;
    if (gfm_ && parent >= 0 && type(parent) == NodeType::Item && tree_[parent].firstChild == block &&
        rest.size() >= 3 && rest[0] == u'[' && rest[2] == u']' &&
        (rest[1] == u' ' || rest[1] == u'x' || rest[1] == u'X') &&
        (rest.size() == 3 || isSpaceOrTab(rest[3]) || rest[3] == u'\n')) {
        Node& item = tree_[parent];
        item.task = true;
        item.checked = rest[1] != u' ';
        item.taskBox = content.map.toSource(skip);
        d.contentSkip = skip + std::min<int>(4, int(rest.size()));
        tree_[block].contentBegin = content.map.toSource(d.contentSkip);
    }
}

void BlockParser::finalizeCode(int block) {
    BlockData& d = data(block);
    Node& code = tree_[block];
    std::vector<Segment> lines = d.lines;
    if (code.level > 0) {  // fenced: the first line holds the info string
        if (!lines.empty()) {
            const Segment info = lines.front();
            code.info = unescape(src_.sliced(info.begin, info.end - info.begin).trimmed());
            lines.erase(lines.begin());
        }
    } else {  // indented: trailing blank lines are not part of the block
        auto blankLine = [this](const Segment& s) {
            for (int i = s.begin; i < s.end; ++i)
                if (src_[i] != u' ') return false;
            return true;
        };
        while (!lines.empty() && blankLine(lines.back())) lines.pop_back();
        if (!lines.empty()) {
            code.lastLine = lines.back().line;
            code.end = lines.back().end;
        }
    }
    QString literal;
    for (const Segment& s : lines) {
        literal.append(QString(s.pad, u' '));
        literal.append(src_.sliced(s.begin, s.end - s.begin));
        literal.append(u'\n');
    }
    code.literal = literal;
    if (!lines.empty()) {
        code.contentBegin = lines.front().begin;
        code.contentEnd = lines.back().end;
    } else {
        code.contentBegin = code.contentEnd = code.end;
    }
}

void BlockParser::finalizeList(int block) {
    Node& list = tree_[block];
    auto endsWithBlankLine = [this](int n) {
        const Node& node = tree_[n];
        return node.next >= 0 && node.lastLine != tree_[node.next].firstLine - 1;
    };
    bool tight = true;
    for (int item = list.firstChild; item >= 0 && tight; item = tree_[item].next) {
        if (endsWithBlankLine(item)) {
            tight = false;
            break;
        }
        for (int sub = tree_[item].firstChild; sub >= 0; sub = tree_[sub].next) {
            if (endsWithBlankLine(sub)) {
                tight = false;
                break;
            }
        }
    }
    list.tight = tight;
    if (list.lastChild >= 0) {
        list.end = tree_[list.lastChild].end;
        list.lastLine = tree_[list.lastChild].lastLine;
    }
}

void BlockParser::processInlines() {
    Walker walker(tree_, 0);
    int node;
    bool entering;
    std::vector<int> leaves;
    while (walker.next(node, entering)) {
        if (!entering) continue;
        const NodeType t = type(node);
        if (t == NodeType::Paragraph || t == NodeType::Heading || t == NodeType::TableCell) leaves.push_back(node);
    }
    for (int leaf : leaves) {
        const auto [cb, ce] = parseInlinesOf(tree_, meta_, lineStarts_, lineEnds_, leaf, inline_, leaf);
        tree_[leaf].contentBegin = cb;
        tree_[leaf].contentEnd = ce;
    }
}

}  // namespace

Tree parse(QStringView text, const ParseOptions& options) {
    BlockParser parser(text, options.gfm);
    return parser.run();
}

Chunk parseChunk(const LineProvider& lines, int firstLine, int lineCount, const CutPredicate& cut,
                 const ParseOptions& options) {
    BlockParser parser(lines, firstLine, lineCount, cut, options);
    return parser.runChunk();
}

void addDefinitions(References& refs, const std::vector<Definition>& definitions) {
    for (const Definition& d : definitions)
        if (!refs.contains(d.label)) refs.insert(d.label, {d.url, d.title});
}

void parseLeafInlines(const Chunk& chunk, int leaf, const References& refs, const ParseOptions& options, Tree& out,
                      int parent) {
    InlineParser parser(out, refs, options.gfm);
    parseInlinesOf(chunk.tree, chunk.lines, chunk.lineStarts, chunk.lineEnds, leaf, parser, parent);
}

}  // namespace plumamd

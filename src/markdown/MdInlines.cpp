// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Port of the commonmark.js inline algorithm (BSD-2-Clause reference implementation of the
// CommonMark spec), reimplemented on top of the flat Tree with exact source positions.

#include "markdown/MdInlines.h"

#include <QRegularExpression>

#include <algorithm>

#include "markdown/MdText.h"

namespace plumamd::detail {

using namespace plumamd::text;

namespace {

// Subjects come from a source text that was sanitized to valid UTF-16 (parse() replaces lone
// surrogates), so PCRE's per-call validation of the whole subject can be skipped. Without this,
// every '<' would cost O(subject length).
constexpr auto kMatchAt = QRegularExpression::MatchOptions(QRegularExpression::AnchorAtOffsetMatchOption |
                                                           QRegularExpression::DontCheckSubjectStringMatchOption);

const QRegularExpression& reAutolinkUri() {
    static const QRegularExpression re(QStringLiteral("<[A-Za-z][A-Za-z0-9.+-]{1,31}:[^<>\\x00-\\x20]*>"));
    return re;
}

const QRegularExpression& reAutolinkEmail() {
    static const QRegularExpression re(QStringLiteral(
        "<([a-zA-Z0-9.!#$%&'*+/=?^_`{|}~-]+@[a-zA-Z0-9](?:[a-zA-Z0-9-]{0,61}[a-zA-Z0-9])?"
        "(?:\\.[a-zA-Z0-9](?:[a-zA-Z0-9-]{0,61}[a-zA-Z0-9])?)*)>"));
    return re;
}

const QRegularExpression& reHtmlTag() {
    static const QRegularExpression re([] {
        const QString ws = QStringLiteral("[ \\t\\n]");
        const QString tagName = QStringLiteral("[A-Za-z][A-Za-z0-9-]*");
        const QString attrName = QStringLiteral("[a-zA-Z_:][a-zA-Z0-9:._-]*");
        const QString attrValue = QStringLiteral("(?:[^\"'=<>`\\x00-\\x20]+|'[^']*'|\"[^\"]*\")");
        const QString attr = QStringLiteral("(?:%1+%2(?:%1*=%1*%3)?)").arg(ws, attrName, attrValue);
        const QString openTag = QStringLiteral("<%1%2*%3*/?>").arg(tagName, attr, ws);
        const QString closeTag = QStringLiteral("</%1%2*>").arg(tagName, ws);
        const QString comment = QStringLiteral("<!-->|<!--->|<!--[\\s\\S]*?-->");
        const QString pi = QStringLiteral("<\\?[\\s\\S]*?\\?>");
        const QString declaration = QStringLiteral("<![A-Za-z][^>]*>");
        const QString cdata = QStringLiteral("<!\\[CDATA\\[[\\s\\S]*?\\]\\]>");
        return QStringLiteral("(?:%1|%2|%3|%4|%5|%6)").arg(openTag, closeTag, comment, pi, declaration, cdata);
    }());
    return re;
}

bool isTextSpecial(QChar c, bool gfm) {
    switch (c.unicode()) {
    case u'\n':
    case u'\\':
    case u'`':
    case u'*':
    case u'_':
    case u'[':
    case u']':
    case u'!':
    case u'<':
    case u'&':
        return true;
    case u'~':
        return gfm;
    default:
        return false;
    }
}

// --- GFM extended autolinks (rules of cmark-gfm's autolink extension) ---

bool isHostChar(QChar c) {
    return !c.isSpace() && !isUnicodePunct(c.unicode());
}

// Length of a valid domain at the start of `s`, or 0.
int checkDomain(QStringView s, bool allowShort) {
    int i = 0;
    int periods = 0;
    int underscoresLast = 0;      // in the current (last) segment
    int underscoresPrevious = 0;  // in the segment before it
    for (; i < s.size(); ++i) {
        const QChar c = s[i];
        if (c == u'_') {
            ++underscoresLast;
        } else if (c == u'.') {
            if (i + 1 >= s.size() || !isHostChar(s[i + 1])) break;
            underscoresPrevious = underscoresLast;
            underscoresLast = 0;
            ++periods;
        } else if (c != u'-' && !isHostChar(c)) {
            break;
        }
    }
    if (i == 0 || underscoresLast > 0 || underscoresPrevious > 0) return 0;
    if (!allowShort && periods == 0) return 0;
    return i;
}

// Trims trailing punctuation that is not part of an autolink (cmark-gfm autolink_delim).
int trimAutolink(QStringView s, int end) {
    int opening = 0;
    int closing = 0;
    for (int i = 0; i < end; ++i) {
        if (s[i] == u'<') {
            end = i;
            break;
        }
        if (s[i] == u'(') ++opening;
        if (s[i] == u')') ++closing;
    }
    while (end > 0) {
        const QChar c = s[end - 1];
        switch (c.unicode()) {
        case u')':
            if (closing <= opening) return end;
            --closing;
            --end;
            break;
        case u'?':
        case u'!':
        case u'.':
        case u',':
        case u':':
        case u'*':
        case u'_':
        case u'~':
        case u'\'':
        case u'"':
            --end;
            break;
        case u';': {
            int i = end - 2;
            while (i > 0 && isAsciiAlpha(s[i])) --i;
            if (i < end - 2 && i >= 0 && s[i] == u'&')
                end = i;
            else
                --end;
            break;
        }
        default:
            return end;
        }
    }
    return end;
}

int linkEndFrom(QStringView s, int from) {
    int end = from;
    while (end < s.size() && !s[end].isSpace() && s[end] != u'<') ++end;
    return end;
}

struct AutolinkMatch {
    int begin = -1;
    int end = -1;
    QString url;
};

AutolinkMatch matchWww(QStringView s, int i) {
    if (i > 0) {
        const QChar before = s[i - 1];
        if (!before.isSpace() && before != u'*' && before != u'_' && before != u'~' && before != u'(') return {};
    }
    if (!s.sliced(i).startsWith(u"www.")) return {};
    const int domain = checkDomain(s.sliced(i), false);
    if (domain == 0) return {};
    const int end = i + trimAutolink(s.sliced(i), linkEndFrom(s, i + domain) - i);
    if (end <= i) return {};
    return {i, end, QStringLiteral("http://") + s.sliced(i, end - i).toString()};
}

AutolinkMatch matchUrl(QStringView s, int colon) {
    if (colon + 3 > s.size() || s[colon + 1] != u'/' || s[colon + 2] != u'/') return {};
    int begin = colon;
    while (begin > 0 && isAsciiAlpha(s[begin - 1])) --begin;
    const QStringView scheme = s.sliced(begin, colon - begin);
    if (scheme.compare(u"http", Qt::CaseInsensitive) != 0 && scheme.compare(u"https", Qt::CaseInsensitive) != 0 &&
        scheme.compare(u"ftp", Qt::CaseInsensitive) != 0)
        return {};
    const int domain = checkDomain(s.sliced(colon + 3), true);
    if (domain == 0) return {};
    const int end = begin + trimAutolink(s.sliced(begin), linkEndFrom(s, colon + 3 + domain) - begin);
    if (end <= colon + 3) return {};
    const QString text = s.sliced(begin, end - begin).toString();
    return {begin, end, text};
}

AutolinkMatch matchEmail(QStringView s, int at, int minBegin) {
    int begin = at;
    while (begin > minBegin) {
        const QChar c = s[begin - 1];
        if (isAsciiAlnum(c) || c == u'.' || c == u'+' || c == u'-' || c == u'_')
            --begin;
        else
            break;
    }
    if (begin == at) return {};
    int end = at + 1;
    int periods = 0;
    for (; end < s.size(); ++end) {
        const QChar c = s[end];
        if (isAsciiAlnum(c)) continue;
        if (c == u'.' && end + 1 < s.size() && isAsciiAlnum(s[end + 1])) {
            ++periods;
            continue;
        }
        if (c != u'-' && c != u'_') break;
    }
    if (end - at < 2 || periods == 0) return {};
    const QChar last = s[end - 1];
    if (!isAsciiAlpha(last) && last != u'.') return {};
    end = begin + trimAutolink(s.sliced(begin), end - begin);
    if (end <= at + 1) return {};
    return {begin, end, QStringLiteral("mailto:") + s.sliced(begin, end - begin).toString()};
}

}  // namespace

// --- SourceMap ---

int SourceMap::toSource(int contentPos) const {
    if (pieces_.empty()) return contentPos;
    auto it = std::upper_bound(pieces_.begin(), pieces_.end(), contentPos,
                               [](int pos, const Piece& p) { return pos < p.content; });
    if (it != pieces_.begin()) --it;
    const int offset = contentPos - it->content;
    if (offset < it->pad) return it->source - 1;
    return it->source + offset - it->pad;
}

void SourceMap::mapRange(int& begin, int& end) const {
    if (end > begin) {
        const int b = toSource(begin);
        end = toSource(end - 1) + 1;
        begin = b;
    } else {
        begin = end = toSource(begin);
    }
}

// --- InlineParser ---

QChar InlineParser::peek(int offset) const {
    const int i = pos_ + offset;
    return i < subject_->size() ? subject_->at(i) : QChar();
}

int InlineParser::addNode(NodeType type, int begin, int end) {
    const int n = tree_.add(type);
    tree_[n].begin = begin;
    tree_[n].end = end;
    tree_.append(block_, n);
    return n;
}

int InlineParser::addText(int begin, int end, const QString& literal) {
    const int n = addNode(NodeType::Text, begin, end);
    tree_[n].literal = literal;
    return n;
}

void InlineParser::parse(int parent, const QString& subject, int base, const SourceMap& map) {
    subject_ = &subject;
    pos_ = 0;
    base_ = base;
    block_ = parent;
    delimiters_.clear();
    lastDelimiter_ = -1;
    brackets_.clear();
    backticksScanned_ = false;
    lastBacktickRun_.clear();
    lastCommentEnd_ = lastPiEnd_ = lastCdataEnd_ = -2;
    const size_t firstNode = tree_.nodes.size();

    const int n = int(subject.size());
    while (pos_ < n) {
        switch (subject[pos_].unicode()) {
        case u'\n': parseNewline(); break;
        case u'\\': parseBackslash(); break;
        case u'`': parseBackticks(); break;
        case u'*':
        case u'_': parseDelimiterRun(subject[pos_].unicode()); break;
        case u'~':
            if (gfm_)
                parseDelimiterRun(u'~');
            else
                parseString();
            break;
        case u'[': parseOpenBracket(); break;
        case u'!': parseBang(); break;
        case u']': parseCloseBracket(); break;
        case u'<': parseLessThan(); break;
        case u'&': parseEntity(); break;
        default: parseString();
        }
    }
    processEmphasis(-1);
    if (gfm_) extendedAutolinks(parent);

    // Subject positions -> source positions.
    for (size_t i = firstNode; i < tree_.nodes.size(); ++i) {
        Node& node = tree_.nodes[i];
        int b = node.begin + base;
        int e = node.end + base;
        map.mapRange(b, e);
        node.begin = b;
        node.end = e;
        if (node.type == NodeType::Code) {
            b = node.contentBegin + base;
            e = node.contentEnd + base;
            map.mapRange(b, e);
            node.contentBegin = b;
            node.contentEnd = e;
        }
    }
    subject_ = nullptr;
}

void InlineParser::parseNewline() {
    const int newline = pos_++;
    // Trailing spaces belong to the break; two or more make it a hard break.
    int breakBegin = newline;
    while (breakBegin > 0 && subject_->at(breakBegin - 1) == u' ') --breakBegin;
    bool hard = false;
    const int last = tree_[block_].lastChild;
    if (last >= 0 && tree_[last].type == NodeType::Text && tree_[last].literal.endsWith(u' ')) {
        QString& literal = tree_[last].literal;
        int spaces = 0;
        while (spaces < literal.size() && literal[literal.size() - 1 - spaces] == u' ') ++spaces;
        hard = spaces >= 2;
        literal.chop(spaces);
        if (tree_[last].end > breakBegin) tree_[last].end = std::max(tree_[last].begin, breakBegin);
    }
    while (pos_ < subject_->size() && subject_->at(pos_) == u' ') ++pos_;
    addNode(hard ? NodeType::LineBreak : NodeType::SoftBreak, breakBegin, pos_);
}

void InlineParser::parseBackslash() {
    const int start = pos_++;
    const QChar c = peek();
    if (c == u'\n') {
        ++pos_;
        addNode(NodeType::LineBreak, start, pos_);
    } else if (pos_ < subject_->size() && isAsciiPunct(c)) {
        ++pos_;
        addText(start, pos_, QString(c));
    } else {
        addText(start, pos_, QStringLiteral("\\"));
    }
}

void InlineParser::parseBackticks() {
    const QString& s = *subject_;
    const int n = int(s.size());
    const int start = pos_;
    while (pos_ < n && s[pos_] == u'`') ++pos_;
    const int length = pos_ - start;
    const int after = pos_;

    if (!backticksScanned_ || lastBacktickRun_.value(length, -1) >= after) {
        int i = after;
        while (i < n) {
            if (s[i] != u'`') {
                ++i;
                continue;
            }
            int runEnd = i;
            while (runEnd < n && s[runEnd] == u'`') ++runEnd;
            const int runLength = runEnd - i;
            lastBacktickRun_[runLength] = i;
            if (runLength == length) {
                QString contents = s.mid(after, i - after);
                contents.replace(u'\n', u' ');
                int contentBegin = after;
                int contentEnd = i;
                if (contents.size() >= 2 && contents.front() == u' ' && contents.back() == u' ' &&
                    contents.count(u' ') != contents.size()) {
                    contents = contents.mid(1, contents.size() - 2);
                    ++contentBegin;
                    --contentEnd;
                }
                const int node = addNode(NodeType::Code, start, runEnd);
                tree_[node].literal = contents;
                tree_[node].contentBegin = contentBegin;
                tree_[node].contentEnd = contentEnd;
                pos_ = runEnd;
                return;
            }
            i = runEnd;
        }
        backticksScanned_ = true;
    }
    // No matching closer: the backticks are literal text.
    pos_ = after;
    addText(start, after);
}

void InlineParser::parseDelimiterRun(char16_t cc) {
    const QString& s = *subject_;
    const int start = pos_;
    while (pos_ < s.size() && s[pos_] == cc) ++pos_;
    const int count = pos_ - start;

    const char32_t before = codePointBefore(s, start);
    const char32_t after = codePointAt(s, pos_);
    const bool afterSpace = isUnicodeWhitespace(after);
    const bool afterPunct = isUnicodePunct(after);
    const bool beforeSpace = isUnicodeWhitespace(before);
    const bool beforePunct = isUnicodePunct(before);
    const bool leftFlanking = !afterSpace && (!afterPunct || beforeSpace || beforePunct);
    const bool rightFlanking = !beforeSpace && (!beforePunct || afterSpace || afterPunct);
    bool canOpen = leftFlanking;
    bool canClose = rightFlanking;
    if (cc == u'_') {
        canOpen = leftFlanking && (!rightFlanking || beforePunct);
        canClose = rightFlanking && (!leftFlanking || afterPunct);
    }

    const int node = addText(start, pos_);
    if (cc == u'~' && count > 2) return;  // GFM strikethrough uses one or two tildes
    if (!canOpen && !canClose) return;
    delimiters_.push_back({node, cc, count, count, canOpen, canClose, lastDelimiter_, -1});
    const int d = int(delimiters_.size()) - 1;
    if (lastDelimiter_ >= 0) delimiters_[size_t(lastDelimiter_)].next = d;
    lastDelimiter_ = d;
}

void InlineParser::removeDelimiter(int d) {
    Delimiter& x = delimiters_[size_t(d)];
    if (x.prev >= 0) delimiters_[size_t(x.prev)].next = x.next;
    if (x.next < 0)
        lastDelimiter_ = x.prev;
    else
        delimiters_[size_t(x.next)].prev = x.prev;
}

void InlineParser::processEmphasis(int stackBottom) {
    // Lower bound for opener searches, per closer kind (commonmark.js openers_bottom).
    int openersBottom[16];
    std::fill(std::begin(openersBottom), std::end(openersBottom), stackBottom);

    int closer = lastDelimiter_;
    while (closer >= 0 && delimiters_[size_t(closer)].prev != stackBottom) closer = delimiters_[size_t(closer)].prev;

    while (closer >= 0) {
        Delimiter& cl = delimiters_[size_t(closer)];
        if (!cl.canClose) {
            closer = cl.next;
            continue;
        }
        const char16_t cc = cl.cc;
        int bottomIndex;
        if (cc == u'~')
            bottomIndex = 14 + (cl.count == 2 ? 1 : 0);
        else
            bottomIndex = (cc == u'_' ? 2 : 8) + (cl.canOpen ? 3 : 0) + cl.original % 3;

        int opener = cl.prev;
        bool found = false;
        while (opener >= 0 && opener != stackBottom && opener != openersBottom[bottomIndex]) {
            const Delimiter& op = delimiters_[size_t(opener)];
            if (cc == u'~') {
                if (op.cc == u'~' && op.canOpen && op.count == cl.count) {
                    found = true;
                    break;
                }
            } else {
                const bool oddMatch = (cl.canOpen || op.canClose) && cl.original % 3 != 0 &&
                                      (op.original + cl.original) % 3 == 0;
                if (op.cc == cc && op.canOpen && !oddMatch) {
                    found = true;
                    break;
                }
            }
            opener = op.prev;
        }

        const int oldCloser = closer;
        if (!found) {
            closer = cl.next;
            openersBottom[bottomIndex] = cl.prev;
            if (!cl.canOpen) removeDelimiter(oldCloser);
            continue;
        }

        Delimiter& op = delimiters_[size_t(opener)];
        const int use = cc == u'~' ? cl.count : (cl.count >= 2 && op.count >= 2 ? 2 : 1);
        op.count -= use;
        cl.count -= use;
        const int openerNode = op.node;
        const int closerNode = cl.node;
        tree_[openerNode].literal.chop(use);
        tree_[openerNode].end -= use;
        tree_[closerNode].literal.chop(use);
        const int closerBegin = tree_[closerNode].begin;
        tree_[closerNode].begin += use;

        const NodeType type = cc == u'~' ? NodeType::Strike : (use == 1 ? NodeType::Emph : NodeType::Strong);
        const int emph = tree_.add(type);
        tree_[emph].begin = tree_[openerNode].end;
        tree_[emph].end = closerBegin + use;
        for (int tmp = tree_[openerNode].next; tmp >= 0 && tmp != closerNode;) {
            const int next = tree_[tmp].next;
            tree_.unlink(tmp);
            tree_.append(emph, tmp);
            tmp = next;
        }
        tree_.insertAfter(openerNode, emph);

        // Delimiters between opener and closer can no longer match.
        if (op.next != closer) {
            op.next = closer;
            cl.prev = opener;
        }
        if (op.count == 0) {
            tree_.unlink(openerNode);
            removeDelimiter(opener);
        }
        if (cl.count == 0) {
            tree_.unlink(closerNode);
            const int next = cl.next;
            removeDelimiter(closer);
            closer = next;
        }
    }
    while (lastDelimiter_ >= 0 && lastDelimiter_ != stackBottom) removeDelimiter(lastDelimiter_);
}

void InlineParser::parseOpenBracket() {
    const int start = pos_++;
    const int node = addText(start, pos_, QStringLiteral("["));
    if (!brackets_.empty()) brackets_.back().bracketAfter = true;
    brackets_.push_back({node, -1, lastDelimiter_, start, false, true, false});
}

void InlineParser::parseBang() {
    const int start = pos_++;
    if (peek() == u'[') {
        ++pos_;
        const int node = addText(start, pos_, QStringLiteral("!["));
        if (!brackets_.empty()) brackets_.back().bracketAfter = true;
        brackets_.push_back({node, -1, lastDelimiter_, start + 1, true, true, false});
    } else {
        addText(start, pos_, QStringLiteral("!"));
    }
}

void InlineParser::spnl() {
    const QString& s = *subject_;
    while (pos_ < s.size() && isSpaceOrTab(s[pos_])) ++pos_;
    if (pos_ < s.size() && s[pos_] == u'\n') {
        ++pos_;
        while (pos_ < s.size() && isSpaceOrTab(s[pos_])) ++pos_;
    }
}

int InlineParser::linkLabelLength() const {
    const QString& s = *subject_;
    if (pos_ >= s.size() || s[pos_] != u'[') return 0;
    for (int i = pos_ + 1; i < s.size(); ++i) {
        const QChar c = s[i];
        if (c == u'\\') {
            if (i + 1 >= s.size()) return 0;
            ++i;
        } else if (c == u'[') {
            return 0;
        } else if (c == u']') {
            return i - pos_ - 1 <= 999 ? i + 1 - pos_ : 0;
        }
    }
    return 0;
}

bool InlineParser::parseLinkDestination(QString& out) {
    const QString& s = *subject_;
    const int n = int(s.size());
    if (peek() == u'<') {
        for (int i = pos_ + 1; i < n; ++i) {
            const QChar c = s[i];
            if (c == u'\\' && i + 1 < n && s[i + 1] != u'\n') {
                ++i;
            } else if (c == u'>') {
                out = unescape(QStringView(s).sliced(pos_ + 1, i - pos_ - 1));
                pos_ = i + 1;
                return true;
            } else if (c == u'<' || c == u'\n') {
                return false;
            }
        }
        return false;
    }
    const int save = pos_;
    int parens = 0;
    while (pos_ < n) {
        const QChar c = s[pos_];
        if (c == u'\\' && pos_ + 1 < n && isAsciiPunct(s[pos_ + 1])) {
            pos_ += 2;
        } else if (c == u'(') {
            ++pos_;
            // The spec allows limiting the nesting; cmark uses 32. Keeps "[a](b" * n linear.
            if (++parens > 32) break;
        } else if (c == u')') {
            if (parens < 1) break;
            ++pos_;
            --parens;
        } else if (c.unicode() <= 0x20) {
            break;
        } else {
            ++pos_;
        }
    }
    if ((pos_ == save && peek() != u')') || parens != 0) {
        pos_ = save;
        return false;
    }
    out = unescape(QStringView(s).sliced(save, pos_ - save));
    return true;
}

bool InlineParser::parseLinkTitle(QString& out) {
    const QString& s = *subject_;
    const QChar open = peek();
    QChar close;
    if (open == u'"' || open == u'\'')
        close = open;
    else if (open == u'(')
        close = u')';
    else
        return false;
    for (int i = pos_ + 1; i < s.size(); ++i) {
        const QChar c = s[i];
        if (c == u'\\' && i + 1 < s.size()) {
            ++i;
        } else if (c == close) {
            out = unescape(QStringView(s).sliced(pos_ + 1, i - pos_ - 1));
            pos_ = i + 1;
            return true;
        } else if (open == u'(' && c == u'(') {
            return false;
        }
    }
    return false;
}

void InlineParser::parseCloseBracket() {
    const QString& s = *subject_;
    const int closePos = pos_++;
    const int afterClose = pos_;

    if (brackets_.empty()) {
        addText(closePos, pos_, QStringLiteral("]"));
        return;
    }
    const Bracket opener = brackets_.back();
    if (!opener.active) {
        addText(closePos, pos_, QStringLiteral("]"));
        removeBracket();
        return;
    }

    QString url;
    QString title;
    bool matched = false;

    // Inline link: [text](destination "title")
    if (peek() == u'(') {
        ++pos_;
        spnl();
        if (parseLinkDestination(url)) {
            const int beforeTitle = pos_;
            spnl();
            if (pos_ > beforeTitle && isUnicodeWhitespace(s[pos_ - 1].unicode())) parseLinkTitle(title);
            spnl();
            if (peek() == u')') {
                ++pos_;
                matched = true;
            }
        }
        if (!matched) {
            pos_ = afterClose;
            url.clear();
            title.clear();
        }
    }

    // Reference link: [text][label], [label][] or [label]
    if (!matched) {
        const int beforeLabel = pos_;
        const int n = linkLabelLength();
        QStringView label;
        bool haveLabel = false;
        if (n > 2) {
            label = QStringView(s).sliced(beforeLabel + 1, n - 2);
            haveLabel = true;
        } else if (!opener.bracketAfter) {
            label = QStringView(s).sliced(opener.index + 1, closePos - opener.index - 1);
            haveLabel = label.size() <= 999;
        }
        pos_ = n == 0 ? afterClose : beforeLabel + n;
        if (haveLabel) {
            const auto it = refs_.constFind(normalizeLabel(label));
            if (it != refs_.cend()) {
                url = it->url;
                title = it->title;
                matched = true;
            }
        }
    }

    if (!matched) {
        removeBracket();
        pos_ = afterClose;
        addText(closePos, afterClose, QStringLiteral("]"));
        return;
    }

    const int link = tree_.add(opener.image ? NodeType::Image : NodeType::Link);
    tree_[link].begin = opener.image ? opener.index - 1 : opener.index;
    tree_[link].end = pos_;
    tree_[link].url = url;
    tree_[link].title = title;
    for (int tmp = tree_[opener.node].next; tmp >= 0;) {
        const int next = tree_[tmp].next;
        tree_.unlink(tmp);
        tree_.append(link, tmp);
        tmp = next;
    }
    tree_.append(block_, link);
    processEmphasis(opener.prevDelimiter);
    removeBracket();
    tree_.unlink(opener.node);
    // Links may not contain other links: deactivate the link openers before this one.
    if (!opener.image) {
        for (Bracket& b : brackets_)
            if (!b.image) b.active = false;
    }
}

void InlineParser::parseLessThan() {
    const QString& s = *subject_;
    const int start = pos_;
    QRegularExpressionMatch m = reAutolinkEmail().match(s, start, QRegularExpression::NormalMatch, kMatchAt);
    if (m.hasMatch()) {
        pos_ = int(m.capturedEnd());
        const int link = addNode(NodeType::Link, start, pos_);
        const QString address = m.captured(1);
        tree_[link].url = QStringLiteral("mailto:") + address;
        const int text = tree_.add(NodeType::Text);
        tree_[text].begin = start + 1;
        tree_[text].end = pos_ - 1;
        tree_[text].literal = address;
        tree_.append(link, text);
        return;
    }
    m = reAutolinkUri().match(s, start, QRegularExpression::NormalMatch, kMatchAt);
    if (m.hasMatch()) {
        pos_ = int(m.capturedEnd());
        const int link = addNode(NodeType::Link, start, pos_);
        const QString uri = s.mid(start + 1, pos_ - start - 2);
        tree_[link].url = uri;
        const int text = tree_.add(NodeType::Text);
        tree_[text].begin = start + 1;
        tree_[text].end = pos_ - 1;
        tree_[text].literal = uri;
        tree_.append(link, text);
        return;
    }
    // Comments, processing instructions and CDATA scan ahead for their terminator; skip the
    // regex when the terminator does not occur later in the subject (keeps "<!--" * n linear).
    auto terminatorAfter = [&](QStringView opener, QStringView terminator, int& cache) {
        if (!QStringView(s).sliced(start).startsWith(opener)) return true;
        if (cache == -2) cache = int(s.lastIndexOf(terminator));
        return cache > start;
    };
    if (terminatorAfter(u"<!--", u"-->", lastCommentEnd_) && terminatorAfter(u"<?", u"?>", lastPiEnd_) &&
        terminatorAfter(u"<![CDATA[", u"]]>", lastCdataEnd_))
        m = reHtmlTag().match(s, start, QRegularExpression::NormalMatch, kMatchAt);
    else
        m = QRegularExpressionMatch();
    if (m.hasMatch()) {
        pos_ = int(m.capturedEnd());
        const int node = addNode(NodeType::HtmlInline, start, pos_);
        tree_[node].literal = m.captured(0);
        return;
    }
    ++pos_;
    addText(start, pos_, QStringLiteral("<"));
}

void InlineParser::parseEntity() {
    const int start = pos_;
    QString decoded;
    const qsizetype length = matchEntity(*subject_, start, &decoded);
    if (length > 0) {
        pos_ += int(length);
        addText(start, pos_, decoded);
    } else {
        ++pos_;
        addText(start, pos_, QStringLiteral("&"));
    }
}

void InlineParser::parseString() {
    const QString& s = *subject_;
    const int start = pos_++;
    while (pos_ < s.size() && !isTextSpecial(s[pos_], gfm_)) ++pos_;
    addText(start, pos_);
}

int InlineParser::parseReference(const QString& subject, int pos, RefMap& refs, Definition* definition) {
    subject_ = &subject;
    pos_ = pos;
    const QString& s = subject;
    auto fail = [this] {
        subject_ = nullptr;
        return 0;
    };

    const int labelLength = linkLabelLength();
    if (labelLength == 0) return fail();
    const QStringView label = QStringView(s).sliced(pos + 1, labelLength - 2);
    pos_ += labelLength;
    if (peek() != u':') return fail();
    ++pos_;
    spnl();
    QString url;
    if (!parseLinkDestination(url)) return fail();

    auto atLineEnd = [this, &s] {
        int i = pos_;
        while (i < s.size() && isSpaceOrTab(s[i])) ++i;
        if (i < s.size() && s[i] != u'\n') return false;
        pos_ = i < s.size() ? i + 1 : i;
        return true;
    };

    const int beforeTitle = pos_;
    spnl();
    QString title;
    bool haveTitle = false;
    if (pos_ != beforeTitle) haveTitle = parseLinkTitle(title);
    if (!haveTitle) pos_ = beforeTitle;
    if (!atLineEnd()) {
        if (!haveTitle) return fail();
        // The title is followed by more text: the definition may still be valid without it.
        title.clear();
        pos_ = beforeTitle;
        if (!atLineEnd()) return fail();
    }
    const QString key = normalizeLabel(label);
    if (key.isEmpty()) return fail();
    if (!refs.contains(key)) refs.insert(key, {url, title});
    if (definition) {
        definition->label = key;
        definition->url = url;
        definition->title = title;
    }
    const int consumed = pos_ - pos;
    subject_ = nullptr;
    return consumed;
}

// --- GFM extended autolinks ---

void InlineParser::extendedAutolinks(int parent) {
    // Iterative: emphasis can be nested tens of thousands of levels deep in hostile input.
    std::vector<int> pending{parent};
    while (!pending.empty()) {
        const int container = pending.back();
        pending.pop_back();
        mergeAdjacentText(container);
        for (int child = tree_[container].firstChild; child >= 0;) {
            const int next = tree_[child].next;
            switch (tree_[child].type) {
            case NodeType::Text: linkifyText(child); break;
            case NodeType::Emph:
            case NodeType::Strong:
            case NodeType::Strike: pending.push_back(child); break;
            default: break;
            }
            child = next;
        }
    }
}

void InlineParser::mergeAdjacentText(int parent) {
    const QString& s = *subject_;
    auto plain = [this, &s](int n) {
        const Node& node = tree_[n];
        return node.type == NodeType::Text && node.begin >= 0 && node.end <= s.size() &&
               node.end - node.begin == node.literal.size() &&
               QStringView(s).sliced(node.begin, node.end - node.begin) == node.literal;
    };
    for (int child = tree_[parent].firstChild; child >= 0; child = tree_[child].next) {
        if (!plain(child)) continue;
        while (tree_[child].next >= 0 && plain(tree_[child].next) &&
               tree_[tree_[child].next].begin == tree_[child].end) {
            const int next = tree_[child].next;
            tree_[child].literal += tree_[next].literal;
            tree_[child].end = tree_[next].end;
            tree_.unlink(next);
        }
    }
}

void InlineParser::linkifyText(int textNode) {
    // Only text that maps 1:1 onto the source can be split with exact positions.
    if (tree_[textNode].end - tree_[textNode].begin != tree_[textNode].literal.size()) return;
    const QString text = tree_[textNode].literal;
    const int base = tree_[textNode].begin;
    const QStringView s(text);

    std::vector<AutolinkMatch> matches;
    int consumed = 0;
    for (int i = 0; i < s.size(); ++i) {
        AutolinkMatch m;
        const QChar c = s[i];
        if (c == u'w')
            m = matchWww(s, i);
        else if (c == u':')
            m = matchUrl(s, i);
        else if (c == u'@')
            m = matchEmail(s, i, consumed);
        if (m.begin < consumed || m.end <= m.begin) continue;
        consumed = m.end;
        i = m.end - 1;
        matches.push_back(std::move(m));
    }
    if (matches.empty()) return;

    // textNode keeps the text before the first link; each link is followed by the text up to
    // the next one.
    tree_[textNode].literal = s.first(matches.front().begin).toString();
    tree_[textNode].end = base + matches.front().begin;
    int previous = textNode;
    for (size_t k = 0; k < matches.size(); ++k) {
        const AutolinkMatch& m = matches[k];
        const int link = tree_.add(NodeType::Link);
        tree_[link].begin = base + m.begin;
        tree_[link].end = base + m.end;
        tree_[link].url = m.url;
        const int label = tree_.add(NodeType::Text);
        tree_[label].begin = base + m.begin;
        tree_[label].end = base + m.end;
        tree_[label].literal = s.sliced(m.begin, m.end - m.begin).toString();
        tree_.append(link, label);
        tree_.insertAfter(previous, link);
        previous = link;
        const int restEnd = k + 1 < matches.size() ? matches[k + 1].begin : int(s.size());
        if (restEnd > m.end) {
            const int rest = tree_.add(NodeType::Text);
            tree_[rest].begin = base + m.end;
            tree_[rest].end = base + restEnd;
            tree_[rest].literal = s.sliced(m.end, restEnd - m.end).toString();
            tree_.insertAfter(previous, rest);
            previous = rest;
        }
    }
    if (tree_[textNode].literal.isEmpty()) tree_.unlink(textNode);
}

}  // namespace plumamd::detail

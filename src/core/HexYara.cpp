// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "core/HexYara.h"

#include <QCoreApplication>
#include <QRegularExpression>

#include <algorithm>

namespace plumacode::yara {

namespace {

struct HexYara {
    Q_DECLARE_TR_FUNCTIONS(HexYara)
};

constexpr int kMaxMatches = 10000;

// --- The rules, compiled -------------------------------------------------------------------

struct YString {
    QString id;
    QRegularExpression re;
};

struct Node;
using NodePtr = std::unique_ptr<Node>;
struct Node {
    enum Kind { Number, Filesize, Present, At, In, Count, CountIn, Offset, Length, Read, Neg, BitNot, Not, Binary, Of, RuleRef };
    Kind kind = Number;
    qint64 value = 0;
    QString op;
    int string = -1;
    std::vector<int> set;
    int width = 1;
    bool isSigned = false;
    bool big = false;
    int quantifier = 0;  // Of: -1 any, -2 all, -3 none, else `a` holds N
    NodePtr a, b, c;
};

struct Rule {
    QString name;
    QStringList tags;
    QMap<QString, QString> meta;
    std::vector<YString> strings;
    NodePtr condition;
};

// --- Parsing -------------------------------------------------------------------------------

struct ParseError {
    int position;
    QString message;
};

class Parser {
public:
    explicit Parser(const QString& source) : s_(source) {}

    std::vector<Rule> rules() {
        std::vector<Rule> out;
        for (;;) {
            skip();
            if (atEnd()) return out;
            QString word = identifier();
            if (word == QLatin1String("import") || word == QLatin1String("include"))
                fail(HexYara::tr("Modules and includes (“%1”) are not supported.").arg(word));
            while (word == QLatin1String("private") || word == QLatin1String("global")) {
                skip();
                word = identifier();
            }
            if (word != QLatin1String("rule")) fail(HexYara::tr("“rule” expected."));
            out.push_back(rule(out));
        }
    }

    int lineOf(int position) const { return int(s_.left(position).count(u'\n')) + 1; }

private:
    [[noreturn]] void fail(const QString& message) { throw ParseError{int(p_), message}; }
    bool atEnd() const { return p_ >= s_.size(); }
    QChar peek(qsizetype ahead = 0) const { return p_ + ahead < s_.size() ? s_[p_ + ahead] : QChar(); }

    void skip() {
        for (;;) {
            while (!atEnd() && peek().isSpace()) ++p_;
            if (peek() == u'/' && peek(1) == u'/') {
                while (!atEnd() && peek() != u'\n') ++p_;
            } else if (peek() == u'/' && peek(1) == u'*') {
                const qsizetype end = s_.indexOf(QLatin1String("*/"), p_ + 2);
                if (end < 0) fail(HexYara::tr("A comment is not closed."));
                p_ = end + 2;
            } else {
                return;
            }
        }
    }
    bool isWordChar(QChar c) const { return c.isLetterOrNumber() || c == u'_'; }
    QString identifier() {
        skip();
        const qsizetype start = p_;
        while (!atEnd() && isWordChar(peek())) ++p_;
        if (p_ == start) fail(HexYara::tr("A name expected."));
        return s_.mid(start, p_ - start);
    }
    void expect(QChar c) {
        skip();
        if (peek() != c) fail(HexYara::tr("“%1” expected.").arg(c));
        ++p_;
    }
    bool accept(QStringView token) {
        skip();
        if (!QStringView(s_).sliced(p_).startsWith(token)) return false;
        // A word must end there.
        if (isWordChar(token.back()) && isWordChar(peek(token.size()))) return false;
        p_ += token.size();
        return true;
    }
    // The next word, without taking it.
    QString peekWord() {
        skip();
        qsizetype e = p_;
        while (e < s_.size() && isWordChar(s_[e])) ++e;
        return s_.mid(p_, e - p_);
    }
    bool sectionNext() {
        const qsizetype keep = p_;
        const QString word = peekWord();
        p_ += word.size();
        skip();
        const bool section = !word.isEmpty() && peek() == u':';
        p_ = keep;
        return section;
    }

    Rule rule(const std::vector<Rule>& earlier) {
        Rule r;
        r.name = identifier();
        for (const Rule& e : earlier)
            if (e.name == r.name) fail(HexYara::tr("Rule “%1” is defined twice.").arg(r.name));
        skip();
        if (peek() == u':') {
            ++p_;
            skip();
            while (!atEnd() && peek() != u'{') r.tags << identifier(), skip();
        }
        expect(u'{');
        bool hasCondition = false;
        for (;;) {
            skip();
            if (peek() == u'}') {
                ++p_;
                break;
            }
            const QString section = identifier();
            expect(u':');
            if (section == QLatin1String("meta")) {
                meta(r);
            } else if (section == QLatin1String("strings")) {
                strings(r);
            } else if (section == QLatin1String("condition")) {
                rules_ = &earlier;
                rule_ = &r;
                r.condition = expression();
                hasCondition = true;
            } else {
                fail(HexYara::tr("Unknown section “%1”.").arg(section));
            }
        }
        if (!hasCondition) fail(HexYara::tr("Rule “%1” has no condition.").arg(r.name));
        return r;
    }

    void meta(Rule& r) {
        for (;;) {
            skip();
            if (peek() == u'}' || sectionNext()) return;
            const QString key = identifier();
            expect(u'=');
            skip();
            if (peek() == u'"') r.meta.insert(key, QString::fromLatin1(quoted()));
            else if (peek() == u'-' || peek().isDigit()) r.meta.insert(key, QString::number(number()));
            else r.meta.insert(key, identifier());
        }
    }

    // A quoted text, its escapes as bytes.
    QByteArray quoted() {
        expect(u'"');
        QByteArray out;
        for (;;) {
            if (atEnd() || peek() == u'\n') fail(HexYara::tr("A text is not closed."));
            const QChar c = s_[p_++];
            if (c == u'"') return out;
            if (c != u'\\') {
                out += c.unicode() < 0x80 ? QByteArray(1, char(c.unicode())) : QString(c).toUtf8();
                continue;
            }
            if (atEnd()) fail(HexYara::tr("A text is not closed."));
            const QChar e = s_[p_++];
            switch (e.unicode()) {
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case 'x': {
                bool ok = false;
                const int v = s_.mid(p_, 2).toInt(&ok, 16);
                if (!ok) fail(HexYara::tr("“\\x” needs two hex digits."));
                out += char(v);
                p_ += 2;
                break;
            }
            default: fail(HexYara::tr("Unknown escape “\\%1”.").arg(e));
            }
        }
    }

    static QString byteRe(uchar b) { return QStringLiteral("\\x{%1}").arg(b, 2, 16, QLatin1Char('0')); }

    QString hexPattern() {
        expect(u'{');
        QString re;
        for (;;) {
            skip();
            if (atEnd()) fail(HexYara::tr("A hex string is not closed."));
            const QChar c = peek();
            if (c == u'}') {
                ++p_;
                break;
            }
            if (c == u'(') {
                re += QStringLiteral("(?:");
                ++p_;
            } else if (c == u')') {
                re += u')';
                ++p_;
            } else if (c == u'|') {
                re += u'|';
                ++p_;
            } else if (c == u'[') {
                const qsizetype end = s_.indexOf(u']', p_);
                if (end < 0) fail(HexYara::tr("A jump is not closed."));
                const QString jump = s_.mid(p_ + 1, end - p_ - 1).remove(u' ');
                static const QRegularExpression form(QStringLiteral("^(\\d*)(-?)(\\d*)$"));
                const auto m = form.match(jump);
                if (!m.hasMatch() || (m.captured(1).isEmpty() && m.captured(2).isEmpty())) fail(HexYara::tr("A jump is [n], [n-m] or [n-]."));
                const QString from = m.captured(1).isEmpty() ? QStringLiteral("0") : m.captured(1);
                re += m.captured(2).isEmpty() ? QStringLiteral(".{%1}").arg(from) : QStringLiteral(".{%1,%2}").arg(from, m.captured(3));
                p_ = end + 1;
            } else {
                const QChar hi = peek();
                const QChar lo = peek(1);
                auto digit = [](QChar d) { return d == u'?' ? -1 : QString(d).toInt(nullptr, 16); };
                auto isDigit = [](QChar d) { return d == u'?' || (d.unicode() < 128 && std::isxdigit(d.unicode())); };
                if (!isDigit(hi) || !isDigit(lo)) fail(HexYara::tr("Not a hex byte: “%1%2”.").arg(hi, lo));
                const int h = digit(hi);
                const int l = digit(lo);
                if (h < 0 && l < 0) re += u'.';
                else if (h >= 0 && l >= 0) re += byteRe(uchar(h << 4 | l));
                else {
                    re += u'[';
                    for (int k = 0; k < 16; ++k) re += byteRe(uchar(h < 0 ? (k << 4 | l) : (h << 4 | k)));
                    re += u']';
                }
                p_ += 2;
            }
        }
        if (re.isEmpty()) fail(HexYara::tr("An empty hex string."));
        return re;
    }

    void strings(Rule& r) {
        for (;;) {
            skip();
            if (peek() != u'$') return;
            ++p_;
            QString id = QStringLiteral("$");
            if (isWordChar(peek())) id += identifier();
            else id += QStringLiteral("_%1").arg(r.strings.size());  // anonymous
            for (const YString& y : r.strings)
                if (y.id == id) fail(HexYara::tr("String %1 is defined twice.").arg(id));
            expect(u'=');
            skip();
            QString pattern;
            QRegularExpression::PatternOptions options = QRegularExpression::DotMatchesEverythingOption;
            bool text = false;
            QByteArray textBytes;
            if (peek() == u'"') {
                text = true;
                textBytes = quoted();
                if (textBytes.isEmpty()) fail(HexYara::tr("An empty text string."));
            } else if (peek() == u'{') {
                pattern = hexPattern();
            } else if (peek() == u'/') {
                ++p_;
                const qsizetype start = p_;
                while (!atEnd() && peek() != u'/') {
                    if (peek() == u'\\') ++p_;
                    if (peek() == u'\n') fail(HexYara::tr("A regular expression is not closed."));
                    ++p_;
                }
                if (atEnd()) fail(HexYara::tr("A regular expression is not closed."));
                pattern = s_.mid(start, p_ - start).replace(QStringLiteral("\\/"), QStringLiteral("/"));
                ++p_;
                options = {};
                while (peek() == u'i' || peek() == u's') {
                    options |= peek() == u'i' ? QRegularExpression::CaseInsensitiveOption : QRegularExpression::DotMatchesEverythingOption;
                    ++p_;
                }
            } else {
                fail(HexYara::tr("A string is “text”, { hex } or /regex/."));
            }
            bool nocase = false, wide = false, ascii = false, fullword = false;
            for (;;) {
                const QString word = peekWord();
                if (word == QLatin1String("nocase")) nocase = true;
                else if (word == QLatin1String("wide")) wide = true;
                else if (word == QLatin1String("ascii")) ascii = true;
                else if (word == QLatin1String("fullword")) fullword = true;
                else if (word == QLatin1String("private")) {
                } else if (word == QLatin1String("xor") || word == QLatin1String("base64") || word == QLatin1String("base64wide"))
                    fail(HexYara::tr("The modifier “%1” is not supported.").arg(word));
                else break;
                p_ += word.size();
            }
            if (text) {
                QString narrow, wideForm;
                for (const char ch : std::as_const(textBytes)) {
                    const uchar b = uchar(ch);
                    const QString one = nocase && std::isalpha(b) ? QStringLiteral("[%1%2]").arg(byteRe(uchar(std::tolower(b))), byteRe(uchar(std::toupper(b))))
                                                                  : byteRe(b);
                    narrow += one;
                    wideForm += one + byteRe(0);
                }
                if (wide && ascii) pattern = QStringLiteral("(?:%1|%2)").arg(narrow, wideForm);
                else pattern = wide ? wideForm : narrow;
            } else if (nocase) {
                options |= QRegularExpression::CaseInsensitiveOption;
            }
            if (fullword) pattern = QStringLiteral("(?<![A-Za-z0-9_])(?:%1)(?![A-Za-z0-9_])").arg(pattern);
            QRegularExpression re(pattern, options);
            if (!re.isValid()) fail(HexYara::tr("%1: %2").arg(id, re.errorString()));
            re.optimize();
            r.strings.push_back({id, re});
        }
    }

    // --- Conditions ---

    NodePtr make(Node::Kind kind) {
        auto n = std::make_unique<Node>();
        n->kind = kind;
        return n;
    }
    NodePtr binary(const QString& op, NodePtr a, NodePtr b) {
        NodePtr n = make(Node::Binary);
        n->op = op;
        n->a = std::move(a);
        n->b = std::move(b);
        return n;
    }

    int stringIndex(const QString& id) {
        for (size_t i = 0; i < rule_->strings.size(); ++i)
            if (rule_->strings[i].id == id) return int(i);
        fail(HexYara::tr("There is no string %1.").arg(id));
    }
    QString stringName() {
        // After $, #, @ or !: the name.
        QString name = QStringLiteral("$");
        if (isWordChar(peek())) {
            const qsizetype start = p_;
            while (!atEnd() && isWordChar(peek())) ++p_;
            name += s_.mid(start, p_ - start);
        }
        return name;
    }

    NodePtr expression() { return orExpr(); }
    NodePtr orExpr() {
        NodePtr n = andExpr();
        while (accept(u"or")) n = binary(QStringLiteral("or"), std::move(n), andExpr());
        return n;
    }
    NodePtr andExpr() {
        NodePtr n = notExpr();
        while (accept(u"and")) n = binary(QStringLiteral("and"), std::move(n), notExpr());
        return n;
    }
    NodePtr notExpr() {
        if (accept(u"not")) {
            NodePtr n = make(Node::Not);
            n->a = notExpr();
            return n;
        }
        return relExpr();
    }
    NodePtr relExpr() {
        NodePtr n = bitOr();
        for (const char* op : {"==", "!=", "<=", ">=", "<", ">"}) {
            if (accept(QString::fromLatin1(op))) return binary(QString::fromLatin1(op), std::move(n), bitOr());
        }
        return n;
    }
    NodePtr bitOr() {
        NodePtr n = bitXor();
        for (;;) {
            skip();
            if (peek() == u'|') {
                ++p_;
                n = binary(QStringLiteral("|"), std::move(n), bitXor());
            } else return n;
        }
    }
    NodePtr bitXor() {
        NodePtr n = bitAnd();
        while (accept(u"^")) n = binary(QStringLiteral("^"), std::move(n), bitAnd());
        return n;
    }
    NodePtr bitAnd() {
        NodePtr n = shift();
        for (;;) {
            skip();
            if (peek() == u'&') {
                ++p_;
                n = binary(QStringLiteral("&"), std::move(n), shift());
            } else return n;
        }
    }
    NodePtr shift() {
        NodePtr n = additive();
        for (;;) {
            if (accept(u"<<")) n = binary(QStringLiteral("<<"), std::move(n), additive());
            else if (accept(u">>")) n = binary(QStringLiteral(">>"), std::move(n), additive());
            else return n;
        }
    }
    NodePtr additive() {
        NodePtr n = multiplicative();
        for (;;) {
            skip();
            if (peek() == u'+') {
                ++p_;
                n = binary(QStringLiteral("+"), std::move(n), multiplicative());
            } else if (peek() == u'-' && peek(1) != u'-') {
                ++p_;
                n = binary(QStringLiteral("-"), std::move(n), multiplicative());
            } else return n;
        }
    }
    NodePtr multiplicative() {
        NodePtr n = unary();
        for (;;) {
            skip();
            const QChar c = peek();
            if (c == u'*' || c == u'\\' || c == u'%') {
                ++p_;
                n = binary(QString(c), std::move(n), unary());
            } else return n;
        }
    }
    NodePtr unary() {
        skip();
        if (peek() == u'-') {
            ++p_;
            NodePtr n = make(Node::Neg);
            n->a = unary();
            return n;
        }
        if (peek() == u'~') {
            ++p_;
            NodePtr n = make(Node::BitNot);
            n->a = unary();
            return n;
        }
        return primary();
    }

    qint64 number() {
        skip();
        bool negative = false;
        if (peek() == u'-') {
            negative = true;
            ++p_;
        }
        const qsizetype start = p_;
        while (!atEnd() && (peek().isLetterOrNumber())) ++p_;
        QString text = s_.mid(start, p_ - start);
        qint64 scale = 1;
        if (text.endsWith(QLatin1String("KB"))) scale = 1024, text.chop(2);
        else if (text.endsWith(QLatin1String("MB"))) scale = 1024 * 1024, text.chop(2);
        bool ok = false;
        const qint64 v = text.startsWith(QLatin1String("0x"), Qt::CaseInsensitive) ? text.mid(2).toLongLong(&ok, 16)
                         : text.startsWith(QLatin1String("0o")) ? text.mid(2).toLongLong(&ok, 8)
                                                                : text.toLongLong(&ok, 10);
        if (!ok) fail(HexYara::tr("Not a number: “%1”.").arg(s_.mid(start, p_ - start)));
        return (negative ? -v : v) * scale;
    }

    // ($a, $b*) or them: the strings' indices.
    std::vector<int> stringSet() {
        std::vector<int> set;
        if (accept(u"them")) {
            for (size_t i = 0; i < rule_->strings.size(); ++i) set.push_back(int(i));
            if (set.empty()) fail(HexYara::tr("“them” in a rule without strings."));
            return set;
        }
        expect(u'(');
        for (;;) {
            skip();
            if (peek() != u'$') fail(HexYara::tr("A string ($name) expected."));
            ++p_;
            const QString name = stringName();
            if (peek() == u'*') {
                ++p_;
                bool any = false;
                for (size_t i = 0; i < rule_->strings.size(); ++i)
                    if (rule_->strings[i].id.startsWith(name)) set.push_back(int(i)), any = true;
                if (!any) fail(HexYara::tr("No string starts with %1.").arg(name));
            } else {
                set.push_back(stringIndex(name));
            }
            skip();
            if (peek() == u',') {
                ++p_;
                continue;
            }
            expect(u')');
            return set;
        }
    }

    NodePtr ofExpr(int quantifier, NodePtr count) {
        if (!accept(u"of")) fail(HexYara::tr("“of” expected."));
        NodePtr n = make(Node::Of);
        n->quantifier = quantifier;
        n->a = std::move(count);
        n->set = stringSet();
        return n;
    }

    NodePtr range(NodePtr n) {
        expect(u'(');
        n->b = additive();
        skip();
        if (!(peek() == u'.' && peek(1) == u'.')) fail(HexYara::tr("“..” expected."));
        p_ += 2;
        n->c = additive();
        expect(u')');
        return n;
    }

    NodePtr primary() {
        skip();
        const QChar c = peek();
        if (c == u'(') {
            ++p_;
            NodePtr n = expression();
            expect(u')');
            return n;
        }
        if (c == u'$' || c == u'#' || c == u'@' || c == u'!') {
            ++p_;
            const int index = stringIndex(stringName());
            if (c == u'$') {
                NodePtr n = make(Node::Present);
                n->string = index;
                if (accept(u"at")) {
                    n->kind = Node::At;
                    n->a = additive();
                } else if (accept(u"in")) {
                    n->kind = Node::In;
                    n = range(std::move(n));
                }
                return n;
            }
            if (c == u'#') {
                NodePtr n = make(Node::Count);
                n->string = index;
                if (accept(u"in")) {
                    n->kind = Node::CountIn;
                    n = range(std::move(n));
                }
                return n;
            }
            NodePtr n = make(c == u'@' ? Node::Offset : Node::Length);
            n->string = index;
            skip();
            if (peek() == u'[') {
                ++p_;
                n->a = expression();
                expect(u']');
            }
            return n;
        }
        if (c.isDigit()) {
            NodePtr n = make(Node::Number);
            n->value = number();
            // "2 of them".
            if (peekWord() == QLatin1String("of")) return ofExpr(0, std::move(n));
            return n;
        }
        const QString word = identifier();
        if (word == QLatin1String("true") || word == QLatin1String("false")) {
            NodePtr n = make(Node::Number);
            n->value = word == QLatin1String("true");
            return n;
        }
        if (word == QLatin1String("filesize")) return make(Node::Filesize);
        if (word == QLatin1String("any")) return ofExpr(-1, nullptr);
        if (word == QLatin1String("all")) return ofExpr(-2, nullptr);
        if (word == QLatin1String("none")) return ofExpr(-3, nullptr);
        static const QRegularExpression read(QStringLiteral("^(u?)int(8|16|32)(be)?$"));
        if (const auto m = read.match(word); m.hasMatch()) {
            NodePtr n = make(Node::Read);
            n->isSigned = m.captured(1).isEmpty();
            n->width = m.captured(2).toInt() / 8;
            n->big = !m.captured(3).isEmpty();
            expect(u'(');
            n->a = expression();
            expect(u')');
            return n;
        }
        if (word == QLatin1String("entrypoint") || word == QLatin1String("for") || word == QLatin1String("matches") ||
            word == QLatin1String("contains"))
            fail(HexYara::tr("“%1” is not supported.").arg(word));
        for (size_t i = 0; i < rules_->size(); ++i) {
            if ((*rules_)[i].name == word) {
                NodePtr n = make(Node::RuleRef);
                n->value = qint64(i);
                return n;
            }
        }
        fail(HexYara::tr("Unknown name “%1”.").arg(word));
    }

    const QString& s_;
    qsizetype p_ = 0;
    const std::vector<Rule>* rules_ = nullptr;
    Rule* rule_ = nullptr;
};

// --- Scanning ------------------------------------------------------------------------------

struct Context {
    QByteArrayView data;
    const std::vector<std::vector<std::pair<qint64, qint64>>>* matches;  // per string: offset, length
    const std::vector<bool>* earlier;
};

std::optional<qint64> eval(const Node& n, const Context& c);

bool truth(const Node& n, const Context& c) {
    const std::optional<qint64> v = eval(n, c);
    return v && *v != 0;
}

std::optional<qint64> eval(const Node& n, const Context& c) {
    const auto& m = n.string >= 0 ? (*c.matches)[size_t(n.string)] : (*c.matches).front();
    switch (n.kind) {
    case Node::Number: return n.value;
    case Node::Filesize: return qint64(c.data.size());
    case Node::Present: return !m.empty();
    case Node::At: {
        const auto at = eval(*n.a, c);
        return at && std::any_of(m.begin(), m.end(), [&](const auto& x) { return x.first == *at; });
    }
    case Node::In:
    case Node::CountIn: {
        const auto from = eval(*n.b, c);
        const auto to = eval(*n.c, c);
        if (!from || !to) return std::nullopt;
        const qint64 k = std::count_if(m.begin(), m.end(), [&](const auto& x) { return x.first >= *from && x.first <= *to; });
        return n.kind == Node::In ? qint64(k > 0) : k;
    }
    case Node::Count: return qint64(m.size());
    case Node::Offset:
    case Node::Length: {
        const qint64 i = n.a ? eval(*n.a, c).value_or(0) : 1;  // 1-based
        if (i < 1 || i > qint64(m.size())) return std::nullopt;
        return n.kind == Node::Offset ? m[size_t(i - 1)].first : m[size_t(i - 1)].second;
    }
    case Node::Read: {
        const auto at = eval(*n.a, c);
        if (!at || *at < 0 || *at + n.width > c.data.size()) return std::nullopt;
        quint64 v = 0;
        for (int i = 0; i < n.width; ++i) v = v << 8 | uchar(c.data[*at + (n.big ? i : n.width - 1 - i)]);
        if (n.isSigned) {
            const int bits = 8 * n.width;
            if (v & (quint64(1) << (bits - 1))) return qint64(v) - (qint64(1) << bits);
        }
        return qint64(v);
    }
    case Node::Neg: {
        const auto v = eval(*n.a, c);
        return v ? std::optional<qint64>(-*v) : std::nullopt;
    }
    case Node::BitNot: {
        const auto v = eval(*n.a, c);
        return v ? std::optional<qint64>(~*v) : std::nullopt;
    }
    case Node::Not: return !truth(*n.a, c);
    case Node::RuleRef: return (*c.earlier)[size_t(n.value)];
    case Node::Of: {
        qint64 found = 0;
        for (const int s : n.set) found += !(*c.matches)[size_t(s)].empty();
        const qint64 total = qint64(n.set.size());
        if (n.quantifier == -1) return found > 0;
        if (n.quantifier == -2) return found == total;
        if (n.quantifier == -3) return found == 0;
        const auto want = eval(*n.a, c);
        return want && found >= *want;
    }
    case Node::Binary: {
        if (n.op == QLatin1String("and")) return truth(*n.a, c) && truth(*n.b, c);
        if (n.op == QLatin1String("or")) return truth(*n.a, c) || truth(*n.b, c);
        const auto x = eval(*n.a, c);
        const auto y = eval(*n.b, c);
        if (!x || !y) return n.op.size() == 2 || n.op == QLatin1String("<") || n.op == QLatin1String(">") ? std::optional<qint64>(0) : std::nullopt;
        const qint64 a = *x;
        const qint64 b = *y;
        if (n.op == QLatin1String("==")) return a == b;
        if (n.op == QLatin1String("!=")) return a != b;
        if (n.op == QLatin1String("<")) return a < b;
        if (n.op == QLatin1String("<=")) return a <= b;
        if (n.op == QLatin1String(">")) return a > b;
        if (n.op == QLatin1String(">=")) return a >= b;
        if (n.op == QLatin1String("+")) return a + b;
        if (n.op == QLatin1String("-")) return a - b;
        if (n.op == QLatin1String("*")) return a * b;
        if (n.op == QLatin1String("\\")) return b ? std::optional<qint64>(a / b) : std::nullopt;
        if (n.op == QLatin1String("%")) return b ? std::optional<qint64>(a % b) : std::nullopt;
        if (n.op == QLatin1String("&")) return a & b;
        if (n.op == QLatin1String("|")) return a | b;
        if (n.op == QLatin1String("^")) return a ^ b;
        if (n.op == QLatin1String("<<")) return b >= 0 && b < 64 ? std::optional<qint64>(a << b) : std::optional<qint64>(0);
        if (n.op == QLatin1String(">>")) return b >= 0 && b < 64 ? std::optional<qint64>(a >> b) : std::optional<qint64>(0);
        return std::nullopt;
    }
    }
    return std::nullopt;
}

}  // namespace

struct Rules::Data {
    std::vector<Rule> rules;
};

Rules::Rules() : d_(std::make_unique<Data>()) {}
Rules::~Rules() = default;
Rules::Rules(Rules&&) noexcept = default;
Rules& Rules::operator=(Rules&&) noexcept = default;

std::optional<Rules> Rules::compile(const QString& source, Error* error) {
    Parser parser(source);
    try {
        Rules r;
        r.d_->rules = parser.rules();
        if (r.d_->rules.empty()) {
            if (error) *error = {1, HexYara::tr("There are no rules.")};
            return std::nullopt;
        }
        return r;
    } catch (const ParseError& e) {
        if (error) *error = {parser.lineOf(e.position), e.message};
        return std::nullopt;
    }
}

int Rules::count() const {
    return int(d_->rules.size());
}

std::optional<std::vector<RuleResult>> Rules::scan(QByteArrayView data, const std::function<bool(int)>& progress) const {
    // Each byte as the character of its value, so that \x{HH} in the expressions is that byte.
    const QString subject = QString::fromLatin1(data.data(), data.size());
    std::vector<RuleResult> out;
    std::vector<bool> results;
    int strings = 0;
    for (const Rule& r : d_->rules) strings += int(r.strings.size());
    int done = 0;
    for (const Rule& r : d_->rules) {
        std::vector<std::vector<std::pair<qint64, qint64>>> matches(std::max<size_t>(1, r.strings.size()));
        RuleResult result;
        result.name = r.name;
        result.tags = r.tags;
        result.meta = r.meta;
        for (size_t i = 0; i < r.strings.size(); ++i) {
            if (progress && !progress(strings ? done * 1000 / strings : 0)) return std::nullopt;
            ++done;
            // Every offset where it matches, overlapping ones too.
            qsizetype from = 0;
            while (from <= subject.size() && matches[i].size() < size_t(kMaxMatches)) {
                const QRegularExpressionMatch m = r.strings[i].re.match(subject, from);
                if (!m.hasMatch()) break;
                if (m.capturedLength() > 0) matches[i].emplace_back(m.capturedStart(), m.capturedLength());
                from = m.capturedStart() + 1;
            }
        }
        const Context context{data, &matches, &results};
        result.matched = truth(*r.condition, context);
        for (size_t i = 0; i < r.strings.size(); ++i)
            for (const auto& [offset, length] : matches[i]) result.matches.push_back({r.strings[i].id, offset, length});
        std::sort(result.matches.begin(), result.matches.end(), [](const StringMatch& a, const StringMatch& b) { return a.offset < b.offset; });
        results.push_back(result.matched);
        out.push_back(std::move(result));
    }
    return out;
}

}  // namespace plumacode::yara

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "core/HexPattern.h"

#include <QCoreApplication>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <exception>
#include <map>

#include "core/ByteBuffer.h"

namespace plumacode::hexpat {

namespace {

struct HexPattern {
    Q_DECLARE_TR_FUNCTIONS(HexPattern)
};

constexpr qint64 kMaxFields = 200000;   // fields made in one run
constexpr qint64 kMaxElements = 100000; // elements of one array
constexpr int kMaxDepth = 32;           // structs inside structs
constexpr qint64 kShownElements = 4096; // array elements listed in the tree
constexpr qint64 kMaxString = 1 << 20;  // a NUL-terminated string's search

// --- The template, parsed ------------------------------------------------------------------

struct Expr;
using ExprPtr = std::unique_ptr<Expr>;
struct Expr {
    enum Kind { Number, Float, Here, FileSize, Name, Member, Index, Unary, Binary };
    Kind kind = Number;
    qint64 value = 0;
    double real = 0;
    QString name;
    QString op;
    ExprPtr a, b;
    int line = 0;
};

enum class Base { None, U, S, Float, Double, Char, Bool };

struct TypeDecl;
struct TypeRef {
    Base base = Base::None;
    int size = 0;               // of a built-in type
    const TypeDecl* decl = nullptr;
};

struct Stmt;
using StmtPtr = std::unique_ptr<Stmt>;
struct Stmt {
    enum Kind { Field, Padding, If, Block };
    Kind kind = Field;
    int line = 0;
    // Field
    TypeRef type;
    std::optional<bool> big;    // be/le on the field
    QString name;
    bool array = false;
    ExprPtr count;              // nullptr with array: up to a zero (char only)
    ExprPtr at;                 // @
    // If
    ExprPtr condition;
    std::vector<StmtPtr> then, otherwise;
};

struct TypeDecl {
    enum Kind { Struct, Enum, Bitfield };
    Kind kind = Struct;
    QString name;
    std::vector<StmtPtr> body;                        // struct
    TypeRef underlying;                               // enum
    std::vector<std::pair<qint64, QString>> values;   // enum
    std::vector<std::pair<QString, int>> bits;        // bitfield
};

struct ParseError {
    int line;
    QString message;
};

class Parser {
public:
    explicit Parser(const QString& s) : s_(s) {}

    void parse(std::vector<std::unique_ptr<TypeDecl>>& types, std::vector<StmtPtr>& top, QString& name, QByteArray& magic,
               qint64& magicAt, bool& big) {
        types_ = &types;
        for (;;) {
            skip();
            if (atEnd()) return;
            if (peek() == u'#') {
                pragma(name, magic, magicAt, big);
                continue;
            }
            const QString word = peekWord();
            if (word == QLatin1String("struct") || word == QLatin1String("enum") || word == QLatin1String("bitfield")) {
                typeDecl();
                continue;
            }
            top.push_back(statement());
        }
    }

private:
    [[noreturn]] void fail(const QString& message) { throw ParseError{line(), message}; }
    int line() const { return int(s_.left(p_).count(u'\n')) + 1; }
    bool atEnd() const { return p_ >= s_.size(); }
    QChar peek(qsizetype ahead = 0) const { return p_ + ahead < s_.size() ? s_[p_ + ahead] : QChar(); }
    static bool wordChar(QChar c) { return c.isLetterOrNumber() || c == u'_'; }

    void skip() {
        for (;;) {
            while (!atEnd() && peek().isSpace()) ++p_;
            if (peek() == u'/' && peek(1) == u'/') {
                while (!atEnd() && peek() != u'\n') ++p_;
            } else if (peek() == u'/' && peek(1) == u'*') {
                const qsizetype end = s_.indexOf(QLatin1String("*/"), p_ + 2);
                if (end < 0) fail(HexPattern::tr("A comment is not closed."));
                p_ = end + 2;
            } else {
                return;
            }
        }
    }
    QString peekWord() {
        skip();
        qsizetype e = p_;
        while (e < s_.size() && wordChar(s_[e])) ++e;
        return s_.mid(p_, e - p_);
    }
    QString identifier() {
        const QString w = peekWord();
        if (w.isEmpty() || w.front().isDigit()) fail(HexPattern::tr("A name expected."));
        p_ += w.size();
        return w;
    }
    bool accept(QStringView token) {
        skip();
        if (!QStringView(s_).sliced(p_).startsWith(token)) return false;
        if (wordChar(token.back()) && wordChar(peek(token.size()))) return false;
        p_ += token.size();
        return true;
    }
    void expect(QStringView token) {
        if (!accept(token)) fail(HexPattern::tr("“%1” expected.").arg(token));
    }

    void pragma(QString& name, QByteArray& magic, qint64& magicAt, bool& big) {
        ++p_;  // #
        if (identifier() != QLatin1String("pragma")) fail(HexPattern::tr("Only #pragma is known."));
        const QString what = identifier();
        // The rest of the line.
        const qsizetype end = s_.indexOf(u'\n', p_);
        QString rest = s_.mid(p_, (end < 0 ? s_.size() : end) - p_);
        if (const qsizetype comment = rest.indexOf(QLatin1String("//")); comment >= 0) rest.truncate(comment);
        rest = rest.trimmed();
        p_ = end < 0 ? s_.size() : end;
        if (what == QLatin1String("name")) {
            name = rest.startsWith(u'"') && rest.endsWith(u'"') && rest.size() >= 2 ? rest.mid(1, rest.size() - 2) : rest;
        } else if (what == QLatin1String("endian")) {
            if (rest == QLatin1String("big")) big = true;
            else if (rest == QLatin1String("little")) big = false;
            else fail(HexPattern::tr("#pragma endian is big or little."));
        } else if (what == QLatin1String("magic")) {
            const qsizetype at = rest.indexOf(u'@');
            const QString digits = (at < 0 ? rest : rest.left(at)).remove(u' ');
            magic = QByteArray::fromHex(digits.toLatin1());
            bool ok = true;
            magicAt = at < 0 ? 0 : rest.mid(at + 1).trimmed().toLongLong(&ok, 0);
            if (magic.isEmpty() || magic.size() * 2 != digits.size() || !ok) fail(HexPattern::tr("#pragma magic is hex bytes, and @ an offset."));
        } else {
            fail(HexPattern::tr("Unknown #pragma “%1”.").arg(what));
        }
    }

    const TypeDecl* findType(const QString& name) const {
        for (const auto& t : *types_)
            if (t->name == name) return t.get();
        return nullptr;
    }

    std::optional<TypeRef> builtin(const QString& w) const {
        static const std::map<QString, TypeRef> types{
            {QStringLiteral("u8"), {Base::U, 1}},     {QStringLiteral("u16"), {Base::U, 2}},  {QStringLiteral("u24"), {Base::U, 3}},
            {QStringLiteral("u32"), {Base::U, 4}},    {QStringLiteral("u64"), {Base::U, 8}},  {QStringLiteral("s8"), {Base::S, 1}},
            {QStringLiteral("s16"), {Base::S, 2}},    {QStringLiteral("s32"), {Base::S, 4}},  {QStringLiteral("s64"), {Base::S, 8}},
            {QStringLiteral("float"), {Base::Float, 4}}, {QStringLiteral("double"), {Base::Double, 8}},
            {QStringLiteral("char"), {Base::Char, 1}}, {QStringLiteral("bool"), {Base::Bool, 1}}};
        const auto it = types.find(w);
        if (it == types.end()) return std::nullopt;
        return it->second;
    }

    TypeRef type() {
        const QString w = identifier();
        if (const auto b = builtin(w)) return *b;
        if (const TypeDecl* d = findType(w)) return {Base::None, 0, d};
        fail(HexPattern::tr("Unknown type “%1” (types are declared before they are used).").arg(w));
    }

    // Declared as soon as it is named, so that a struct can hold its own kind (a tree).
    void typeDecl() {
        const QString kind = identifier();
        const QString name = identifier();
        if (findType(name) || builtin(name)) fail(HexPattern::tr("Type “%1” is declared twice.").arg(name));
        types_->push_back(std::make_unique<TypeDecl>());
        TypeDecl* t = types_->back().get();
        t->name = name;
        if (kind == QLatin1String("struct")) {
            t->kind = TypeDecl::Struct;
            expect(u"{");
            while (!accept(u"}")) {
                if (atEnd()) fail(HexPattern::tr("“}” expected."));
                t->body.push_back(statement());
            }
        } else if (kind == QLatin1String("enum")) {
            t->kind = TypeDecl::Enum;
            t->underlying = {Base::U, 4};
            if (accept(u":")) {
                t->underlying = type();
                if (t->underlying.base != Base::U && t->underlying.base != Base::S) fail(HexPattern::tr("An enum is of an integer type."));
            }
            expect(u"{");
            qint64 next = 0;
            while (!accept(u"}")) {
                const QString name = identifier();
                if (accept(u"=")) next = constant();
                t->values.emplace_back(next++, name);
                if (!accept(u",")) {
                    expect(u"}");
                    break;
                }
            }
        } else {
            t->kind = TypeDecl::Bitfield;
            expect(u"{");
            int total = 0;
            while (!accept(u"}")) {
                const QString name = identifier();
                expect(u":");
                const qint64 bits = constant();
                if (bits < 1 || bits > 64) fail(HexPattern::tr("A bit field has 1 to 64 bits."));
                total += int(bits);
                t->bits.emplace_back(name, int(bits));
                expect(u";");
            }
            if (total == 0 || total > 64) fail(HexPattern::tr("A bitfield has 1 to 64 bits in all."));
        }
        accept(u";");
    }

    qint64 constant() {
        ExprPtr e = expression();
        if (e->kind == Expr::Number) return e->value;
        if (e->kind == Expr::Unary && e->op == QLatin1String("-") && e->a->kind == Expr::Number) return -e->a->value;
        fail(HexPattern::tr("A number expected."));
    }

    std::vector<StmtPtr> block() {
        std::vector<StmtPtr> out;
        if (accept(u"{")) {
            while (!accept(u"}")) {
                if (atEnd()) fail(HexPattern::tr("“}” expected."));
                out.push_back(statement());
            }
        } else {
            out.push_back(statement());
        }
        return out;
    }

    StmtPtr statement() {
        auto st = std::make_unique<Stmt>();
        st->line = line();
        const QString word = peekWord();
        if (word == QLatin1String("if")) {
            p_ += 2;
            st->kind = Stmt::If;
            expect(u"(");
            st->condition = expression();
            expect(u")");
            st->then = block();
            if (accept(u"else")) st->otherwise = block();
            return st;
        }
        if (word == QLatin1String("padding")) {
            p_ += word.size();
            st->kind = Stmt::Padding;
            expect(u"[");
            st->count = expression();
            expect(u"]");
            expect(u";");
            return st;
        }
        if (word == QLatin1String("be") || word == QLatin1String("le")) {
            p_ += 2;
            st->big = word == QLatin1String("be");
        }
        st->type = type();
        st->name = identifier();
        if (accept(u"[")) {
            st->array = true;
            skip();
            if (peek() != u']') st->count = expression();
            expect(u"]");
            if (!st->count && st->type.base != Base::Char) fail(HexPattern::tr("Only char arrays may end at a zero byte ([])."));
        }
        if (accept(u"@")) st->at = expression();
        expect(u";");
        return st;
    }

    // --- Expressions, by precedence ---

    ExprPtr make(Expr::Kind kind) {
        auto e = std::make_unique<Expr>();
        e->kind = kind;
        e->line = line();
        return e;
    }
    ExprPtr binary(const QString& op, ExprPtr a, ExprPtr b) {
        ExprPtr e = make(Expr::Binary);
        e->op = op;
        e->a = std::move(a);
        e->b = std::move(b);
        return e;
    }
    using Level = ExprPtr (Parser::*)();
    ExprPtr level(Level next, std::initializer_list<const char*> ops) {
        ExprPtr e = (this->*next)();
        for (;;) {
            bool found = false;
            for (const char* op : ops) {
                const QString o = QString::fromLatin1(op);
                // "&" is not "&&", "<" is not "<<" or "<=", "|" is not "||".
                skip();
                if (!QStringView(s_).sliced(p_).startsWith(o)) continue;
                const QChar after = peek(o.size());
                if ((o == QLatin1String("&") && after == u'&') || (o == QLatin1String("|") && after == u'|') ||
                    (o == QLatin1String("<") && (after == u'<' || after == u'=')) || (o == QLatin1String(">") && (after == u'>' || after == u'=')))
                    continue;
                p_ += o.size();
                e = binary(o, std::move(e), (this->*next)());
                found = true;
                break;
            }
            if (!found) return e;
        }
    }
    ExprPtr expression() { return level(&Parser::andExpr, {"||"}); }
    ExprPtr andExpr() { return level(&Parser::bitOr, {"&&"}); }
    ExprPtr bitOr() { return level(&Parser::bitXor, {"|"}); }
    ExprPtr bitXor() { return level(&Parser::bitAnd, {"^"}); }
    ExprPtr bitAnd() { return level(&Parser::equality, {"&"}); }
    ExprPtr equality() { return level(&Parser::relational, {"==", "!="}); }
    ExprPtr relational() { return level(&Parser::shift, {"<=", ">=", "<", ">"}); }
    ExprPtr shift() { return level(&Parser::additive, {"<<", ">>"}); }
    ExprPtr additive() { return level(&Parser::multiplicative, {"+", "-"}); }
    ExprPtr multiplicative() { return level(&Parser::unary, {"*", "/", "%"}); }
    ExprPtr unary() {
        skip();
        const QChar c = peek();
        if (c == u'-' || c == u'!' || c == u'~') {
            ++p_;
            ExprPtr e = make(Expr::Unary);
            e->op = QString(c);
            e->a = unary();
            return e;
        }
        return postfix();
    }
    ExprPtr postfix() {
        ExprPtr e = primary();
        for (;;) {
            skip();
            if (peek() == u'.' && wordChar(peek(1))) {
                ++p_;
                ExprPtr m = make(Expr::Member);
                m->a = std::move(e);
                m->name = identifier();
                e = std::move(m);
            } else if (peek() == u'[') {
                ++p_;
                ExprPtr i = make(Expr::Index);
                i->a = std::move(e);
                i->b = expression();
                expect(u"]");
                e = std::move(i);
            } else {
                return e;
            }
        }
    }
    ExprPtr primary() {
        skip();
        const QChar c = peek();
        if (c == u'(') {
            ++p_;
            ExprPtr e = expression();
            expect(u")");
            return e;
        }
        if (c == u'$') {
            ++p_;
            return make(Expr::Here);
        }
        if (c == u'\'') {
            if (peek(2) != u'\'') fail(HexPattern::tr("A character is one between quotes: 'A'."));
            ExprPtr e = make(Expr::Number);
            e->value = peek(1).unicode();
            p_ += 3;
            return e;
        }
        if (c.isDigit()) {
            const qsizetype start = p_;
            while (!atEnd() && (wordChar(peek()) || peek() == u'.')) ++p_;
            const QString text = s_.mid(start, p_ - start);
            bool ok = false;
            ExprPtr e = make(Expr::Number);
            if (text.startsWith(QLatin1String("0x"), Qt::CaseInsensitive)) e->value = text.mid(2).toLongLong(&ok, 16);
            else if (text.startsWith(QLatin1String("0b"), Qt::CaseInsensitive)) e->value = text.mid(2).toLongLong(&ok, 2);
            else if (text.contains(u'.')) {
                e->kind = Expr::Float;
                e->real = text.toDouble(&ok);
            } else e->value = text.toLongLong(&ok, 10);
            if (!ok) fail(HexPattern::tr("Not a number: “%1”.").arg(text));
            return e;
        }
        const QString w = identifier();
        if (w == QLatin1String("filesize")) return make(Expr::FileSize);
        if (w == QLatin1String("true") || w == QLatin1String("false")) {
            ExprPtr e = make(Expr::Number);
            e->value = w == QLatin1String("true");
            return e;
        }
        ExprPtr e = make(Expr::Name);
        e->name = w;
        // An enum's value by its type: Kind::Text.
        if (accept(u"::")) {
            const TypeDecl* t = findType(w);
            const QString member = identifier();
            if (!t || t->kind != TypeDecl::Enum) fail(HexPattern::tr("“%1” is not an enum.").arg(w));
            for (const auto& [value, name] : t->values)
                if (name == member) {
                    ExprPtr n = make(Expr::Number);
                    n->value = value;
                    return n;
                }
            fail(HexPattern::tr("“%1” has no “%2”.").arg(w, member));
        }
        return e;
    }

    const QString& s_;
    qsizetype p_ = 0;
    std::vector<std::unique_ptr<TypeDecl>>* types_ = nullptr;
};

// --- Running -------------------------------------------------------------------------------

struct Stop {
    int line;
    QString message;
};

// What a field read gave, for the expressions after it.
struct Value {
    qint64 integer = 0;
    double real = 0;
    bool isReal = false;
    std::map<QString, std::shared_ptr<Value>> members;  // a struct's
    std::vector<std::shared_ptr<Value>> elements;       // an array's
    qint64 offset = 0;
    qint64 size = 0;
};
using ValuePtr = std::shared_ptr<Value>;

Value num(qint64 v = 0) {
    Value r;
    r.integer = v;
    return r;
}

struct Scope {
    std::map<QString, ValuePtr> names;
    const Scope* parent = nullptr;
    ValuePtr find(const QString& name) const {
        for (const Scope* s = this; s; s = s->parent) {
            const auto it = s->names.find(name);
            if (it != s->names.end()) return it->second;
        }
        return nullptr;
    }
};

// When a Stop goes through a struct or an array, what it read so far, marked as a problem. A
// destructor rather than catch and rethrow at every level: with MSVC each catch block runs on
// top of the stack that threw, so rethrowing through deep nesting used the stack up.
struct Unwinding {
    templates::Field& field;
    qint64 start;
    const qint64& end;
    int exceptions = std::uncaught_exceptions();
    Unwinding(templates::Field& f, qint64 s, const qint64& e) : field(f), start(s), end(e) {}
    ~Unwinding() {
        if (std::uncaught_exceptions() <= exceptions) return;
        field.length = std::max<qint64>(0, end - start);
        field.problem = true;
    }
};

class Runner {
public:
    Runner(const ByteBuffer& buffer, bool big) : buffer_(buffer), big_(big) {}

    void run(const std::vector<StmtPtr>& top, templates::Field& root) {
        Scope scope;
        qint64 cursor = 0;
        block(top, scope, cursor, root, 0);
    }

private:
    [[noreturn]] void stop(int line, const QString& message) { throw Stop{line, message}; }

    double asReal(const Value& v) const { return v.isReal ? v.real : double(v.integer); }

    Value eval(const Expr& e, const Scope& scope, qint64 cursor) {
        switch (e.kind) {
        case Expr::Number: return num(e.value);
        case Expr::Float: {
            Value v;
            v.real = e.real;
            v.isReal = true;
            return v;
        }
        case Expr::Here: return num(cursor);
        case Expr::FileSize: return num(buffer_.size());
        case Expr::Name: {
            const ValuePtr v = scope.find(e.name);
            if (!v) stop(e.line, HexPattern::tr("“%1” has not been read (yet).").arg(e.name));
            return *v;
        }
        case Expr::Member: {
            const Value base = eval(*e.a, scope, cursor);
            const auto it = base.members.find(e.name);
            if (it == base.members.end()) stop(e.line, HexPattern::tr("There is no “%1” in it.").arg(e.name));
            return *it->second;
        }
        case Expr::Index: {
            const Value base = eval(*e.a, scope, cursor);
            const qint64 i = eval(*e.b, scope, cursor).integer;
            if (i < 0 || i >= qint64(base.elements.size())) stop(e.line, HexPattern::tr("Index %1 is outside the array.").arg(i));
            return *base.elements[size_t(i)];
        }
        case Expr::Unary: {
            Value v = eval(*e.a, scope, cursor);
            if (e.op == QLatin1String("-")) {
                if (v.isReal) v.real = -v.real;
                else v.integer = -v.integer;
            } else if (e.op == QLatin1String("!")) {
                v = num(qint64(v.isReal ? v.real == 0 : v.integer == 0));
            } else {
                v = num(~v.integer);
            }
            return v;
        }
        case Expr::Binary: {
            const QString& op = e.op;
            if (op == QLatin1String("&&")) return num(qint64(truth(*e.a, scope, cursor) && truth(*e.b, scope, cursor)));
            if (op == QLatin1String("||")) return num(qint64(truth(*e.a, scope, cursor) || truth(*e.b, scope, cursor)));
            const Value x = eval(*e.a, scope, cursor);
            const Value y = eval(*e.b, scope, cursor);
            if (x.isReal || y.isReal) {
                const double a = asReal(x), b = asReal(y);
                Value r;
                r.isReal = true;
                if (op == QLatin1String("+")) r.real = a + b;
                else if (op == QLatin1String("-")) r.real = a - b;
                else if (op == QLatin1String("*")) r.real = a * b;
                else if (op == QLatin1String("/")) r.real = a / b;
                else if (op == QLatin1String("==")) return num(a == b);
                else if (op == QLatin1String("!=")) return num(a != b);
                else if (op == QLatin1String("<")) return num(a < b);
                else if (op == QLatin1String("<=")) return num(a <= b);
                else if (op == QLatin1String(">")) return num(a > b);
                else if (op == QLatin1String(">=")) return num(a >= b);
                else stop(e.line, HexPattern::tr("“%1” needs integers.").arg(op));
                return r;
            }
            const qint64 a = x.integer, b = y.integer;
            if (op == QLatin1String("+")) return num(qint64(quint64(a) + quint64(b)));
            if (op == QLatin1String("-")) return num(qint64(quint64(a) - quint64(b)));
            if (op == QLatin1String("*")) return num(qint64(quint64(a) * quint64(b)));
            if (op == QLatin1String("/") || op == QLatin1String("%")) {
                if (b == 0) stop(e.line, HexPattern::tr("Division by zero."));
                if (a == std::numeric_limits<qint64>::min() && b == -1) return num(op == QLatin1String("/") ? a : 0);
                return num(op == QLatin1String("/") ? a / b : a % b);
            }
            if (op == QLatin1String("<<")) return num(b >= 0 && b < 64 ? qint64(quint64(a) << b) : 0);
            if (op == QLatin1String(">>")) return num(b >= 0 && b < 64 ? a >> b : 0);
            if (op == QLatin1String("&")) return num(a & b);
            if (op == QLatin1String("|")) return num(a | b);
            if (op == QLatin1String("^")) return num(a ^ b);
            if (op == QLatin1String("==")) return num(a == b);
            if (op == QLatin1String("!=")) return num(a != b);
            if (op == QLatin1String("<")) return num(a < b);
            if (op == QLatin1String("<=")) return num(a <= b);
            if (op == QLatin1String(">")) return num(a > b);
            if (op == QLatin1String(">=")) return num(a >= b);
            stop(e.line, HexPattern::tr("Unknown operator “%1”.").arg(op));
        }
        }
        return {};
    }
    bool truth(const Expr& e, const Scope& scope, qint64 cursor) {
        const Value v = eval(e, scope, cursor);
        return v.isReal ? v.real != 0 : v.integer != 0;
    }

    void count() {
        if (++fields_ > kMaxFields) stop(0, HexPattern::tr("More than %1 fields: stopped.").arg(kMaxFields));
    }

    // The integer of `size` bytes at `offset`; stops at the file's end.
    quint64 readInt(qint64 offset, int size, bool big, int line, const QString& name) {
        if (offset < 0 || offset + size > buffer_.size()) stop(line, HexPattern::tr("“%1” is beyond the end of the file.").arg(name));
        const QByteArray b = buffer_.read(offset, size);
        quint64 v = 0;
        for (int i = 0; i < size; ++i) v = v << 8 | uchar(b[big ? i : size - 1 - i]);
        return v;
    }

    static qint64 typeSize(const TypeRef& t) {
        if (t.decl && t.decl->kind == TypeDecl::Enum) return t.decl->underlying.size;
        if (t.decl && t.decl->kind == TypeDecl::Bitfield) {
            int bits = 0;
            for (const auto& b : t.decl->bits) bits += b.second;
            return (bits + 7) / 8;
        }
        return t.size;
    }

    // One value of `type` at `offset` into `out`; how many bytes it took.
    qint64 read(const TypeRef& type, std::optional<bool> fieldBig, qint64 offset, const QString& name, int line, int depth,
                const Scope& scope, templates::Field& out, ValuePtr& value) {
        count();
        const bool big = fieldBig.value_or(big_);
        value = std::make_shared<Value>();
        value->offset = offset;
        out.name = name;
        out.offset = offset;
        if (!type.decl || type.decl->kind != TypeDecl::Struct) {
            const qint64 size = typeSize(type);
            const quint64 raw = readInt(offset, int(size), big, line, name);
            out.length = size;
            value->size = size;
            value->integer = qint64(raw);
            if (type.decl && type.decl->kind == TypeDecl::Enum) {
                if (type.decl->underlying.base == Base::S && size < 8 && (raw >> (8 * size - 1)) & 1) value->integer -= qint64(1) << (8 * size);
                out.value = QString::number(value->integer);
                for (const auto& [v, n] : type.decl->values)
                    if (v == value->integer) out.value = QStringLiteral("%1 (%2)").arg(n).arg(value->integer);
            } else if (type.decl) {  // bitfield: the low bits first
                out.value = QStringLiteral("0x") + QString::number(raw, 16).toUpper();
                int shift = 0;
                for (const auto& [bitName, bits] : type.decl->bits) {
                    const quint64 v = (raw >> shift) & (bits == 64 ? ~quint64(0) : (quint64(1) << bits) - 1);
                    shift += bits;
                    out.children.push_back(templates::Field{bitName, QString::number(v), offset, size, {}, false});
                    auto member = std::make_shared<Value>();
                    member->integer = qint64(v);
                    value->members[bitName] = member;
                }
            } else {
                switch (type.base) {
                case Base::U: out.value = QString::number(raw); break;
                case Base::S: {
                    qint64 v = qint64(raw);
                    if (size < 8 && (raw >> (8 * size - 1)) & 1) v -= qint64(1) << (8 * size);
                    value->integer = v;
                    out.value = QString::number(v);
                    break;
                }
                case Base::Float:
                case Base::Double: {
                    double d = 0;
                    if (size == 4) {
                        const quint32 r32 = quint32(raw);
                        float f = 0;
                        std::memcpy(&f, &r32, 4);
                        d = f;
                    } else {
                        std::memcpy(&d, &raw, 8);
                    }
                    value->isReal = true;
                    value->real = d;
                    out.value = QString::number(d, 'g', size == 4 ? 7 : 15);
                    break;
                }
                case Base::Char:
                    out.value = raw >= 0x20 && raw < 0x7F ? QStringLiteral("'%1'").arg(QChar(char16_t(raw))) : QStringLiteral("0x%1").arg(raw, 2, 16, QLatin1Char('0'));
                    break;
                case Base::Bool: out.value = raw ? QStringLiteral("true") : QStringLiteral("false"); break;
                case Base::None: break;
                }
            }
            return size;
        }
        if (depth >= kMaxDepth) stop(line, HexPattern::tr("Structs nested more than %1 deep.").arg(kMaxDepth));
        Scope inner;
        inner.parent = &scope;
        qint64 cursor = offset;
        {
            const Unwinding mark(out, offset, cursor);
            block(type.decl->body, inner, cursor, out, depth + 1);
        }
        out.length = cursor - offset;
        value->size = out.length;
        value->members = inner.names;
        return out.length;
    }

    void block(const std::vector<StmtPtr>& stmts, Scope& scope, qint64& cursor, templates::Field& parent, int depth) {
        for (const StmtPtr& st : stmts) {
            switch (st->kind) {
            case Stmt::Block: block(st->then, scope, cursor, parent, depth); break;
            case Stmt::If:
                if (truth(*st->condition, scope, cursor)) block(st->then, scope, cursor, parent, depth);
                else block(st->otherwise, scope, cursor, parent, depth);
                break;
            case Stmt::Padding: {
                const qint64 n = eval(*st->count, scope, cursor).integer;
                if (n < 0 || cursor + n > buffer_.size()) stop(st->line, HexPattern::tr("The padding goes beyond the end of the file."));
                count();
                parent.children.push_back(templates::Field{QStringLiteral("padding"), QStringLiteral("%1 bytes").arg(n), cursor, n, {}, false});
                cursor += n;
                break;
            }
            case Stmt::Field: field(*st, scope, cursor, parent, depth); break;
            }
        }
    }

    void field(const Stmt& st, Scope& scope, qint64& cursor, templates::Field& parent, int depth) {
        const bool placed = bool(st.at);
        qint64 at = cursor;
        if (placed) at = eval(*st.at, scope, cursor).integer;
        if (at < 0 || at > buffer_.size()) stop(st.line, HexPattern::tr("“%1” is placed outside the file.").arg(st.name));
        parent.children.push_back(templates::Field{});
        templates::Field& out = parent.children.back();
        ValuePtr value;
        qint64 used = 0;
        if (!st.array) {
            used = read(st.type, st.big, at, st.name, st.line, depth, scope, out, value);
        } else if (!st.count) {
            // char name[]: up to a zero byte.
            count();
            const std::optional<qint64> nul = buffer_.find(QByteArrayView("\0", 1), at);
            if (!nul || *nul - at > kMaxString) stop(st.line, HexPattern::tr("No zero byte ends “%1”.").arg(st.name));
            used = *nul - at + 1;
            out = templates::Field{st.name, QStringLiteral("\"%1\"").arg(QString::fromLatin1(buffer_.read(at, std::min<qint64>(used - 1, 200)))), at, used, {}, false};
            value = std::make_shared<Value>();
            value->offset = at;
            value->size = used;
        } else {
            const Value n = eval(*st.count, scope, cursor);
            if (n.integer < 0) stop(st.line, HexPattern::tr("“%1” has %2 elements.").arg(st.name).arg(n.integer));
            if (n.integer > kMaxElements) stop(st.line, HexPattern::tr("“%1” has %2 elements; at most %3.").arg(st.name).arg(n.integer).arg(kMaxElements));
            value = std::make_shared<Value>();
            value->offset = at;
            out.name = st.name;
            out.offset = at;
            const qint64 element = st.type.decl && st.type.decl->kind == TypeDecl::Struct ? -1 : typeSize(st.type);
            if (element > 0) {
                // A fixed size: one field, its elements listed when few.
                used = element * n.integer;
                count();
                if (at + used > buffer_.size()) stop(st.line, HexPattern::tr("“%1” is beyond the end of the file.").arg(st.name));
                out.length = used;
                if (st.type.base == Base::Char && !st.type.decl) {
                    QByteArray text = buffer_.read(at, std::min<qint64>(used, 200));
                    if (const qsizetype z = text.indexOf('\0'); z >= 0) text.truncate(z);
                    out.value = QStringLiteral("\"%1\"").arg(QString::fromLatin1(text));
                } else {
                    out.value = QStringLiteral("%1 × %2").arg(n.integer).arg(element);
                }
                // Values for expressions (integers only), and the elements as fields when few.
                for (qint64 i = 0; i < n.integer; ++i) {
                    templates::Field child;
                    ValuePtr v;
                    if (i < 64 || st.type.decl) {
                        if (st.type.base == Base::Char && !st.type.decl) {
                            auto c = std::make_shared<Value>();
                            c->integer = qint64(uchar(buffer_.read(at + i, 1).at(0)));
                            value->elements.push_back(c);
                            continue;
                        }
                        read(st.type, st.big, at + i * element, QStringLiteral("[%1]").arg(i), st.line, depth, scope, child, v);
                        // Few plain values are listed one by one; enums and bitfields up to kShownElements.
                        if (n.integer <= (st.type.decl ? kShownElements : 64)) out.children.push_back(std::move(child));
                        value->elements.push_back(v);
                    } else {
                        v = std::make_shared<Value>();
                        v->integer = qint64(readInt(at + i * element, int(element), st.big.value_or(big_), st.line, st.name));
                        value->elements.push_back(v);
                    }
                }
            } else {
                qint64 p = at;
                out.value = QStringLiteral("%1 elements").arg(n.integer);
                const Unwinding mark(out, at, p);
                for (qint64 i = 0; i < n.integer; ++i) {
                    out.children.push_back(templates::Field{});
                    ValuePtr v;
                    p += read(st.type, st.big, p, QStringLiteral("[%1]").arg(i), st.line, depth, scope, out.children.back(), v);
                    value->elements.push_back(v);
                }
                used = p - at;
                out.length = used;
            }
            value->size = used;
        }
        scope.names[st.name] = value;
        // Inside a struct, a field placed elsewhere (@) is a pointer: reading goes on after the
        // one before. At the top, @ says where reading goes on from.
        if (!placed || depth == 0) cursor = at + used;
    }

    const ByteBuffer& buffer_;
    bool big_;
    qint64 fields_ = 0;
};

}  // namespace

struct Template::Data {
    std::vector<std::unique_ptr<TypeDecl>> types;
    std::vector<StmtPtr> top;
    QString name;
    QByteArray magic;
    qint64 magicAt = 0;
    bool big = false;
};

Template::Template() : d_(std::make_unique<Data>()) {}
Template::~Template() = default;
Template::Template(Template&&) noexcept = default;
Template& Template::operator=(Template&&) noexcept = default;

std::optional<Template> Template::compile(const QString& source, Error* error) {
    Template t;
    try {
        Parser(source).parse(t.d_->types, t.d_->top, t.d_->name, t.d_->magic, t.d_->magicAt, t.d_->big);
    } catch (const ParseError& e) {
        if (error) *error = {e.line, e.message};
        return std::nullopt;
    }
    if (t.d_->top.empty()) {
        if (error) *error = {1, HexPattern::tr("The template places nothing: add a field, as “Header header @ 0;”.")};
        return std::nullopt;
    }
    return t;
}

QString Template::name() const {
    return d_->name;
}

bool Template::matches(const ByteBuffer& buffer) const {
    return !d_->magic.isEmpty() && buffer.read(d_->magicAt, d_->magic.size()) == d_->magic;
}

std::vector<templates::Field> Template::run(const ByteBuffer& buffer, Error* error) const {
    templates::Field root;
    Runner runner(buffer, d_->big);
    try {
        runner.run(d_->top, root);
    } catch (const Stop& s) {
        if (error) *error = {s.line, s.message};
        if (!root.children.empty()) {
            templates::Field& last = root.children.back();
            last.problem = true;
            if (last.value.isEmpty()) last.value = s.message;
        }
    }
    return std::move(root.children);
}

}  // namespace plumacode::hexpat

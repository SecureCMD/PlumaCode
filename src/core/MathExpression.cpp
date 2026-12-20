// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "core/MathExpression.h"

#include <QHash>
#include <QRandomGenerator>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <numbers>
#include <vector>

namespace plumacode::math {

namespace {

constexpr double kNan = std::numeric_limits<double>::quiet_NaN();
constexpr double kInf = std::numeric_limits<double>::infinity();
constexpr double kMaxInt = 9007199254740992.0;  // 2^53: the largest integer a double holds exactly

// The currency signs Notepad3 leaves out of an expression ("$€¢£¥").
bool isCurrency(QChar c)
{
    return c == u'$' || c == u'€' || c == u'¢' || c == u'£' || c == u'¥';
}

bool isIdentStart(QChar c) { return c.isLetter() || c == u'_'; }
bool isIdentChar(QChar c) { return c.isLetterOrNumber() || c == u'_' || c == u'.'; }

// A value and whether the operation that made it is a comparison or a logical one.
struct Value {
    double v = 0;
    bool logical = false;
};

struct Fail {
    qsizetype at;  // 0-based
};

// --- Built-in functions -----------------------------------------------------------------------

bool isInteger(double x) { return std::isfinite(x) && x == std::floor(x); }

double factorial(double n)
{
    if (std::isnan(n) || n < 0) return kNan;
    n = std::floor(n);
    if (n > 170) return kInf;
    double r = 1;
    for (int i = 2; i <= int(n); ++i) r *= i;
    return r;
}

double combinations(double n, double r)
{
    if (!std::isfinite(n) || !std::isfinite(r)) return kNan;
    n = std::floor(n);
    r = std::floor(r);
    if (n < 0 || r < 0 || n < r) return kNan;
    if (r > n - r) r = n - r;
    double result = 1;
    // Each factor is at least 2 (r <= n - r), so a large r reaches ∞ in a thousand steps.
    for (double i = 1; i <= r && std::isfinite(result); ++i) result *= (n - r + i) / i;
    return std::round(result);
}

double roundTo(double x, double digits)
{
    if (!std::isfinite(x) || std::isnan(digits)) return x;
    const double p = std::pow(10.0, std::trunc(digits));
    return std::round(x * p) / p;
}

// Excel's EVEN and ODD: away from zero to the next even (odd) integer.
double toEven(double x)
{
    if (!std::isfinite(x)) return x;
    const double up = std::ceil(std::fabs(x));
    const double even = std::fmod(up, 2) == 0 ? up : up + 1;
    return x < 0 ? -even : even;
}

double toOdd(double x)
{
    if (!std::isfinite(x)) return x;
    const double up = std::ceil(std::fabs(x));
    const double odd = std::fmod(up, 2) == 1 ? up : up + 1;
    return x < 0 ? -odd : odd;
}

// Bit operations work on non-negative integers that a double holds exactly.
bool bitOperand(double x) { return isInteger(x) && x >= 0 && x <= kMaxInt; }

double shiftLeft(double x, double n)
{
    if (!bitOperand(x) || !isInteger(n)) return kNan;
    if (n < 0) return std::floor(x / std::pow(2.0, -n));
    const double r = x * std::pow(2.0, n);
    return r <= kMaxInt ? r : kNan;
}

double rotate(double x, double n, int bits, bool left)
{
    if (!bitOperand(x) || !isInteger(n)) return kNan;
    const std::uint64_t mask = bits == 64 ? ~0ULL : ((1ULL << bits) - 1);
    std::uint64_t v = std::uint64_t(x);
    if (v > mask) return kNan;
    int k = int(std::fmod(std::fmod(n, bits) + bits, bits));
    if (!left) k = (bits - k) % bits;
    if (k) v = ((v << k) | (v >> (bits - k))) & mask;
    return double(v);
}

double bitNot(double x, int bits)
{
    if (!bitOperand(x)) return kNan;
    const std::uint64_t mask = (1ULL << bits) - 1;
    const std::uint64_t v = std::uint64_t(x);
    if (v > mask) return kNan;
    return double(~v & mask);
}

double bitwise(double a, double b, char op)
{
    if (!bitOperand(a) || !bitOperand(b)) return kNan;
    const std::uint64_t x = std::uint64_t(a), y = std::uint64_t(b);
    return double(op == '&' ? (x & y) : op == '|' ? (x | y) : (x ^ y));
}

// Excel's time value of money, with its signs: money paid is negative.
double fv(double rate, double nper, double pmt, double pv, double type)
{
    if (rate == 0) return -(pv + pmt * nper);
    const double g = std::pow(1 + rate, nper);
    return -(pv * g + pmt * (1 + rate * type) * (g - 1) / rate);
}

double pv(double rate, double nper, double pmt, double fvalue, double type)
{
    if (rate == 0) return -(fvalue + pmt * nper);
    const double g = std::pow(1 + rate, nper);
    return -(fvalue + pmt * (1 + rate * type) * (g - 1) / rate) / g;
}

double pmt(double rate, double nper, double pvalue, double fvalue, double type)
{
    if (rate == 0) return -(pvalue + fvalue) / nper;
    const double g = std::pow(1 + rate, nper);
    return -(rate * (fvalue + pvalue * g)) / ((1 + rate * type) * (g - 1));
}

double nper(double rate, double pmtv, double pvalue, double fvalue, double type)
{
    if (rate == 0) return -(pvalue + fvalue) / pmtv;
    const double z = pmtv * (1 + rate * type) / rate;
    return std::log((z - fvalue) / (z + pvalue)) / std::log(1 + rate);
}

double ipmt(double rate, double per, double nperv, double pvalue, double fvalue, double type)
{
    if (per < 1 || per > nperv) return kNan;
    if (type != 0 && per == 1) return 0;
    const double payment = pmt(rate, nperv, pvalue, fvalue, type);
    double interest = fv(rate, per - 1, payment, pvalue, type) * rate;
    if (type != 0) interest /= 1 + rate;
    return interest;
}

double ppmt(double rate, double per, double nperv, double pvalue, double fvalue, double type)
{
    return pmt(rate, nperv, pvalue, fvalue, type) - ipmt(rate, per, nperv, pvalue, fvalue, type);
}

// A loan or an asset of more periods than this is a typing slip, and a loop over them would hang.
constexpr double kMaxPeriods = 1e6;

double cumulative(double rate, double nperv, double pvalue, double start, double end, double type, bool interest)
{
    if (!(rate > 0) || !(nperv > 0) || !(pvalue > 0) || !(start >= 1) || !(end >= start) || !(end <= nperv)
        || (type != 0 && type != 1) || end - start > kMaxPeriods)
        return kNan;
    double sum = 0;
    for (double per = std::ceil(start); per <= std::floor(end); ++per)
        sum += interest ? ipmt(rate, per, nperv, pvalue, 0, type) : ppmt(rate, per, nperv, pvalue, 0, type);
    return sum;
}

// Excel's DB: fixed-declining balance, the rate rounded to three decimals.
double db(double cost, double salvage, double life, double period, double month)
{
    // Written so that NaN fails every test.
    if (!(cost >= 0) || !(salvage >= 0) || !(life > 0) || !(period > 0) || !(month >= 1) || !(month <= 12)
        || !(period <= life + 1) || life > kMaxPeriods)
        return kNan;
    const double rate = cost == 0 ? 0 : roundTo(1 - std::pow(salvage / cost, 1 / life), 3);
    const double last = std::floor(life) + 1;
    double total = 0, dep = 0;
    for (double p = 1; p <= std::floor(period); ++p) {
        if (p == 1) dep = cost * rate * month / 12;
        else if (p == last) dep = (cost - total) * rate * (12 - month) / 12;
        else dep = (cost - total) * rate;
        total += dep;
    }
    return dep;
}

double fromBase(const QString& text, int base)
{
    bool ok = false;
    const qlonglong v = text.trimmed().toLongLong(&ok, base);
    return ok ? double(v) : kNan;
}

double arabic(const QString& text)
{
    static const QHash<QChar, int> digits{{u'I', 1}, {u'V', 5}, {u'X', 10}, {u'L', 50}, {u'C', 100}, {u'D', 500}, {u'M', 1000}};
    const QString t = text.trimmed().toUpper();
    double total = 0;
    for (qsizetype i = 0; i < t.size(); ++i) {
        const int v = digits.value(t[i], 0);
        if (!v) return kNan;
        const int next = i + 1 < t.size() ? digits.value(t[i + 1], 0) : 0;
        total += next > v ? -v : v;
    }
    return total;
}

// Excel's NUMBERVALUE: "." decimal, "," grouping, each trailing "%" a hundredth.
double numberValue(const QString& text)
{
    QString t = text;
    t.remove(u' ');
    int percents = 0;
    while (t.endsWith(u'%')) {
        ++percents;
        t.chop(1);
    }
    if (t.isEmpty()) return percents ? kNan : 0;
    t.remove(u',');
    bool ok = false;
    double v = t.toDouble(&ok);
    if (!ok) return kNan;
    while (percents--) v /= 100;
    return v;
}

enum class Kind { Number, Logical, Strings };

struct Function {
    int minArgs;
    int maxArgs;  // -1: as many as given
    Kind kind;
    std::function<double(const std::vector<double>&)> fn;
    std::function<double(const QString&)> textFn = {};
};

using Args = std::vector<double>;

double arg(const Args& a, size_t i, double fallback = 0) { return i < a.size() ? a[i] : fallback; }

const QHash<QString, Function>& functions()
{
    static const QHash<QString, Function> table = [] {
        QHash<QString, Function> t;
        auto one = [&](const char* name, double (*f)(double)) {
            t.insert(QString::fromLatin1(name), {1, 1, Kind::Number, [f](const Args& a) { return f(a[0]); }});
        };
        auto fixed = [&](const char* name, int n, std::function<double(const Args&)> f, Kind k = Kind::Number) {
            t.insert(QString::fromLatin1(name), {n, n, k, std::move(f)});
        };
        auto range = [&](const char* name, int lo, int hi, std::function<double(const Args&)> f, Kind k = Kind::Number) {
            t.insert(QString::fromLatin1(name), {lo, hi, k, std::move(f)});
        };
        auto text = [&](const char* name, std::function<double(const QString&)> f) {
            Function fn{1, 1, Kind::Strings, {}, std::move(f)};
            t.insert(QString::fromLatin1(name), fn);
        };
        auto alias = [&](const char* name, const char* of) { t.insert(QString::fromLatin1(name), t.value(QString::fromLatin1(of))); };

        // Constants: their name alone, or with "()".
        fixed("pi", 0, [](const Args&) { return std::numbers::pi; });
        fixed("e", 0, [](const Args&) { return std::numbers::e; });
        fixed("true", 0, [](const Args&) { return 1.0; }, Kind::Logical);
        fixed("false", 0, [](const Args&) { return 0.0; }, Kind::Logical);
        fixed("nan", 0, [](const Args&) { return kNan; });
        alias("na", "nan");
        fixed("maxint", 0, [](const Args&) { return kMaxInt; });
        fixed("rand", 0, [](const Args&) { return QRandomGenerator::global()->generateDouble(); });
        fixed("supports32bit", 0, [](const Args&) { return 1.0; }, Kind::Logical);
        fixed("supports64bit", 0, [](const Args&) { return 0.0; }, Kind::Logical);

        one("abs", std::fabs);
        one("acos", std::acos);
        one("asin", std::asin);
        one("atan", std::atan);
        one("ceil", std::ceil);
        one("cos", std::cos);
        one("cosh", std::cosh);
        one("exp", std::exp);
        one("floor", std::floor);
        one("ln", std::log);
        one("log10", std::log10);
        alias("log", "log10");  // both versions: log is the common logarithm
        one("sin", std::sin);
        one("sinh", std::sinh);
        one("sqrt", std::sqrt);
        one("tan", std::tan);
        one("tanh", std::tanh);
        one("trunc", std::trunc);
        one("tgamma", std::tgamma);
        alias("gamma", "tgamma");
        fixed("cot", 1, [](const Args& a) { const double t = std::tan(a[0]); return t == 0 ? kNan : 1 / t; });
        fixed("sqr", 1, [](const Args& a) { return a[0] * a[0]; });
        fixed("sign", 1, [](const Args& a) { return std::isnan(a[0]) ? kNan : double((a[0] > 0) - (a[0] < 0)); });
        fixed("neg", 1, [](const Args& a) { return -a[0]; });
        fixed("percent", 1, [](const Args& a) { return a[0] / 100; });
        fixed("fac", 1, [](const Args& a) { return factorial(a[0]); });
        alias("fact", "fac");
        fixed("even", 1, [](const Args& a) { return toEven(a[0]); });
        fixed("odd", 1, [](const Args& a) { return toOdd(a[0]); });
        fixed("atan2", 2, [](const Args& a) { return std::atan2(a[0], a[1]); });
        fixed("pow", 2, [](const Args& a) { return std::pow(a[0], a[1]); });
        alias("power", "pow");
        fixed("mod", 2, [](const Args& a) { return std::fmod(a[0], a[1]); });
        fixed("add", 2, [](const Args& a) { return a[0] + a[1]; });
        fixed("sub", 2, [](const Args& a) { return a[0] - a[1]; });
        fixed("mul", 2, [](const Args& a) { return a[0] * a[1]; });
        fixed("div", 2, [](const Args& a) { return a[0] / a[1]; });
        fixed("comma", 2, [](const Args& a) { return a[1]; });
        fixed("ncr", 2, [](const Args& a) { return combinations(a[0], a[1]); });
        alias("combin", "ncr");
        fixed("npr", 2, [](const Args& a) { return combinations(a[0], a[1]) * factorial(a[1]); });
        alias("permut", "npr");
        range("round", 1, 2, [](const Args& a) { return roundTo(a[0], arg(a, 1)); });
        fixed("clamp", 3, [](const Args& a) {
            double lo = a[1], hi = a[2];
            if (lo > hi) std::swap(lo, hi);
            return std::clamp(a[0], lo, hi);
        });
        range("min", 1, -1, [](const Args& a) { return *std::min_element(a.begin(), a.end()); });
        range("max", 1, -1, [](const Args& a) { return *std::max_element(a.begin(), a.end()); });
        range("sum", 1, -1, [](const Args& a) { double s = 0; for (double v : a) s += v; return s; });
        range("average", 1, -1, [](const Args& a) { double s = 0; for (double v : a) s += v; return s / double(a.size()); });

        // Logic.
        fixed("if", 3, [](const Args& a) { return a[0] != 0 ? a[1] : a[2]; });
        range("ifs", 2, -1, [](const Args& a) {
            if (a.size() % 2) return kNan;
            for (size_t i = 0; i + 1 < a.size(); i += 2)
                if (a[i] != 0) return a[i + 1];
            return kNan;
        });
        range("and", 1, -1, [](const Args& a) { return double(std::all_of(a.begin(), a.end(), [](double v) { return v != 0; })); }, Kind::Logical);
        range("or", 1, -1, [](const Args& a) { return double(std::any_of(a.begin(), a.end(), [](double v) { return v != 0; })); }, Kind::Logical);
        fixed("not", 1, [](const Args& a) { return double(a[0] == 0); }, Kind::Logical);
        fixed("iserr", 1, [](const Args& a) { return double(!std::isfinite(a[0])); }, Kind::Logical);
        alias("iserror", "iserr");
        alias("isna", "iserr");
        alias("isnan", "iserr");
        fixed("iseven", 1, [](const Args& a) { return double(std::fmod(std::trunc(a[0]), 2) == 0); }, Kind::Logical);
        fixed("isodd", 1, [](const Args& a) { return double(std::fabs(std::fmod(std::trunc(a[0]), 2)) == 1); }, Kind::Logical);

        // Bits.
        fixed("bitand", 2, [](const Args& a) { return bitwise(a[0], a[1], '&'); });
        fixed("bitor", 2, [](const Args& a) { return bitwise(a[0], a[1], '|'); });
        fixed("bitxor", 2, [](const Args& a) { return bitwise(a[0], a[1], '^'); });
        fixed("bitlshift", 2, [](const Args& a) { return shiftLeft(a[0], a[1]); });
        fixed("bitrshift", 2, [](const Args& a) { return shiftLeft(a[0], -a[1]); });
        fixed("bitnot", 1, [](const Args& a) { return bitNot(a[0], 32); });
        fixed("bitnot8", 1, [](const Args& a) { return bitNot(a[0], 8); });
        fixed("bitnot16", 1, [](const Args& a) { return bitNot(a[0], 16); });
        fixed("bitnot32", 1, [](const Args& a) { return bitNot(a[0], 32); });
        for (int bits : {8, 16, 32}) {
            const QByteArray n = QByteArray::number(bits);
            fixed(QByteArray("bitlrotate" + n).constData(), 2, [bits](const Args& a) { return rotate(a[0], a[1], bits, true); });
            fixed(QByteArray("bitrrotate" + n).constData(), 2, [bits](const Args& a) { return rotate(a[0], a[1], bits, false); });
        }
        alias("bitlrotate", "bitlrotate32");
        alias("bitrrotate", "bitrrotate32");

        // Money (Excel's arguments and signs).
        range("fv", 3, 5, [](const Args& a) { return fv(a[0], a[1], a[2], arg(a, 3), arg(a, 4)); });
        range("pv", 3, 5, [](const Args& a) { return pv(a[0], a[1], a[2], arg(a, 3), arg(a, 4)); });
        range("pmt", 3, 5, [](const Args& a) { return pmt(a[0], a[1], a[2], arg(a, 3), arg(a, 4)); });
        range("nper", 3, 5, [](const Args& a) { return nper(a[0], a[1], a[2], arg(a, 3), arg(a, 4)); });
        range("ipmt", 4, 6, [](const Args& a) { return ipmt(a[0], a[1], a[2], a[3], arg(a, 4), arg(a, 5)); });
        range("ppmt", 4, 6, [](const Args& a) { return ppmt(a[0], a[1], a[2], a[3], arg(a, 4), arg(a, 5)); });
        fixed("cumipmt", 6, [](const Args& a) { return cumulative(a[0], a[1], a[2], a[3], a[4], a[5], true); });
        fixed("cumprinc", 6, [](const Args& a) { return cumulative(a[0], a[1], a[2], a[3], a[4], a[5], false); });
        range("db", 4, 5, [](const Args& a) { return db(a[0], a[1], a[2], a[3], arg(a, 4, 12)); });
        fixed("effect", 2, [](const Args& a) {
            const double n = std::trunc(a[1]);
            return a[0] <= 0 || n < 1 ? kNan : std::pow(1 + a[0] / n, n) - 1;
        });
        fixed("nominal", 2, [](const Args& a) {
            const double n = std::trunc(a[1]);
            return a[0] <= 0 || n < 1 ? kNan : n * (std::pow(1 + a[0], 1 / n) - 1);
        });

        // Text in quotes.
        text("arabic", arabic);
        text("bin2dec", [](const QString& s) { return fromBase(s, 2); });
        text("oct2dec", [](const QString& s) { return fromBase(s, 8); });
        text("hex2dec", [](const QString& s) { return fromBase(s, 16); });
        text("numbervalue", numberValue);
        return t;
    }();
    return table;
}

// --- The parser, which evaluates as it reads ----------------------------------------------------

class Parser {
public:
    Parser(QStringView text, Decimal decimal) : s_(text), decimal_(decimal) {}

    Value parse()
    {
        skip();
        if (peek() == u'=' && peek(1) != u'=') {  // =SUM(1,2), as in a spreadsheet
            ++i_;
            skip();
        }
        if (atEnd()) throw Fail{i_};
        const Value v = list();
        skip();
        if (!atEnd()) throw Fail{i_};
        return v;
    }

private:
    QChar peek(qsizetype ahead = 0) const { return i_ + ahead < s_.size() ? s_[i_ + ahead] : QChar(); }
    bool atEnd() const { return i_ >= s_.size(); }

    // Blanks and comments, which count as blanks.
    void skip()
    {
        for (;;) {
            while (!atEnd() && peek().isSpace()) ++i_;
            if (peek() == u'/' && peek(1) == u'/') {
                while (!atEnd() && peek() != u'\n') ++i_;
            } else if (peek() == u'/' && peek(1) == u'*') {
                const qsizetype start = i_;
                const qsizetype close = s_.indexOf(u"*/", i_ + 2);
                if (close < 0) throw Fail{start};
                i_ = close + 2;
            } else {
                return;
            }
        }
    }

    bool take(QStringView op)
    {
        skip();
        if (s_.mid(i_).startsWith(op)) {
            i_ += op.size();
            return true;
        }
        return false;
    }

    bool separator() const { return peek() == u';' || (decimal_ == Decimal::Point && peek() == u','); }

    // The comma operator of both versions: "(1,2)" is 2.
    Value list()
    {
        Value v = logicalOr();
        for (;;) {
            skip();
            if (!separator()) return v;
            ++i_;
            v = logicalOr();
        }
    }

    Value logicalOr()
    {
        Value a = logicalAnd();
        for (;;) {
            skip();
            if (take(u"||") || (peek() == u'|' && (++i_, true))) {
                const Value b = logicalAnd();
                a = {double(a.v != 0 || b.v != 0), true};
            } else {
                return a;
            }
        }
    }

    Value logicalAnd()
    {
        Value a = equality();
        for (;;) {
            skip();
            if (take(u"&&") || (peek() == u'&' && (++i_, true))) {
                const Value b = equality();
                a = {double(a.v != 0 && b.v != 0), true};
            } else {
                return a;
            }
        }
    }

    Value equality()
    {
        Value a = relational();
        for (;;) {
            skip();
            int op = 0;
            if (take(u"==")) op = 1;
            else if (take(u"!=") || take(u"<>")) op = 2;
            else if (peek() == u'=') { ++i_; op = 1; }
            if (!op) return a;
            const Value b = relational();
            a = {double(op == 1 ? a.v == b.v : a.v != b.v), true};
        }
    }

    Value relational()
    {
        Value a = shift();
        for (;;) {
            skip();
            int op = 0;
            if (take(u"<=")) op = 1;
            else if (take(u">=")) op = 2;
            else if (peek() == u'<' && peek(1) != u'>') { ++i_; op = 3; }
            else if (peek() == u'>') { ++i_; op = 4; }
            if (!op) return a;
            const Value b = shift();
            const bool r = op == 1 ? a.v <= b.v : op == 2 ? a.v >= b.v : op == 3 ? a.v < b.v : a.v > b.v;
            a = {double(r), true};
        }
    }

    Value shift()
    {
        Value a = sum();
        for (;;) {
            skip();
            int op = 0;
            if (take(u"<<<")) op = 1;
            else if (take(u">>>")) op = 2;
            else if (take(u"<<")) op = 3;
            else if (take(u">>")) op = 4;
            if (!op) return a;
            const Value b = sum();
            switch (op) {
            case 1: a = {rotate(a.v, b.v, 32, true)}; break;
            case 2: a = {rotate(a.v, b.v, 32, false)}; break;
            case 3: a = {shiftLeft(a.v, b.v)}; break;
            default: a = {shiftLeft(a.v, -b.v)}; break;
            }
        }
    }

    Value sum()
    {
        Value a = term();
        for (;;) {
            skip();
            const QChar c = peek();
            if (c != u'+' && c != u'-') return a;
            ++i_;
            const Value b = term();
            a = {c == u'+' ? a.v + b.v : a.v - b.v};
        }
    }

    Value term()
    {
        Value a = factor();
        for (;;) {
            skip();
            const QChar c = peek();
            if (c == u'*' && peek(1) != u'*') {
                ++i_;
                a = {a.v * factor().v};
            } else if (c == u'×') {
                ++i_;
                a = {a.v * factor().v};
            } else if (c == u'/' || c == u'÷' || c == u':') {
                ++i_;
                a = {a.v / factor().v};
            } else if (c == u'%') {  // a percentage was taken by postfix(): here it is the modulus
                ++i_;
                a = {std::fmod(a.v, factor().v)};
            } else {
                return a;
            }
        }
    }

    // Left to right, as both versions: 2^3^2 = (2^3)^2.
    Value factor()
    {
        Value a = unary();
        for (;;) {
            skip();
            if (peek() == u'^') ++i_;
            else if (!take(u"**")) return a;
            a = {std::pow(a.v, unary().v)};
        }
    }

    // Before the power, as both versions: -2^2 = (-2)^2. Every nesting ("(", a sign, a function's
    // argument) comes through here: deeper than kMaxDepth is an error, not a stack overflow.
    Value unary()
    {
        struct Depth {
            int& d;
            explicit Depth(int& depth) : d(depth) { ++d; }
            ~Depth() { --d; }
        } depth(depth_);
        if (depth_ > kMaxDepth) throw Fail{i_};
        skip();
        const QChar c = peek();
        if (c == u'-') { ++i_; return {-unary().v}; }
        if (c == u'+') { ++i_; return unary(); }
        if (c == u'!' && peek(1) != u'=') { ++i_; return {double(unary().v == 0), true}; }
        if (c == u'~') { ++i_; return {bitNot(unary().v, 32)}; }
        return postfix();
    }

    // "%" with no number or "(" after it is a percentage (6.25); "!" and "!*" a factorial.
    Value postfix()
    {
        Value v = base();
        for (;;) {
            skip();
            if (peek() == u'%') {
                qsizetype j = i_ + 1;
                while (j < s_.size() && s_[j].isSpace()) ++j;
                const QChar next = j < s_.size() ? s_[j] : QChar();
                if (next.isDigit() || next == u'(' || next == u'.') return v;
                ++i_;
                v = {v.v / 100};
            } else if (peek() == u'!' && peek(1) == u'*') {
                i_ += 2;
                v = {factorial(v.v)};
            } else if (peek() == u'!' && peek(1) != u'=') {
                ++i_;
                v = {factorial(v.v)};
            } else {
                return v;
            }
        }
    }

    Value base()
    {
        skip();
        const QChar c = peek();
        if (c.isDigit() || (c == u'.' && peek(1).isDigit()) || (decimal_ == Decimal::Comma && c == u',' && peek(1).isDigit()))
            return {number()};
        if (c == u'(') {
            ++i_;
            const Value v = list();
            skip();
            if (peek() != u')') throw Fail{i_};
            ++i_;
            return v;
        }
        if (isIdentStart(c)) return call();
        throw Fail{i_};
    }

    double number()
    {
        const qsizetype start = i_;
        if (peek() == u'0') {
            const QChar p = peek(1).toLower();
            const int base = p == u'x' ? 16 : p == u'b' ? 2 : p == u'o' ? 8 : 0;
            if (base) {
                i_ += 2;
                const qsizetype digits = i_;
                while (!atEnd() && QStringLiteral("0123456789abcdef").left(base).contains(peek().toLower())) ++i_;
                if (i_ == digits) throw Fail{i_};
                bool ok = false;
                const qulonglong v = s_.mid(digits, i_ - digits).toULongLong(&ok, base);
                return ok ? double(v) : kInf;
            }
        }
        QString text;
        auto digits = [&] {
            while (!atEnd() && peek().isDigit()) text += s_[i_++];
        };
        digits();
        const bool decimalMark = peek() == u'.' || (decimal_ == Decimal::Comma && peek() == u',' && peek(1).isDigit());
        if (decimalMark) {
            ++i_;
            text += u'.';
            digits();
        }
        if (peek() == u'e' || peek() == u'E') {
            qsizetype j = i_ + 1;
            if (j < s_.size() && (s_[j] == u'+' || s_[j] == u'-')) ++j;
            if (j >= s_.size() || !s_[j].isDigit()) throw Fail{i_};
            text += s_.mid(i_, j - i_);
            i_ = j;
            digits();
        }
        bool ok = false;
        const double v = text.toDouble(&ok);
        if (!ok) throw Fail{start};
        return v;
    }

    QString identifier()
    {
        const qsizetype start = i_;
        while (!atEnd() && isIdentChar(peek())) ++i_;
        return s_.mid(start, i_ - start).toString().toLower();
    }

    QString text()
    {
        skip();
        if (peek() != u'"') throw Fail{i_};
        const qsizetype close = s_.indexOf(u'"', i_ + 1);
        if (close < 0) throw Fail{i_};
        const QString t = s_.mid(i_ + 1, close - i_ - 1).toString();
        i_ = close + 1;
        return t;
    }

    Value call()
    {
        const qsizetype start = i_;
        const QString name = identifier();
        const auto& table = functions();
        const auto it = table.constFind(name);
        if (it == table.constEnd()) throw Fail{start};
        const Function& f = *it;
        const bool logical = f.kind == Kind::Logical;
        skip();

        if (f.kind == Kind::Strings) {
            if (peek() != u'(') throw Fail{i_};
            ++i_;
            const double v = f.textFn(text());
            skip();
            if (peek() != u')') throw Fail{i_};
            ++i_;
            return {v};
        }
        if (f.maxArgs == 0) {  // a constant, with or without "()"
            if (peek() == u'(' ) {
                const qsizetype at = i_;
                ++i_;
                skip();
                if (peek() != u')') throw Fail{at};
                ++i_;
            }
            return {f.fn({}), logical};
        }
        if (peek() != u'(') {
            // "sqrt 16": a function of one argument takes the next operand, as both versions.
            if (f.minArgs != 1) throw Fail{i_};
            return {f.fn({unary().v}), logical};
        }
        ++i_;
        Args args;
        skip();
        if (peek() != u')') {
            for (;;) {
                args.push_back(logicalOr().v);
                skip();
                if (!separator()) break;
                ++i_;
            }
        }
        skip();
        if (peek() != u')') throw Fail{i_};
        ++i_;
        // One argument given as a list: the comma operator of both versions, sqrt(1,2) = sqrt(2).
        if (f.maxArgs == 1 && args.size() > 1) args = {args.back()};
        if (int(args.size()) < f.minArgs || (f.maxArgs >= 0 && int(args.size()) > f.maxArgs)) throw Fail{start};
        return {f.fn(args), logical};
    }

    static constexpr int kMaxDepth = 256;
    QStringView s_;
    Decimal decimal_;
    qsizetype i_ = 0;
    int depth_ = 0;
};

QString integerDigits(std::uint64_t v, int base)
{
    return QString::number(v, base).toUpper();
}

}  // namespace

Result evaluate(QStringView expression, Decimal decimal)
{
    Parser parser(expression, decimal);
    try {
        const Value v = parser.parse();
        return {v.v, 0, v.logical && (v.v == 0 || v.v == 1)};
    } catch (const Fail& f) {
        return {kNan, int(std::min<qsizetype>(f.at, expression.size()) + 1), false};
    }
}

QString format(const Result& result, Output output, Decimal decimal)
{
    const double v = result.value;
    if (result.logical) return v == 1 ? QStringLiteral("true") : QStringLiteral("false");
    if (std::isnan(v)) return QStringLiteral("NaN");
    if (std::isinf(v)) return v > 0 ? QStringLiteral("∞") : QStringLiteral("-∞");
    if (output != Output::Decimal && std::fabs(v) < kMaxInt) {
        const long long n = std::llround(v);
        const bool fits32 = n >= -2147483648LL && n <= 4294967295LL;
        const std::uint64_t u = fits32 ? (std::uint64_t(n) & 0xFFFFFFFFULL) : std::uint64_t(n);
        return output == Output::Hexadecimal ? QStringLiteral("0x") + integerDigits(u, 16)
                                             : QStringLiteral("0b") + QString::number(u, 2);
    }
    double whole = 0;
    const double fraction = std::modf(v, &whole);
    QString text;
    if (std::fabs(fraction) < 1e-8 && std::fabs(whole) < 1e21) {
        text = QString::number(whole, 'f', 0);
        if (text == u"-0") text = QStringLiteral("0");
    } else {
        text = QString::number(v, 'g', 15);
    }
    if (decimal == Decimal::Comma) text.replace(u'.', u',');
    return text;
}

std::optional<Result> evaluateBeforeEquals(QStringView line, Decimal decimal)
{
    QString text;
    text.reserve(line.size());
    for (QChar c : line)
        if (!isCurrency(c)) text += c;

    // Only what follows the last lone "=" outside parentheses: the result of a previous one.
    qsizetype start = 0;
    int depth = 0;
    for (qsizetype i = text.size() - 1; i >= 0; --i) {
        const QChar c = text[i];
        if (c == u')') ++depth;
        else if (c == u'(') depth = std::max(0, depth - 1);
        else if (c == u'=' && depth == 0) {
            const QChar before = i > 0 ? text[i - 1] : QChar();
            const QChar after = i + 1 < text.size() ? text[i + 1] : QChar();
            if (after != u'=' && before != u'=' && before != u'!' && before != u'<' && before != u'>') {
                start = i + 1;
                break;
            }
        }
    }

    // Words in front are skipped: try from each place an expression could start.
    for (qsizetype p = start; p < text.size(); ++p) {
        const QChar c = text[p];
        const QChar before = p > start ? text[p - 1] : QChar();
        const bool canStart = c.isDigit() || c == u'.' || c == u'(' || c == u'-' || c == u'+' || c == u'!' || c == u'~'
                              || (isIdentStart(c) && !isIdentChar(before));
        if (!canStart) continue;
        const QStringView candidate = QStringView(text).mid(p);
        const Result r = evaluate(candidate, decimal);
        if (r.ok()) return r;
    }
    return std::nullopt;
}

QString selectionExpression(const QStringList& pieces)
{
    QString out;
    bool lastWasDigit = false;
    for (const QString& raw : pieces) {
        QString piece;
        for (QChar c : raw)
            if (!isCurrency(c) && c != u'\r') piece += c;
        qsizetype a = 0, b = piece.size();
        auto trimmed = [](QChar c) { return c.isSpace() || c == u'=' || c == u'?'; };
        while (a < b && trimmed(piece[a])) ++a;
        while (b > a && trimmed(piece[b - 1])) --b;
        piece = piece.mid(a, b - a);
        if (piece.isEmpty()) continue;
        if (lastWasDigit && piece.front().isDigit()) out += u'+';
        out += piece;
        lastWasDigit = piece.back().isDigit();
    }
    return out;
}

}  // namespace plumacode::math

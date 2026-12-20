// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Math in the text (MA-01..03). The expressions come from Notepad3, whose engine changed
// between 6.25 (TinyExpr) and 7.26 (TinyExpr++): the results below are what those versions
// give (both of them, compiled and run side by side), so PlumaCode reads them the same. Where
// one version failed and the other did not, the one that worked wins; the few places where
// they disagree say which one is followed and why.

#include <QTest>

#include "core/MathExpression.h"

using namespace plumacode::math;

namespace {

QString eval(const QString& expression, Decimal decimal = Decimal::Point)
{
    const Result r = evaluate(expression, decimal);
    return r.ok() ? format(r, Output::Decimal, decimal) : QStringLiteral("error");
}

}  // namespace

class TestMathExpression : public QObject {
    Q_OBJECT

private slots:
    void bothVersions_data();
    void bothVersions() { QFETCH(QString, expression); QFETCH(QString, result); QCOMPARE(eval(expression), result); }
    void onlyIn625_data();
    void onlyIn625() { QFETCH(QString, expression); QFETCH(QString, result); QCOMPARE(eval(expression), result); }
    void onlyIn726_data();
    void onlyIn726() { QFETCH(QString, expression); QFETCH(QString, result); QCOMPARE(eval(expression), result); }
    void functions_data();
    void functions() { QFETCH(QString, expression); QFETCH(QString, result); QCOMPARE(eval(expression), result); }
    void money_data();
    void money();
    void errors_data();
    void errors();
    void fuzzed();
    void decimalComma();
    void formats();
    void beforeEquals_data();
    void beforeEquals();
    void selection();
};

// The same in 6.25 and 7.26.
void TestMathExpression::bothVersions_data()
{
    QTest::addColumn<QString>("expression");
    QTest::addColumn<QString>("result");
    const char* rows[][2] = {
        {"2+3*4", "14"}, {"(2+3)*4", "20"}, {"1 + 2 * 3 - 4 / 2", "5"}, {"10-2-3", "5"}, {"2/2/2", "0.5"},
        {"2^3^2", "64"},          // left to right
        {"-2^2", "4"},            // the sign before the power
        {"-2^2+1", "5"}, {"2^-1", "0.5"}, {"-2^-2", "0.25"}, {"2^-2^2", "0.0625"}, {"2^0.5", "1.4142135623731"},
        {"2*-3", "-6"}, {"-(-3)", "3"}, {"--3", "3"}, {"+-3", "-3"},
        {"10/4", "2.5"}, {"7%3", "1"}, {"10 % 3", "1"}, {"5%(2)", "1"}, {"-7%3", "-1"}, {"50% 2", "0"},
        {"1e3", "1000"}, {"2.5e-2", "0.025"}, {".5", "0.5"}, {"1.", "1"}, {"00012", "12"},
        {"0x1F", "31"}, {"0xff+1", "256"}, {"0b101", "5"},
        {"pi", "3.14159265358979"}, {"pi()", "3.14159265358979"}, {"e", "2.71828182845905"},
        {"sqrt 16", "4"}, {"sqrt(16)", "4"}, {"sqrt(1,2)", "1.4142135623731"},
        {"(1,2)", "2"}, {"1,2", "2"},  // the comma operator: the last value
        {"1==1", "true"}, {"1!=2", "true"}, {"3>2", "true"}, {"2>=2", "true"}, {"1<2<3", "true"}, {"3>2>1", "false"},
        {"1&&0", "false"}, {"1||0", "true"}, {"1&&1||0", "true"}, {"2^3!=8", "false"}, {"1+1==2+2", "false"},
        {"100*1.21", "121"}, {"1234567890123*10", "12345678901230"}, {"0.1+0.2", "0.3"},
        {"1/3", "0.333333333333333"}, {"2/3", "0.666666666666667"},
        {"fac(3.5)", "6"}, {"fac(-1)", "NaN"}, {"ncr(5,7)", "NaN"}, {"(-2)^0.5", "NaN"},
    };
    for (const auto& r : rows) QTest::newRow(r[0]) << QString::fromUtf8(r[0]) << QString::fromUtf8(r[1]);
}

// What 6.25 understood and 7.26 turned down: kept.
void TestMathExpression::onlyIn625_data()
{
    QTest::addColumn<QString>("expression");
    QTest::addColumn<QString>("result");
    const char* rows[][2] = {
        {"50%", "0.5"}, {"200*15%", "30"}, {"200+15%", "200.15"}, {"50%*2", "1"},
        {"2+3%", "2.03"},
        {"7%-3", "-2.93"},  // 7.26: 1 (the modulus); 6.25 reads a percentage when no number follows
        {"10:4", "2.5"}, {"5!*", "120"}, {"0o17", "15"},
        {"!0", "true"}, {"!1", "false"}, {"-!0", "-1"},
        {"add(1,2)", "3"}, {"sub(5,3)", "2"}, {"mul(2,3)", "6"}, {"div(10,4)", "2.5"}, {"neg(5)", "-5"},
        {"percent(50)", "0.5"}, {"comma(1,2)", "2"},
        {"1/0", "∞"}, {"-1/0", "-∞"}, {"0/0", "NaN"}, {"sqrt(-1)", "NaN"},
        {"fac(13)", "6227020800"},  // 7.26: ∞ from 13 on
        {"fac(20)", "2432902008176640000"},
    };
    for (const auto& r : rows) QTest::newRow(r[0]) << QString::fromUtf8(r[0]) << QString::fromUtf8(r[1]);
}

// What 7.26 added.
void TestMathExpression::onlyIn726_data()
{
    QTest::addColumn<QString>("expression");
    QTest::addColumn<QString>("result");
    const char* rows[][2] = {
        {"PI", "3.14159265358979"}, {"E", "2.71828182845905"}, {"SQRT(16)", "4"}, {"Sqrt(4)", "2"}, {"SIN(0)", "0"},
        {"2**3", "8"}, {"1=1", "true"}, {"1<>2", "true"}, {"1&0", "false"}, {"1|0", "true"}, {"0|0", "false"},
        {"~0", "4294967295"}, {"~5", "4294967290"}, {"1<<4", "16"}, {"256>>4", "16"}, {"1<<<1", "2"}, {"1>>>1", "2147483648"},
        {"true", "true"}, {"false", "false"}, {"nan", "NaN"},
        {"=SUM(1,2)", "3"}, {"5 + 3 // comment", "8"}, {"(3 + 4) /* c */ * 2", "14"},
        {"maxint", "9007199254740992"}, {"maxint()", "9007199254740992"},
        // Ours: × and ÷ (both versions took them from the Windows code page), n! and a percentage
        // of a parenthesis.
        {"3 × 4", "12"}, {"12 ÷ 4", "3"}, {"5!", "120"}, {"3!+1", "7"}, {"(10+5)%", "0.15"},
    };
    for (const auto& r : rows) QTest::newRow(r[0]) << QString::fromUtf8(r[0]) << QString::fromUtf8(r[1]);
}

void TestMathExpression::functions_data()
{
    QTest::addColumn<QString>("expression");
    QTest::addColumn<QString>("result");
    const char* rows[][2] = {
        {"sin(pi/2)", "1"}, {"log(100)", "2"}, {"ln(e)", "1"}, {"log10(1000)", "3"}, {"exp(1)", "2.71828182845905"},
        {"abs(-5)", "5"}, {"ceil(2.3)", "3"}, {"floor(2.7)", "2"}, {"atan2(1,1)", "0.785398163397448"},
        {"tanh(1)", "0.761594155955765"}, {"sinh(1)", "1.1752011936438"}, {"cosh(1)", "1.54308063481524"},
        {"cot(1)", "0.642092615934331"}, {"cot(0)", "NaN"},
        {"fac(5)", "120"}, {"fact(5)", "120"}, {"fac(0)", "1"}, {"ncr(5,2)", "10"}, {"combin(5,2)", "10"}, {"ncr(10.5,2)", "45"},
        {"ncr(30,15)", "155117520"}, {"npr(5,2)", "20"}, {"permut(5,2)", "20"}, {"npr(20,10)", "670442572800"},
        {"pow(2,10)", "1024"}, {"power(2,3)", "8"}, {"sqr(-3)", "9"}, {"mod(10,3)", "1"}, {"mod(-7,3)", "-1"},
        {"tgamma(5)", "24"}, {"tgamma(0.5)", "1.77245385090552"},
        {"round(3.456,2)", "3.46"}, {"round(2.5)", "3"}, {"round(-2.5)", "-3"}, {"round(-50.55,-2)", "-100"}, {"round(1.005,2)", "1"},
        {"trunc(3.7)", "3"}, {"trunc(-3.7)", "-3"}, {"sign(-7)", "-1"}, {"sign(0)", "0"},
        {"clamp(15,0,10)", "10"}, {"clamp(5,10,0)", "5"}, {"even(3)", "4"}, {"even(-3)", "-4"}, {"even(2)", "2"},
        {"odd(4)", "5"}, {"odd(-4)", "-5"}, {"odd(0)", "1"},
        {"min(3,1,2)", "1"}, {"max(3,1,2)", "3"}, {"sum(1,2,3)", "6"}, {"average(2,4,6)", "4"}, {"min(5)", "5"},
        {"if(1>2,10,20)", "20"}, {"ifs(0,1,1,2,1,3)", "2"}, {"ifs(0,1,0,2)", "NaN"},
        {"and(1,1,0)", "false"}, {"or(0,0,1)", "true"}, {"not(0)", "true"}, {"not(5)", "false"},
        {"iseven(4)", "true"}, {"iseven(3.5)", "false"}, {"isodd(-3)", "true"}, {"iserr(0/0)", "true"},
        {"if(1>2,1,0)", "0"},  // if is not a comparison: a number
        {"bitand(12,10)", "8"}, {"bitor(12,3)", "15"}, {"bitxor(12,10)", "6"}, {"bitnot(0)", "4294967295"},
        {"bitnot8(0)", "255"}, {"bitnot16(0)", "65535"}, {"bitlshift(1,4)", "16"}, {"bitlshift(16,-2)", "4"},
        {"bitrshift(16,2)", "4"}, {"bitrshift(16,-2)", "64"}, {"bitlrotate8(129,1)", "3"}, {"bitrrotate8(1,1)", "128"},
        {"bitlrotate32(1,31)", "2147483648"}, {"bitlrotate16(1,15)", "32768"},
        {"arabic(\"XIV\")", "14"}, {"bin2dec(\"1010\")", "10"}, {"hex2dec(\"FF\")", "255"}, {"oct2dec(\"17\")", "15"},
        {"numbervalue(\"1,234.5\")", "1234.5"}, {"numbervalue(\"12%\")", "0.12"},
        {"supports32bit()", "true"},
    };
    for (const auto& r : rows) QTest::newRow(r[0]) << QString::fromUtf8(r[0]) << QString::fromUtf8(r[1]);
}

// Excel's functions, with the values 7.26 gives (compared to 12 significant digits).
void TestMathExpression::money_data()
{
    QTest::addColumn<QString>("expression");
    QTest::addColumn<double>("result");
    QTest::newRow("pmt") << "pmt(0.05/12,360,200000)" << -1073.64324602428;
    QTest::newRow("pmt rate 0") << "pmt(0,10,1000)" << -100.0;
    QTest::newRow("pmt start") << "pmt(0.05,10,1000,0,1)" << -123.337690443292;
    QTest::newRow("fv") << "fv(0.05,10,-100)" << 1257.78925355488;
    QTest::newRow("fv full") << "fv(0.05,10,-100,-1000,1)" << 2949.57334301007;
    QTest::newRow("pv") << "pv(0.05,10,-100)" << 772.173492918482;
    QTest::newRow("nper") << "nper(0.05,-100,1000)" << 14.2066990828905;
    QTest::newRow("ipmt") << "ipmt(0.05,1,10,1000)" << -50.0;
    QTest::newRow("ppmt") << "ppmt(0.05,1,10,1000)" << -79.5045749654566;
    QTest::newRow("cumipmt") << "cumipmt(0.05,10,1000,1,5,0)" << -208.209910880188;
    QTest::newRow("cumprinc") << "cumprinc(0.05,10,1000,1,5,0)" << -439.312963947095;
    QTest::newRow("db") << "db(10000,1000,5,1)" << 3690.0;
    QTest::newRow("db months") << "db(10000,1000,5,1,7)" << 2152.5;
    QTest::newRow("effect") << "effect(0.05,12)" << 0.051161897881733;
    QTest::newRow("nominal") << "nominal(0.05,12)" << 0.0488894854037802;
}

void TestMathExpression::money()
{
    QFETCH(QString, expression);
    QFETCH(double, result);
    const Result r = evaluate(expression);
    QVERIFY2(r.ok(), qPrintable(expression));
    QVERIFY2(std::fabs(r.value - result) <= 1e-9 * std::max(1.0, std::fabs(result)), qPrintable(QString::number(r.value, 'g', 17)));
}

void TestMathExpression::errors_data()
{
    QTest::addColumn<QString>("expression");
    QTest::addColumn<int>("column");
    QTest::newRow("unknown name") << "2+foo" << 3;
    QTest::newRow("open parenthesis") << "(1+2" << 5;
    QTest::newRow("two numbers") << "2 3" << 3;
    QTest::newRow("no implicit product") << "2(3)" << 2;
    QTest::newRow("2pi") << "2pi" << 2;
    QTest::newRow("exponent without digits") << "1e" << 2;
    QTest::newRow("bare 0x") << "0x" << 3;
    QTest::newRow("two points") << "1.5.2" << 4;
    QTest::newRow("comment in a number") << "1/**/2" << 6;
    QTest::newRow("unterminated comment") << "1 /* 2" << 3;
    QTest::newRow("too few arguments") << "pow(2)" << 1;
    QTest::newRow("too many") << "if(1,2,3,4)" << 1;
    QTest::newRow("empty") << "" << 1;
    QTest::newRow("blank") << "   " << 4;
    QTest::newRow("currency is not stripped here") << "$5" << 1;
    QTest::newRow("a lone =") << "=" << 2;
    QTest::newRow("gamma of a text") << "arabic(14)" << 8;
}

void TestMathExpression::errors()
{
    QFETCH(QString, expression);
    QFETCH(int, column);
    const Result r = evaluate(expression);
    QVERIFY(!r.ok());
    QCOMPARE(r.error, column);
}

// Found by fuzz_math: NaN and huge arguments of db (an int cast out of range, and a loop as long
// as the asset's life), the same loop in cumipmt, ncr of huge numbers, and nesting deep enough to
// overflow the stack. Each answers at once.
void TestMathExpression::fuzzed()
{
    QCOMPARE(eval("db(101%0,1,4404420000,5)"), QStringLiteral("NaN"));
    QCOMPARE(eval("db(10000,1000,0/0,1)"), QStringLiteral("NaN"));
    QCOMPARE(eval("db(10000,1000,1e12,1)"), QStringLiteral("NaN"));
    QCOMPARE(eval("cumipmt(0.01,1e15,1000,1,1e15,0)"), QStringLiteral("NaN"));
    QCOMPARE(eval("cumprinc(0/0,10,1000,1,5,0)"), QStringLiteral("NaN"));
    QCOMPARE(eval("ncr(1e15,5e14)"), QStringLiteral("∞"));
    QCOMPARE(eval("ncr(1e300,1)"), QStringLiteral("1e+300"));
    QCOMPARE(eval(QString(200, u'(') + u'1' + QString(200, u')')), QStringLiteral("1"));
    QCOMPARE(eval(QString(100000, u'(') + u'1' + QString(100000, u')')), QStringLiteral("error"));
    QCOMPARE(eval(QString(100000, u'-') + u'1'), QStringLiteral("error"));
    QCOMPARE(eval(QStringLiteral("sqrt") + QString(1000, u' ') + QStringLiteral("4")), QStringLiteral("2"));
}

void TestMathExpression::decimalComma()
{
    QCOMPARE(eval("1,5*2", Decimal::Comma), QStringLiteral("3"));
    QCOMPARE(eval("1.5*2", Decimal::Comma), QStringLiteral("3"));  // a point is still a decimal point
    QCOMPARE(eval("1/4", Decimal::Comma), QStringLiteral("0,25"));
    QCOMPARE(eval("round(pi;4)", Decimal::Comma), QStringLiteral("3,1416"));
    QCOMPARE(eval("sum(1,5; 2,5; 3)", Decimal::Comma), QStringLiteral("7"));
    QCOMPARE(eval("if(2,5 > 1; 10; 20)", Decimal::Comma), QStringLiteral("10"));
    QCOMPARE(eval(",5+1", Decimal::Comma), QStringLiteral("1,5"));
    // With the point, ";" separates arguments too.
    QCOMPARE(eval("sum(1;2;3)"), QStringLiteral("6"));
    QCOMPARE(eval("pow(2,3)"), QStringLiteral("8"));
    QCOMPARE(eval("pow(2,3)", Decimal::Comma), QStringLiteral("error"));  // one argument: 2,3
}

void TestMathExpression::formats()
{
    auto show = [](const QString& e, Output o) { return format(evaluate(e), o); };
    QCOMPARE(show("255", Output::Hexadecimal), QStringLiteral("0xFF"));
    QCOMPARE(show("15", Output::Binary), QStringLiteral("0b1111"));
    QCOMPARE(show("-1", Output::Hexadecimal), QStringLiteral("0xFFFFFFFF"));
    QCOMPARE(show("-1", Output::Binary), QStringLiteral("0b") + QString(32, u'1'));
    QCOMPARE(show("2.5", Output::Hexadecimal), QStringLiteral("0x3"));  // half away from zero
    QCOMPARE(show("2^40", Output::Hexadecimal), QStringLiteral("0x10000000000"));
    QCOMPARE(show("1==1", Output::Hexadecimal), QStringLiteral("true"));  // a truth stays one
    QCOMPARE(show("1/0", Output::Binary), QStringLiteral("∞"));
    QCOMPARE(show("2^1000", Output::Decimal), QStringLiteral("1.07150860718627e+301"));
    QCOMPARE(show("1e21", Output::Decimal), QStringLiteral("1e+21"));
    QCOMPARE(show("1e20", Output::Decimal), QStringLiteral("100000000000000000000"));
    QCOMPARE(show("-0", Output::Decimal), QStringLiteral("0"));
    QCOMPARE(show("2.000000001", Output::Decimal), QStringLiteral("2"));  // as Notepad3: under 1e-8 it is whole
    QCOMPARE(show("1+1", Output::Decimal), QStringLiteral("2"));        // a 1 that is no comparison is a number
}

void TestMathExpression::beforeEquals_data()
{
    QTest::addColumn<QString>("line");
    QTest::addColumn<QString>("result");
    QTest::newRow("plain") << "(3+4)*5" << "35";
    QTest::newRow("blank before") << "  12*3 " << "36";
    QTest::newRow("chain") << "1+2=3*2" << "6";
    QTest::newRow("chain with blanks") << "(3+4)*5=35 *2" << "70";
    QTest::newRow("equality is not a chain") << "1+1==2" << "true";
    QTest::newRow("in parentheses") << "if(1=1,5,6)" << "5";
    QTest::newRow("words before") << "Total: 12*3" << "36";
    QTest::newRow("function after words") << "The root sqrt(16)" << "4";
    QTest::newRow("currency") << "Price $12.50 * 3" << "37.5";
    QTest::newRow("euros") << "3 × 4,50 €" << "50";  // with the point, "," is the comma operator: the last value
    QTest::newRow("percentage") << "IVA 21%" << "0.21";
    QTest::newRow("after a result") << "2+2=4" << "4";
    QTest::newRow("nothing") << "hello" << "";
    QTest::newRow("empty") << "" << "";
    QTest::newRow("code") << "const total" << "";
}

void TestMathExpression::beforeEquals()
{
    QFETCH(QString, line);
    QFETCH(QString, result);
    const auto r = evaluateBeforeEquals(line);
    QCOMPARE(r ? format(*r) : QString(), result);
}

void TestMathExpression::selection()
{
    QCOMPARE(selectionExpression({"10", "20", "30"}), QStringLiteral("10+20+30"));
    QCOMPARE(selectionExpression({" 12 = ", "?"}), QStringLiteral("12"));
    QCOMPARE(selectionExpression({"2*", "3"}), QStringLiteral("2*3"));
    QCOMPARE(selectionExpression({"$1,000", "€ 5"}), QStringLiteral("1,000+5"));
    QCOMPARE(selectionExpression({"", "  ", "7"}), QStringLiteral("7"));
    QCOMPARE(selectionExpression({"4\r"}), QStringLiteral("4"));
    QCOMPARE(eval(selectionExpression({"1.5", "2.5", "3"})), QStringLiteral("7"));
}

QTEST_GUILESS_MAIN(TestMathExpression)
#include "tst_mathexpression.moc"

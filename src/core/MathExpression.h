// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QString>
#include <QStringList>
#include <QStringView>

#include <optional>

namespace plumacode::math {

// Math in the text (MA-01..03): the expressions Notepad3 evaluates on a selection and after
// "=?", with the same results. Notepad3 changed its engine between 6.25 (TinyExpr) and 7.26
// (TinyExpr++), and expressions that worked in one fail in the other; this accepts both: what
// 6.25 understood (`50%` as a percentage, `10:4`, `5!*`, `0o17`, `!0`, `add()`...) and what 7.26
// added (case-insensitive names, `**`, `=` and `<>`, `&` `|`, bit operators, comments, a leading
// `=`, `round`, `if`, `sum` and the financial functions...). tests/core/tst_mathexpression.cpp
// holds the expressions and the results of both, so a change here cannot move one quietly.
//
// Precedence, lowest first: `,` `;` (the last value) · `||` `|` · `&&` `&` · `==` `=` `!=` `<>`
// · `<` `<=` `>` `>=` · `<<` `>>` `<<<` `>>>` · `+` `-` · `*` `/` `×` `÷` `:` `%` (modulus) ·
// `^` `**` (left to right: 2^3^2 = 64) · unary `-` `+` `!` `~` (before the power, as both
// versions: -2^2 = 4) · postfix `%` (percentage, when no number or "(" follows), `!` and `!*`
// (factorial).

enum class Decimal {
    Point,  // 1.5; "," and ";" separate the arguments of a function
    Comma,  // 1,5 (1.5 too); ";" separates the arguments
};

enum class Output { Decimal, Hexadecimal, Binary };

struct Result {
    double value = 0;
    int error = 0;          // 0, or the 1-based column where the expression stops making sense
    bool logical = false;   // a comparison or a logical operation: shown as true or false
    bool ok() const { return error == 0; }
};

Result evaluate(QStringView expression, Decimal decimal = Decimal::Point);

// How a result reads: whole numbers in full (below 1e21), else 15 significant digits, with
// the decimal separator chosen; true or false for a logical result of 0 or 1; ∞ and NaN.
// Hexadecimal and binary round to the nearest integer, negative ones in two's complement of
// 32 bits (64 above that).
QString format(const Result& result, Output output = Output::Decimal, Decimal decimal = Decimal::Point);

// "=?" and "=" + Enter (MA-02): `line` is the text of the line before the "=" that asks. Only
// what follows the last lone "=" counts ("1+2=3*2" gives 6), currency signs are left out, and
// words in front are skipped ("Total: 12*3" gives 36). Nothing when no expression is there.
std::optional<Result> evaluateBeforeEquals(QStringView line, Decimal decimal = Decimal::Point);

// The selection as one expression (MA-01): its pieces (the ranges of a multiple or rectangular
// selection, the lines of one) trimmed of blanks, "=" and "?", currency signs left out, and a
// "+" between a piece that ends in a digit and one that starts with one, so a column of
// numbers gives its sum.
QString selectionExpression(const QStringList& pieces);

}  // namespace plumacode::math

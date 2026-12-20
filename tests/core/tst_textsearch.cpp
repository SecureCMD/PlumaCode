// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Find and replace over the editor buffer (B-01), indentation detection (E-03) and the
// language table: comment markers (E-04) and shebangs (L-01).

#include <QElapsedTimer>
#include <QTest>

#include "BenchFactor.h"
#include "core/Indentation.h"
#include "core/LanguageRegistry.h"
#include "core/TextSearch.h"

using plumacode::SearchOptions;
using plumacode::TextRange;
using plumacode::TextSearch;

namespace {

QList<TextRange> all(const TextSearch& s, QByteArrayView text) {
    QList<TextRange> list;
    s.forEach(text, 0, -1, [&](TextRange m) {
        list.append(m);
        return true;
    });
    return list;
}

TextSearch make(const QString& pattern, SearchOptions options = {}) {
    TextSearch s;
    QString error;
    if (!s.setPattern(pattern, options, &error)) qWarning() << "invalid pattern" << pattern << error;
    return s;
}

// Every match of `pattern` in `text`, as "start-end" pairs, for compact comparisons.
QString spans(const TextSearch& s, QByteArrayView text) {
    QStringList out;
    for (const TextRange& r : all(s, text)) out << QStringLiteral("%1-%2").arg(r.start).arg(r.end);
    return out.join(u' ');
}

}  // namespace

class TestTextSearch : public QObject {
    Q_OBJECT

private slots:
    void plainSearch() {
        const QByteArray text = "foo Foo FOO food\nfoo";
        QCOMPARE(spans(make(QStringLiteral("foo"), {false, true, false}), text), QStringLiteral("0-3 12-15 17-20"));
        QCOMPARE(spans(make(QStringLiteral("foo")), text), QStringLiteral("0-3 4-7 8-11 12-15 17-20"));
        QCOMPARE(spans(make(QStringLiteral("foo"), {false, false, true}), text), QStringLiteral("0-3 4-7 8-11 17-20"));
        // Special characters are literal without regex.
        QCOMPARE(spans(make(QStringLiteral("a.b(")), QByteArray("axb( a.b(")), QStringLiteral("5-9"));
        // Overlapping occurrences: the next search starts after the match.
        QCOMPARE(spans(make(QStringLiteral("aa"), {false, true, false}), QByteArray("aaaa")), QStringLiteral("0-2 2-4"));
    }

    void wholeWordWithSymbols() {
        // Whole word means "not inside a word", also for patterns that do not start with a letter.
        QCOMPARE(spans(make(QStringLiteral("-x"), {false, false, true}), QByteArray("a-x -x -xy")), QStringLiteral("4-6"));
        QCOMPARE(spans(make(QStringLiteral("ñu"), {false, false, true}), QByteArray("ñu ñuñu añu")), QStringLiteral("0-3"));
    }

    void caseInsensitiveUnicode() {
        // Byte offsets, not UTF-16 indexes.
        const QByteArray text = "Ärger ärger €Ä 😀ä";
        QCOMPARE(spans(make(QStringLiteral("ä")), text), QStringLiteral("0-2 7-9 17-19 24-26"));
    }

    void regex() {
        const QByteArray text = "int a = 10;\nint bb = 200;\n";
        QCOMPARE(spans(make(QStringLiteral("\\d+"), {true, false, false}), text), QStringLiteral("8-10 21-24"));
        // ^ and $ are line boundaries; a match never spans lines.
        QCOMPARE(spans(make(QStringLiteral("^int"), {true, true, false}), text), QStringLiteral("0-3 12-15"));
        QCOMPARE(spans(make(QStringLiteral(";$"), {true, true, false}), text), QStringLiteral("10-11 24-25"));
        QCOMPARE(spans(make(QStringLiteral("10;.int"), {true, true, false}), text), QString());
        // Empty matches advance.
        QCOMPARE(all(make(QStringLiteral("^"), {true, false, false}), QByteArray("a\nb\n")).size(), 3);
        // Case-insensitive unless asked.
        QCOMPARE(all(make(QStringLiteral("INT"), {true, false, false}), text).size(), 2);
        QCOMPARE(all(make(QStringLiteral("INT"), {true, true, false}), text).size(), 0);
    }

    void invalidRegex() {
        TextSearch s;
        QString error;
        QVERIFY(!s.setPattern(QStringLiteral("(unclosed"), {true, false, false}, &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(s.isEmpty());
        QVERIFY(!s.findForward("(unclosed", 0));
        // The same text is fine as a plain search.
        QVERIFY(s.setPattern(QStringLiteral("(unclosed"), {}, &error));
        QCOMPARE(s.findForward("x (unclosed", 0), (TextRange{2, 11}));
        // \C (one byte) stops inside UTF-8 characters, and with a backreference read outside the
        // text (found by fuzz_text): refused.
        QVERIFY(!s.setPattern(QStringLiteral("(\\X+)\\Cs*(\\X+)\\Cs*\\2"), {true, false, false}, &error));
        QVERIFY(!s.setPattern(QStringLiteral("a\\Cb"), {true, false, false}, &error));
        QVERIFY(s.setPattern(QStringLiteral("a\\Cb"), {}, &error));  // as plain text it is fine
        QCOMPARE(s.findForward("xa\\Cb", 0), (TextRange{1, 5}));
    }

    // A pattern that backtracks without end stops after a few milliseconds a line, not PCRE2's
    // 10 million steps (200 ms a line; found by fuzz_text): Find Next over fifty such lines
    // answers at once. A long line still gets the steps it needs.
    void runawayRegex() {
        // The pattern and line fuzz_text found (whole word on), fifty times.
        const QByteArray pattern = QByteArray::fromHex("285c562b2e292a0000d5a3000000000000000000000000");
        const QByteArray line = QByteArray::fromHex("7ff500ff7ff524242424242424242424242424242424242424250825080000002920000065a30a");
        TextSearch s;
        QVERIFY(s.setPattern(QString::fromUtf8(pattern), {true, false, true}));
        const QByteArray text = line.repeated(50);
        QElapsedTimer timer;
        timer.start();
        int found = 0;
        s.forEach(text, 0, -1, [&](TextRange) { return ++found < 1000; });
        (void)s.findForward(text, 0);
        (void)s.findBackward(text, text.size());
        QVERIFY2(timer.elapsed() < 2000 * benchFactor(), qPrintable(QString::number(timer.elapsed())));
        // A long line still gets the steps it needs.
        QByteArray longLine(1 << 20, 'w');
        longLine += "z";
        QVERIFY(s.setPattern(QStringLiteral("\\w+z"), {true, true, false}));
        QCOMPARE(s.findForward(longLine, 0), (TextRange{0, longLine.size()}));
    }

    void forwardAndBackward() {
        const QByteArray text = "one two one two\none";
        for (const SearchOptions& options : {SearchOptions{false, true, false}, SearchOptions{true, false, false}}) {
            const TextSearch s = make(QStringLiteral("one"), options);
            QCOMPARE(s.findForward(text, 0), (TextRange{0, 3}));
            QCOMPARE(s.findForward(text, 1), (TextRange{8, 11}));
            QCOMPARE(s.findForward(text, 9), (TextRange{16, 19}));
            QVERIFY(!s.findForward(text, 17));
            QVERIFY(!s.findForward(text, 1, 8));  // must start before `to`
            QCOMPARE(s.findBackward(text, text.size()), (TextRange{16, 19}));
            QCOMPARE(s.findBackward(text, 16), (TextRange{8, 11}));
            QCOMPARE(s.findBackward(text, 9), (TextRange{8, 11}));  // starts before, ends after
            QCOMPARE(s.findBackward(text, 8), (TextRange{0, 3}));
            QVERIFY(!s.findBackward(text, 0));
            QVERIFY(!s.findBackward(text, 8, 1));  // must start at `limit` or after
        }
    }

    void replacements() {
        const QByteArray text = "a=1, b=22\nc=333";
        TextSearch s = make(QStringLiteral("(\\w)=(\\d+)"), {true, false, false});
        const auto list = s.replacements(text, QStringLiteral("$2:\\1 [$0] $$ \\\\"));
        QCOMPARE(list.size(), 3);
        QCOMPARE(list[0].second, QByteArray("1:a [a=1] $ \\"));
        QCOMPARE(list[2].second, QByteArray("333:c [c=333] $ \\"));
        QCOMPARE(s.replacement(text, list[1].first, QStringLiteral("$&-$2")), QByteArray("b=22-22"));
        // Escapes, and groups that do not exist are empty.
        QCOMPARE(s.replacement(text, list[0].first, QStringLiteral("x\\ty\\n$9")), QByteArray("x\ty\n"));
        // Two-digit groups when they exist, else one digit and a literal digit.
        TextSearch many = make(QStringLiteral("(a)(b)(c)(d)(e)(f)(g)(h)(i)(j)(k)"), {true, true, false});
        const QByteArray letters = "abcdefghijk";
        QCOMPARE(many.replacement(letters, {0, 11}, QStringLiteral("$11$10$1")), QByteArray("kja"));
        TextSearch one = make(QStringLiteral("(a)"), {true, true, false});
        QCOMPARE(one.replacement("a", {0, 1}, QStringLiteral("$10")), QByteArray("a0"));
        // Without regex the replacement is literal.
        TextSearch plain = make(QStringLiteral("a"));
        QCOMPARE(plain.replacement("a", {0, 1}, QStringLiteral("$1\\n")), QByteArray("$1\\n"));
        // Non-ASCII lines: groups found at the right place.
        TextSearch word = make(QStringLiteral("(é+)"), {true, true, false});
        const QByteArray accents = "ññ ééé ñ é";
        const auto found = word.replacements(accents, QStringLiteral("<$1>"));
        QCOMPARE(found.size(), 2);
        QCOMPARE(found[0].first, (TextRange{5, 11}));
        QCOMPARE(found[0].second, QByteArray("<ééé>"));
        QCOMPARE(found[1].second, QByteArray("<é>"));
    }

    // Files are searched as they are on disk: Latin-1 bytes are not valid UTF-8. Those bytes
    // never match a pattern character, and what is around them is found at the right place.
    void invalidUtf8() {
        const QByteArray text = "caf\xe9 x\n\xff\xfe abc x";
        QCOMPARE(spans(make(QStringLiteral("x")), text), QStringLiteral("5-6 14-15"));
        QCOMPARE(spans(make(QStringLiteral("x"), {false, false, true}), text), QStringLiteral("5-6 14-15"));
        QCOMPARE(spans(make(QStringLiteral("a.c"), {true, false, false}), text), QStringLiteral("10-13"));
        QCOMPARE(spans(make(QStringLiteral("caf."), {true, false, false}), text), QString());
        QCOMPARE(spans(make(QStringLiteral("^"), {true, false, false}), text), QStringLiteral("0-0 7-7"));
        TextSearch s = make(QStringLiteral("(\\w+) x$"), {true, false, false});
        QCOMPARE(s.replacements(text, QStringLiteral("[$1]")).value(0).second, QByteArray("[abc]"));
    }

    // Find in Files reads whole folders (B-05): 20 MB of code-like text, in each mode.
    void speed() {
        QByteArray text;
        text.reserve(21 * 1024 * 1024);
        for (int i = 0; text.size() < 20 * 1024 * 1024; ++i)
            text += "    const auto value_" + QByteArray::number(i) + " = compute(items[i], \"label é\") + offset;\n";
        struct Case {
            const char* name;
            QString pattern;
            SearchOptions options;
        };
        const Case cases[] = {
            {"literal, case", QStringLiteral("value_12345 "), {false, true, false}},
            {"literal, any case", QStringLiteral("VALUE_12345 "), {false, false, false}},
            {"whole word", QStringLiteral("compute"), {false, false, true}},
            {"regex", QStringLiteral("value_\\d+5 ="), {true, true, false}},
        };
        for (const Case& c : cases) {
            const TextSearch s = make(c.pattern, c.options);
            QElapsedTimer timer;
            timer.start();
            const qsizetype found = all(s, text).size();
            const qint64 ms = timer.elapsed();
            qInfo("%-18s %5lld ms (%lld matches)", c.name, ms, qint64(found));
            QVERIFY(found > 0);
            QVERIFY2(ms < 5000 * benchFactor(), c.name);
        }
    }

    void deadline() {
        // A search that runs out of time says so instead of blocking.
        QByteArray text;
        for (int i = 0; i < 200000; ++i) text += "some line of text without the word\n";
        const TextSearch s = make(QStringLiteral("w[aeiou]rd\\d"), {true, false, false});
        QElapsedTimer timer;
        timer.start();
        int found = 0;
        const bool complete = s.forEach(text, 0, -1, [&](TextRange) {
            ++found;
            return true;
        }, QDeadlineTimer(5));
        QVERIFY(!complete);
        QVERIFY2(timer.elapsed() < 100 * benchFactor(), qPrintable(QString::number(timer.elapsed())));
    }

    void catastrophicPatternDoesNotHang() {
        // (a+)+b on a long line of a's: exponential for a backtracking engine without limits.
        const QByteArray text = QByteArray(100000, 'a') + "\n";
        const TextSearch s = make(QStringLiteral("(a+)+b"), {true, true, false});
        QElapsedTimer timer;
        timer.start();
        QVERIFY(!s.findForward(text, 0));
        QVERIFY2(timer.elapsed() < 5000 * benchFactor(), qPrintable(QString::number(timer.elapsed())));
    }

    void detectIndentation_data() {
        QTest::addColumn<QByteArray>("text");
        QTest::addColumn<int>("result");  // -1: nothing, 0: tabs, n: n spaces
        QTest::newRow("none") << QByteArray("a\nb\nc\n") << -1;
        QTest::newRow("tabs") << QByteArray("a {\n\tb\n\t\tc\n\t}\n") << 0;
        QTest::newRow("two") << QByteArray("a:\n  b:\n    c\n  d\ne\n") << 2;
        QTest::newRow("four") << QByteArray("def f():\n    if x:\n        y\n    return\n") << 4;
        QTest::newRow("three") << QByteArray("a\n   b\n      c\n   d\n") << 3;
        QTest::newRow("eight") << QByteArray("a\n        b\nc\n        d\n") << 8;
        // C block comments (" * ") and blank lines do not count.
        QTest::newRow("block comment") << QByteArray("/**\n * doc\n * more\n */\nint f() {\n    return 0;\n}\n") << 4;
        QTest::newRow("blank lines") << QByteArray("a\n    b\n\n    \n    c\nd\n") << 4;
        // Mostly tabs, a few lines with spaces: tabs.
        QTest::newRow("mixed") << QByteArray("a\n\tb\n\tc\n\td\n  e\n") << 0;
        // Alignment of one space next to real levels: the levels win.
        QTest::newRow("alignment") << QByteArray("f(a,\n  b)\n{\n  x\n   y\n  z\n}\n") << 2;
        QTest::newRow("only first line indented") << QByteArray("    a\nb\n") << 4;
        QTest::newRow("crlf leftovers") << QByteArray("a\r\n    b\r\n") << 4;
    }

    void detectIndentation() {
        QFETCH(QByteArray, text);
        QFETCH(int, result);
        const auto found = plumacode::detectIndentation(text);
        if (result < 0) {
            QVERIFY(!found);
            return;
        }
        QVERIFY(found);
        QCOMPARE(found->tabs, result == 0);
        if (result > 0) QCOMPARE(found->width, result);
    }

    void detectIndentationReadsOnlyTheStart() {
        QByteArray text = "a\n";
        for (int i = 0; i < 1000; ++i) text += "  x\n";  // 2 spaces in the first 1000 lines
        for (int i = 0; i < 5000; ++i) text += "\ty\n";  // tabs after them
        const auto found = plumacode::detectIndentation(text);
        QVERIFY(found && !found->tabs);
        QCOMPARE(found->width, 2);
    }

    void commentMarkers() {
        auto line = [](const char* file) { return QString::fromLatin1(LanguageRegistry::forPath(QString::fromLatin1(file)).lineComment); };
        auto block = [](const char* file) {
            const Language l = LanguageRegistry::forPath(QString::fromLatin1(file));
            return QString::fromLatin1(l.blockCommentStart) + u' ' + QString::fromLatin1(l.blockCommentEnd);
        };
        for (const char* f : {"a.c", "a.cpp", "a.js", "a.ts", "a.java", "a.go", "a.rs", "a.jsonc"}) QCOMPARE(line(f), QStringLiteral("//"));
        for (const char* f : {"a.py", "a.sh", "a.yaml", "a.toml"}) QCOMPARE(line(f), QStringLiteral("#"));
        QCOMPARE(line("a.sql"), QStringLiteral("--"));
        for (const char* f : {"a.html", "a.xml", "a.md"}) {
            QVERIFY(LanguageRegistry::forPath(QString::fromLatin1(f)).lineComment == nullptr);
            QCOMPARE(block(f), QStringLiteral("<!-- -->"));
        }
        QCOMPARE(block("a.css"), QStringLiteral("/* */"));
        QVERIFY(LanguageRegistry::plainText().lineComment == nullptr);
        QVERIFY(LanguageRegistry::plainText().blockCommentStart == nullptr);
    }

    void shebang_data() {
        QTest::addColumn<QString>("path");
        QTest::addColumn<QByteArray>("firstLine");
        QTest::addColumn<QString>("language");
        QTest::newRow("bash") << "deploy" << QByteArray("#!/bin/bash") << "Shell";
        QTest::newRow("sh") << "run" << QByteArray("#!/bin/sh -e") << "Shell";
        QTest::newRow("env python") << "tool" << QByteArray("#!/usr/bin/env python3") << "Python";
        QTest::newRow("env -S") << "tool" << QByteArray("#!/usr/bin/env -S python3.12 -u") << "Python";
        QTest::newRow("node") << "cli" << QByteArray("#! /usr/bin/env node") << "JavaScript";
        QTest::newRow("unknown") << "x" << QByteArray("#!/usr/bin/perl") << "Plain Text";
        QTest::newRow("bare env") << "x" << QByteArray("#!/usr/bin/env") << "Plain Text";
        QTest::newRow("no shebang") << "x" << QByteArray("python") << "Plain Text";
        // The extension wins over the shebang.
        QTest::newRow("extension") << "x.rb.txt" << QByteArray("#!/bin/bash") << "Shell";
        QTest::newRow("known extension") << "x.py" << QByteArray("#!/bin/bash") << "Python";
        QTest::newRow("dot file") << "/home/u/.zshrc" << QByteArray("export A=1") << "Shell";
    }

    void shebang() {
        QFETCH(QString, path);
        QFETCH(QByteArray, firstLine);
        QFETCH(QString, language);
        QCOMPARE(LanguageRegistry::forFile(path, firstLine).name, language);
    }
};

QTEST_GUILESS_MAIN(TestTextSearch)
#include "tst_textsearch.moc"

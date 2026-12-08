// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// JS-03: formatting and minifying JSON moves only whitespace.

#include <QElapsedTimer>
#include <QTest>

#include "core/JsonFormat.h"

using plumacode::json::format;
using plumacode::json::FormatOptions;

namespace {

QByteArray formatted(const QByteArray& json, QByteArray indent = "  ") {
    const auto result = format(json, FormatOptions{false, indent});
    return result.text.value_or("<" + result.error.toUtf8() + ">");
}

QByteArray minified(const QByteArray& json) {
    const auto result = format(json, FormatOptions{true});
    return result.text.value_or("<" + result.error.toUtf8() + ">");
}

// Everything but whitespace outside strings, in order.
QByteArray tokens(const QByteArray& json) {
    QByteArray out;
    bool string = false;
    for (qsizetype i = 0; i < json.size(); ++i) {
        const char c = json[i];
        if (string) {
            out += c;
            if (c == '\\') out += json[++i];
            else if (c == '"') string = false;
        } else if (c == '"') {
            out += c;
            string = true;
        } else if (c != ' ' && c != '\n' && c != '\t' && c != '\r') {
            out += c;
        }
    }
    return out;
}

}  // namespace

class TestJsonFormat : public QObject {
    Q_OBJECT

private slots:
    void formats();
    void minifies();
    void stringsAsTheyAre();
    void emptyContainers();
    void jsonLines();
    void comments();
    void wordsKeptApart();
    void refusesUnbalanced();
    void roundTrip();
    void speed();
    void cancels();
};

void TestJsonFormat::formats() {
    QCOMPARE(formatted("{\"a\":1,\"b\":[true,null,{\"c\":\"d\"}]}"),
             QByteArray("{\n  \"a\": 1,\n  \"b\": [\n    true,\n    null,\n    {\n      \"c\": \"d\"\n    }\n  ]\n}\n"));
    QCOMPARE(formatted("[1,2]", "\t"), QByteArray("[\n\t1,\n\t2\n]\n"));
}

void TestJsonFormat::minifies() {
    QCOMPARE(minified("{\n  \"a\": 1,\n  \"b\": [ true , null ]\n}\n"), QByteArray("{\"a\":1,\"b\":[true,null]}" "\n"));
    QCOMPARE(minified("[1, 2]"), QByteArray("[1,2]"));
}

// Spaces, brackets, colons and escaped quotes inside strings are part of them.
void TestJsonFormat::stringsAsTheyAre() {
    const QByteArray json = "{\"k {x}\":\"a, b: [c] \\\"q\\\" \\\\\",\"u\":\"\\u00f1 \xC3\xB1\"}";
    QCOMPARE(minified(json), json);
    QCOMPARE(formatted(json), QByteArray("{\n  \"k {x}\": \"a, b: [c] \\\"q\\\" \\\\\",\n  \"u\": \"\\u00f1 \xC3\xB1\"\n}\n"));
}

void TestJsonFormat::emptyContainers() {
    QCOMPARE(formatted("{\"a\":{},\"b\":[ ]}"), QByteArray("{\n  \"a\": {},\n  \"b\": []\n}\n"));
}

// One value per line (JSON Lines) stays so, formatted or minified.
void TestJsonFormat::jsonLines() {
    QCOMPARE(minified("{\"a\": 1}\n{\"a\": 2}\n"), QByteArray("{\"a\":1}\n{\"a\":2}\n"));
    QCOMPARE(formatted("{\"a\":1}\n[2]"), QByteArray("{\n  \"a\": 1\n}\n[\n  2\n]\n"));
}

// JSONC: a line comment keeps its line end (or what follows would be inside it).
void TestJsonFormat::comments() {
    QCOMPARE(minified("{ // note\n \"a\": 1 /* b */ }"), QByteArray("{// note\n\"a\":1/* b */}"));
    QCOMPARE(formatted("[1, // one\n2]"), QByteArray("[\n  1,\n  // one\n  2\n]\n"));
    QCOMPARE(minified("[1 // one\n]"), QByteArray("[1// one\n]"));
}

// What is not JSON is kept too: two words do not become one.
void TestJsonFormat::wordsKeptApart() {
    QCOMPARE(minified("[1 2, nul l]"), QByteArray("[1 2,nul l]"));
}

void TestJsonFormat::refusesUnbalanced() {
    QVERIFY(!format("[1, 2", FormatOptions{}).text);
    QVERIFY(format("[1, 2", FormatOptions{}).error.contains(u"not closed"));
    QVERIFY(!format("[1, 2]]", FormatOptions{}).text);
    QVERIFY(format("[1, 2]]", FormatOptions{}).error.contains(u"line 1"));
    QVERIFY(!format("[\"a\n\"]", FormatOptions{}).text);
    QVERIFY(format("{\n\"a\": \"b}", FormatOptions{}).error.contains(u"line 2"));
}

// Formatting and minifying keep every token, and each undoes the other's layout.
void TestJsonFormat::roundTrip() {
    QByteArray json = "[";
    for (int i = 0; i < 2000; ++i)
        json += "{\"id\":" + QByteArray::number(i) + ",\"s\":\"a {b} \\\"c\\\" [d]\",\"n\":[1.5e-3,-2,true,null,{}],\"o\":{\"p\":[]}},";
    json += "{}]";
    const QByteArray pretty = formatted(json);
    QCOMPARE(tokens(pretty), tokens(json));
    QCOMPARE(minified(pretty), json + "\n");  // the line end at the end stays
    QCOMPARE(formatted(minified(pretty)), pretty);
}

// How fast, reported (PLUMACODE_JSON_MB, default 32).
void TestJsonFormat::speed() {
    qint64 mb = qEnvironmentVariable("PLUMACODE_JSON_MB").toLongLong();
    if (mb <= 0) mb = 32;
    QByteArray json = "[";
    json.reserve(mb << 20);
    while (json.size() < (mb << 20)) json += "{\"id\":12345,\"name\":\"\\u00f1and\\u00fa {x}\",\"ok\":true,\"tags\":[1,2.5,null,\"x\"]},";
    json += "{}]";
    QElapsedTimer clock;
    clock.start();
    const auto pretty = format(json, FormatOptions{});
    const qint64 formatting = clock.restart();
    const auto back = format(*pretty.text, FormatOptions{true});
    const qint64 minifying = clock.elapsed();
    QVERIFY(back.text);
    qInfo("%lld MB: formatted in %lld ms (%lld MB), minified in %lld ms", mb, formatting, qint64(pretty.text->size() >> 20), minifying);
}

void TestJsonFormat::cancels() {
    QByteArray json = "[";
    while (json.size() < (9 << 20)) json += "{\"a\": [1, 2, 3], \"b\": \"text\"},";
    json += "{}]";
    int calls = 0;
    const auto result = format(json, FormatOptions{}, [&calls](qsizetype read) {
        ++calls;
        return read < (8 << 20);
    });
    QVERIFY(!result.text);
    QVERIFY(result.error.isEmpty());
    QCOMPARE(calls, 2);
}

QTEST_MAIN(TestJsonFormat)
#include "tst_jsonformat.moc"

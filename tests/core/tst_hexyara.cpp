// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// HX-27: YARA rules: strings of every kind with their modifiers, conditions, and errors that say
// the line.

#include <QTest>

#include "core/HexYara.h"

using namespace plumacode::yara;

namespace {

std::vector<RuleResult> run(const QString& rules, const QByteArray& data) {
    Error error;
    const std::optional<Rules> r = Rules::compile(rules, &error);
    if (!r) qWarning() << "line" << error.line << error.message;
    return r ? *r->scan(data) : std::vector<RuleResult>{};
}

bool matches(const QString& condition, const QByteArray& data, const QString& strings = {}) {
    const auto r = run(QStringLiteral("rule t { strings: %1 condition: %2 }").arg(strings, condition), data);
    return !r.empty() && r[0].matched;
}

}  // namespace

class TestHexYara : public QObject {
    Q_OBJECT

private slots:
    void strings() {
        static const char raw[] = "MZ\x90\0" "Hello, World! hello\0w\0o\0r\0l\0d\0 helloworld";
        const QByteArray data(raw, sizeof raw - 1);
        // Comments in the rules, written so that moc does not take them for its own.
        const QString slash = QStringLiteral("/");
        const QString rules = slash + slash + QStringLiteral(" A comment.") + QStringLiteral("\n"
                                         "            rule Strings : demo test {\n"
                                         "                meta:\n"
                                         "                    author = \"PlumaCode\"\n"
                                         "                    version = 2\n"
                                         "                strings:\n"
                                         "                    $mz = { 4D 5A ?? 00 }\n"
                                         "                    $hello = \"hello\" nocase\n"
                                         "                    $wide = \"world\" wide\n"
                                         "                    $word = \"hello\" fullword\n"
                                         "                    $re = /W[a-z]+d/\n"
                                         "                    ") + slash + QStringLiteral("* A jump and alternatives. *") + slash + QStringLiteral("\n"
                                         "                    $jump = { 48 65 [3-5] 2C ( 20 | 21 ) 57 }\n"
                                         "                condition:\n"
                                         "                    $mz at 0 and #hello == 3 and $wide and #word == 1 and $re and $jump\n"
                                         "            }");
        const auto r = run(rules, data);
        QCOMPARE(r.size(), size_t(1));
        QVERIFY(r[0].matched);
        QCOMPARE(r[0].tags, QStringList({QStringLiteral("demo"), QStringLiteral("test")}));
        QCOMPARE(r[0].meta.value(QStringLiteral("author")), QStringLiteral("PlumaCode"));
        QCOMPARE(r[0].meta.value(QStringLiteral("version")), QStringLiteral("2"));
        QCOMPARE(r[0].matches.front().id, QStringLiteral("$mz"));
        QCOMPARE(r[0].matches.front().offset, 0);
        auto find = [&](const QString& id) {
            for (const StringMatch& m : r[0].matches)
                if (m.id == id) return m;
            return StringMatch{};
        };
        QCOMPARE(find(QStringLiteral("$wide")).length, 10);
        QCOMPARE(find(QStringLiteral("$wide")).offset, qint64(data.indexOf(QByteArray("w\0o", 3))));
        QCOMPARE(find(QStringLiteral("$re")).offset, 11);
        QCOMPARE(find(QStringLiteral("$jump")).offset, 4);

        // Nibble wildcards, escapes, ascii and wide together, overlapping matches.
        QVERIFY(matches(QStringLiteral("$a"), "\x4D\x5A", QStringLiteral("$a = { 4? ?A }")));
        QVERIFY(!matches(QStringLiteral("$a"), "\x5D\x5A", QStringLiteral("$a = { 4? ?A }")));
        QVERIFY(matches(QStringLiteral("$a"), QByteArray("a\"b\\\n\x01", 6), QStringLiteral("$a = \"a\\\"b\\\\\\n\\x01\"")));
        QVERIFY(matches(QStringLiteral("#a == 2"), QByteArray("ab a\0b\0", 8), QStringLiteral("$a = \"ab\" ascii wide")));
        QVERIFY(matches(QStringLiteral("#a == 3"), "aaaa", QStringLiteral("$a = \"aa\"")));
        QVERIFY(matches(QStringLiteral("$a"), "xHELLOy", QStringLiteral("$a = /hello/i")));
        QVERIFY(matches(QStringLiteral("$a"), "a\nb", QStringLiteral("$a = /a.b/s")));
        QVERIFY(!matches(QStringLiteral("$a"), "a\nb", QStringLiteral("$a = /a.b/")));
    }

    void conditions() {
        const QByteArray data = QByteArray::fromHex("4D5A900003000000") + QByteArray(100, 'x') + "abc" + QByteArray(10, 'x') + "abc";
        const QString s = QStringLiteral("$a = \"abc\" $b = \"zzz\" $c1 = \"xx\" $c2 = \"MZ\"");
        QVERIFY(matches(QStringLiteral("uint16(0) == 0x5A4D and uint16be(0) == 0x4D5A and uint32(4) == 3"), data, s));
        QVERIFY(matches(QStringLiteral("int8(2) == -112 and uint8(2) == 144"), data, s));
        QVERIFY(matches(QStringLiteral("filesize == 124 and filesize < 1KB and filesize < 1MB"), data, s));
        QVERIFY(matches(QStringLiteral("#a == 2 and @a[1] == 108 and @a[2] == 121 and !a[1] == 3"), data, s));
        QVERIFY(matches(QStringLiteral("$a in (100..110) and not $a in (0..10) and #a in (0..200) == 2"), data, s));
        QVERIFY(matches(QStringLiteral("any of them and 3 of them and not all of them"), data, s));
        QVERIFY(matches(QStringLiteral("all of ($c*) and none of ($b) and any of ($a, $b)"), data, s));
        QVERIFY(matches(QStringLiteral("(1 + 2) * 3 == 9 and 7 \\ 2 == 3 and 7 % 2 == 1 and (0xF0 | 0x0F) == 0xFF and (6 & 3) == 2"), data, s));
        QVERIFY(matches(QStringLiteral("1 << 4 == 16 and -5 < 0 and ~0 == -1 and true and not false"), data, s));
        // Out of the file: undefined, so false (not an error).
        QVERIFY(!matches(QStringLiteral("uint32(1000) == 0"), data, s));
        QVERIFY(!matches(QStringLiteral("@a[5] == 0"), data, s));
        // Earlier rules by name.
        const auto r = run(QStringLiteral("rule a { condition: filesize > 10 } rule b { condition: a and not c } "
                                          "private rule c { condition: false }"),
                           data);
        QVERIFY(r.empty());  // "c" is used before it is defined
        const auto ok = run(QStringLiteral("rule a { condition: filesize > 10 } global rule c { condition: false } "
                                           "rule b { condition: a and not c }"),
                            data);
        QCOMPARE(ok.size(), size_t(3));
        QVERIFY(ok[0].matched && !ok[1].matched && ok[2].matched);
    }

    void errors() {
        auto error = [](const QString& rules) {
            Error e;
            const bool ok = Rules::compile(rules, &e).has_value();
            return ok ? Error{-1, {}} : e;
        };
        QCOMPARE(error(QStringLiteral("rule a {\n  strings:\n    $a = \"x\"\n  condition:\n    $b\n}")).line, 5);
        QVERIFY(error(QStringLiteral("rule a {\n  strings:\n    $a = \"x\"\n  condition:\n    $b\n}")).message.contains(QStringLiteral("$b")));
        QCOMPARE(error(QStringLiteral("import \"pe\"\nrule a { condition: true }")).line, 1);
        QCOMPARE(error(QStringLiteral("rule a { strings: $a = { 4G } condition: $a }")).line, 1);
        QVERIFY(error(QStringLiteral("rule a { strings: $a = \"x\" xor condition: $a }")).message.contains(QStringLiteral("xor")));
        QVERIFY(error(QStringLiteral("rule a { strings: $a = /(/ condition: $a }")).line > 0);
        QVERIFY(error(QStringLiteral("rule a { condition: true } rule a { condition: true }")).line > 0);
        QVERIFY(error(QStringLiteral("rule a { strings: $a = \"x\" }")).line > 0);  // no condition
        QVERIFY(error(QStringLiteral("")).line > 0);
        QVERIFY(error(QStringLiteral("rule a { condition: entrypoint == 0 }")).message.contains(QStringLiteral("entrypoint")));
        QCOMPARE(error(QStringLiteral("rule a { condition: true }")).line, -1);
        // Cancelled.
        const auto rules = Rules::compile(QStringLiteral("rule a { strings: $a = \"x\" condition: $a }"));
        QVERIFY(rules);
        QCOMPARE(rules->scan("xx", [](int) { return false; }), std::nullopt);
        QCOMPARE(rules->count(), 1);
    }
};

QTEST_GUILESS_MAIN(TestHexYara)
#include "tst_hexyara.moc"

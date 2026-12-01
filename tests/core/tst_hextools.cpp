// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// HX-11, HX-13, HX-14, HX-15: the hex editor's tools: the inspector's values both ways,
// checksums against known ones, the operations on bytes, and bytes as code.
// HX-18, HX-19: the text column's encodings, and hex patterns with wildcards. HX-20: histogram,
// entropy and its map, strings.

#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QRandomGenerator>
#include <QTest>

#include "core/ByteBuffer.h"
#include "core/HexTools.h"

using namespace plumacode;
using namespace plumacode::hextools;

class TestHexTools : public QObject {
    Q_OBJECT

private slots:
    void integers() {
        const QByteArray b = QByteArray::fromHex("FEFF3412785634120000");
        QCOMPARE(*formatValue(Value::Int8, b, false), QStringLiteral("-2"));
        QCOMPARE(*formatValue(Value::UInt8, b, false), QStringLiteral("254"));
        QCOMPARE(*formatValue(Value::Binary, b, false), QStringLiteral("11111110"));
        QCOMPARE(*formatValue(Value::Int16, b, false), QStringLiteral("-2"));  // FFFE
        QCOMPARE(*formatValue(Value::UInt16, b, false), QStringLiteral("65534"));
        QCOMPARE(*formatValue(Value::UInt16, b, true), QStringLiteral("65279"));  // FEFF
        QCOMPARE(*formatValue(Value::UInt32, b.mid(2), false), QStringLiteral("1450709556"));  // 0x56781234
        QCOMPARE(*formatValue(Value::UInt32, QByteArray::fromHex("78563412"), false), QStringLiteral("305419896"));
        QCOMPARE(*formatValue(Value::UInt32, QByteArray::fromHex("12345678"), true), QStringLiteral("305419896"));
        QCOMPARE(*formatValue(Value::Int64, QByteArray(8, char(0xFF)), false), QStringLiteral("-1"));
        QCOMPARE(*formatValue(Value::UInt64, QByteArray(8, char(0xFF)), false), QStringLiteral("18446744073709551615"));
        // Too few bytes.
        QVERIFY(!formatValue(Value::UInt32, QByteArray("abc"), false));

        // And back.
        QCOMPARE(*parseValue(Value::Int8, QStringLiteral("-2"), false), QByteArray::fromHex("FE"));
        QCOMPARE(*parseValue(Value::UInt16, QStringLiteral("65279"), true), QByteArray::fromHex("FEFF"));
        QCOMPARE(*parseValue(Value::UInt16, QStringLiteral("65279"), false), QByteArray::fromHex("FFFE"));
        QCOMPARE(*parseValue(Value::Int32, QStringLiteral("0x12345678"), false), QByteArray::fromHex("78563412"));
        QCOMPARE(*parseValue(Value::Int64, QStringLiteral("-1"), true), QByteArray(8, char(0xFF)));
        QCOMPARE(*parseValue(Value::UInt64, QStringLiteral("18446744073709551615"), true), QByteArray(8, char(0xFF)));
        QCOMPARE(*parseValue(Value::Binary, QStringLiteral("101"), false), QByteArray::fromHex("05"));
        // Out of range, or not numbers.
        QVERIFY(!parseValue(Value::Int8, QStringLiteral("128"), false));
        QVERIFY(!parseValue(Value::Int8, QStringLiteral("-129"), false));
        QVERIFY(parseValue(Value::Int8, QStringLiteral("-128"), false));
        QVERIFY(!parseValue(Value::UInt8, QStringLiteral("256"), false));
        QVERIFY(!parseValue(Value::UInt8, QStringLiteral("-1"), false));
        QVERIFY(!parseValue(Value::UInt16, QStringLiteral("0x10000"), false));
        QVERIFY(!parseValue(Value::Int32, QStringLiteral("twelve"), false));
        QVERIFY(!parseValue(Value::Binary, QStringLiteral("102"), false));
        QVERIFY(!parseValue(Value::Binary, QStringLiteral("111111111"), false));
    }

    void floats() {
        const QByteArray one = QByteArray::fromHex("0000803F");  // 1.0f, little endian
        QCOMPARE(*formatValue(Value::Float32, one, false), QStringLiteral("1"));
        QCOMPARE(*formatValue(Value::Float64, QByteArray::fromHex("400921FB54442D18"), true), QStringLiteral("3.1415926535897931"));
        QCOMPARE(*parseValue(Value::Float32, QStringLiteral("1"), false), one);
        QCOMPARE(*parseValue(Value::Float32, QStringLiteral("-2.5"), true), QByteArray::fromHex("C0200000"));
        QCOMPARE(*parseValue(Value::Float64, QStringLiteral("3.1415926535897931"), true), QByteArray::fromHex("400921FB54442D18"));
        QVERIFY(!parseValue(Value::Float32, QStringLiteral("1e300"), false));
        QVERIFY(!parseValue(Value::Float64, QStringLiteral("pi"), false));
    }

    void characters() {
        QCOMPARE(*formatValue(Value::Utf8, QByteArray("A\x01"), false), QStringLiteral("A  U+0041"));
        QCOMPARE(*formatValue(Value::Utf8, QByteArray("\xC3\xA9xyz"), false), QStringLiteral("é  U+00E9"));
        QCOMPARE(*formatValue(Value::Utf8, QByteArray("\n"), false), QStringLiteral("U+000A"));
        QCOMPARE(valueLength(Value::Utf8, QByteArray("\xE2\x82\xAC")), 3);
        QVERIFY(!formatValue(Value::Utf8, QByteArray("\xC3"), false));       // cut short
        QVERIFY(!formatValue(Value::Utf8, QByteArray("\x80" "abc"), false));  // a continuation byte
        QCOMPARE(*parseValue(Value::Utf8, QStringLiteral("€"), false), QByteArray("\xE2\x82\xAC"));
        QCOMPARE(*parseValue(Value::Utf8, QStringLiteral("U+00E9"), false), QByteArray("\xC3\xA9"));
        QCOMPARE(*parseValue(Value::Utf8, QStringLiteral(" "), false), QByteArray(" "));
        QVERIFY(!parseValue(Value::Utf8, QStringLiteral("ab"), false));
        QVERIFY(!parseValue(Value::Utf8, QStringLiteral("U+D800"), false));
    }

    void dates() {
        // 2026-11-26 10:00:00 UTC is 1795687200.
        const QByteArray le = *parseValue(Value::UInt32, QStringLiteral("1795687200"), false);
        QCOMPARE(*formatValue(Value::UnixTime32, le, false), QStringLiteral("2026-11-26 10:00:00 UTC"));
        QCOMPARE(*parseValue(Value::UnixTime32, QStringLiteral("2026-11-26 10:00:00 UTC"), false), le);
        QCOMPARE(*parseValue(Value::UnixTime32, QStringLiteral("2026-11-26T10:00:00Z"), false), le);
        QCOMPARE(*parseValue(Value::UnixTime32, QStringLiteral("1795687200"), false), le);
        QCOMPARE(*formatValue(Value::UnixTime64, *parseValue(Value::Int64, QStringLiteral("-86400"), true), true),
                 QStringLiteral("1969-12-31 00:00:00 UTC"));
        QVERIFY(!parseValue(Value::UnixTime32, QStringLiteral("2100-01-01"), false));  // past 2038
        QVERIFY(parseValue(Value::UnixTime64, QStringLiteral("2100-01-01"), false));
        QVERIFY(!formatValue(Value::UnixTime64, QByteArray(8, char(0x7F)), true));  // no such year
    }

    void checksumsOfKnownInputs() {
        QCOMPARE(crc32("123456789"), 0xCBF43926u);
        QCOMPARE(crc32("6789", crc32("12345")), 0xCBF43926u);  // in pieces
        const ByteBuffer b(QByteArray("The quick brown fox jumps over the lazy dog"));
        const std::vector<QString> sums = *checksums(b, 0, b.size());
        QCOMPARE(sums.size(), allChecksums().size());
        QCOMPARE(sums[0], QStringLiteral("414fa339"));
        QCOMPARE(sums[1], QStringLiteral("9e107d9d372bb6826bd81d3542a419d6"));
        QCOMPARE(sums[2], QStringLiteral("2fd4e1c67a2d28fced849ee1bb76e7391b93eb12"));
        QCOMPARE(sums[3], QStringLiteral("d7a8fbb307d7809469ca9abcb0082e4f8d5651e46d3cdb762d02d0bf37c9e592"));
        QVERIFY(sums[4].startsWith(QStringLiteral("07e547d9586f6a73f73fbac0435ed76951218fb7d0c8d788a309d785436bbb64")));
        // A part: "quick".
        QCOMPARE((*checksums(b, 4, 9))[1], QString::fromLatin1(QCryptographicHash::hash("quick", QCryptographicHash::Md5).toHex()));
        // Of nothing.
        QCOMPARE((*checksums(b, 3, 3))[0], QStringLiteral("00000000"));
    }

    void checksumsInBlocksAndCancelled() {
        QByteArray big(3 * (1 << 20) + 5, '\0');
        for (qsizetype i = 0; i < big.size(); ++i) big[i] = char(i * 7);
        const ByteBuffer b(big);
        QList<qint64> done;
        const auto sums = checksums(b, 0, b.size(), [&](qint64 n) {
            done.append(n);
            return true;
        });
        QVERIFY(sums);
        QCOMPARE(done.size(), 4);
        QCOMPARE(done.last(), big.size());
        QCOMPARE((*sums)[3], QString::fromLatin1(QCryptographicHash::hash(big, QCryptographicHash::Sha256).toHex()));
        QCOMPARE((*sums)[0], QStringLiteral("%1").arg(crc32(big), 8, 16, QLatin1Char('0')));
        QVERIFY(!checksums(b, 0, b.size(), [](qint64) { return false; }));
    }

    void operations() {
        const QByteArray b = QByteArray::fromHex("0F F0 55 AA");
        QCOMPARE(apply(Operation::Xor, b, QByteArray::fromHex("FF")), QByteArray::fromHex("F0 0F AA 55"));
        QCOMPARE(apply(Operation::Xor, b, QByteArray::fromHex("FF 00")), QByteArray::fromHex("F0 F0 AA AA"));
        QCOMPARE(apply(Operation::And, b, QByteArray::fromHex("3C")), QByteArray::fromHex("0C 30 14 28"));
        QCOMPARE(apply(Operation::Or, b, QByteArray::fromHex("01")), QByteArray::fromHex("0F F1 55 AB"));
        QCOMPARE(apply(Operation::Add, b, QByteArray::fromHex("10")), QByteArray::fromHex("1F 00 65 BA"));
        QCOMPARE(apply(Operation::Subtract, b, QByteArray::fromHex("10")), QByteArray::fromHex("FF E0 45 9A"));
        QCOMPARE(fill(QByteArray("ab"), 5), QByteArray("ababa"));
        QCOMPARE(fill(QByteArray("ab"), 0), QByteArray());
        QCOMPARE(reversed(QByteArray("abcd")), QByteArray("dcba"));
        QCOMPARE(*swapped(QByteArray("abcdef"), 2), QByteArray("badcfe"));
        QCOMPARE(*swapped(QByteArray("abcdefgh"), 4), QByteArray("dcbahgfe"));
        QCOMPARE(*swapped(QByteArray("abcdefgh"), 8), QByteArray("hgfedcba"));
        QVERIFY(!swapped(QByteArray("abc"), 2));
    }

    void textColumn() {
        auto texts = [](TextEncoding e, const QByteArray& b, qsizetype from, qsizetype count) {
            QStringList out;
            for (const TextCell& c : textCells(e, b, from, count)) out << (c.printable ? c.text : QStringLiteral("·"));
            return out.join(u'|');
        };
        const QByteArray b("A\xC3\xA9\x01\xE2\x82\xAC\xFFz", 9);
        QCOMPARE(texts(TextEncoding::Ascii, b, 0, 9), QStringLiteral("A|·|·|·|·|·|·|·|z"));
        QCOMPARE(texts(TextEncoding::Latin1, b, 0, 9), QStringLiteral("A|Ã|©|·|â|·|¬|ÿ|z"));
        // UTF-8: the character at its first byte, nothing at the others.
        QCOMPARE(texts(TextEncoding::Utf8, b, 0, 9), QStringLiteral("A|é||·|€|||·|z"));
        // From the middle of a character: its bytes there are blank, as it began before.
        QCOMPARE(texts(TextEncoding::Utf8, b, 5, 4), QStringLiteral("||·|z"));
        QCOMPARE(texts(TextEncoding::Utf8, b, 2, 1), QStringLiteral(""));
        // A character cut short by the end is not one.
        QCOMPARE(texts(TextEncoding::Utf8, QByteArray("\xE2\x82"), 0, 2), QStringLiteral("·|·"));
        // EBCDIC: "Hello" is C8 85 93 93 96.
        QCOMPARE(texts(TextEncoding::Ebcdic, QByteArray::fromHex("C885939396404B00"), 0, 8), QStringLiteral("H|e|l|l|o| |.|·"));

        QCOMPARE(*encodeText(TextEncoding::Ebcdic, QStringLiteral("Hello")), QByteArray::fromHex("C885939396"));
        QCOMPARE(decodeText(TextEncoding::Ebcdic, QByteArray::fromHex("C885939396")), QStringLiteral("Hello"));
        QVERIFY(!encodeText(TextEncoding::Ebcdic, QStringLiteral("€")));
        QCOMPARE(*encodeText(TextEncoding::Latin1, QStringLiteral("é")), QByteArray("\xE9"));
        QVERIFY(!encodeText(TextEncoding::Latin1, QStringLiteral("€")));
        QCOMPARE(*encodeText(TextEncoding::Utf8, QStringLiteral("é")), QByteArray("\xC3\xA9"));
        QCOMPARE(*encodeText(TextEncoding::Ascii, QStringLiteral("é")), QByteArray("\xC3\xA9"));
        QCOMPARE(decodeText(TextEncoding::Ascii, QByteArray("\xE9")), QStringLiteral("é"));  // not UTF-8: Latin-1
        QCOMPARE(decodeText(TextEncoding::Latin1, QByteArray("\xC3\xA9")), QStringLiteral("Ã©"));
        // Every EBCDIC byte has its character, and back.
        for (int i = 0; i < 256; ++i) {
            const QByteArray one(1, char(i));
            QCOMPARE(*encodeText(TextEncoding::Ebcdic, decodeText(TextEncoding::Ebcdic, one)), one);
        }
        for (const TextEncoding e : allTextEncodings()) QCOMPARE(*textEncodingFromId(textEncodingId(e)), e);
        QVERIFY(!textEncodingFromId(QStringLiteral("klingon")));
    }

    void wildcards() {
        const BytePattern p = *parseHexPattern(QStringLiteral("4D ?? 9? 0x?A"));
        QCOMPARE(p.bytes, QByteArray::fromHex("4D00900A"));
        QCOMPARE(p.mask, QByteArray::fromHex("FF00F00F"));
        QVERIFY(p.hasWildcards());
        QVERIFY(!parseHexPattern(QStringLiteral("4D 5A"))->hasWildcards());
        QVERIFY(!parseHexPattern(QStringLiteral("4D ?")));
        QVERIFY(!parseHexPattern(QStringLiteral("4G")));
        QVERIFY(!parseHexPattern(QString()));
    }

    void statistics() {
        const ByteBuffer b(QByteArray("aaaabbbb\0\0", 10));
        const Histogram h = *histogram(b, 0, b.size());
        QCOMPARE(h['a'], 4);
        QCOMPARE(h['b'], 4);
        QCOMPARE(h[0], 2);
        QCOMPARE(*histogram(b, 2, 6), ([] { Histogram x{}; x['a'] = 2; x['b'] = 2; return x; }()));
        // One value: 0 bits; two equally often: 1; all 256: 8.
        QCOMPARE(entropy(*histogram(ByteBuffer(QByteArray(100, 'x')), 0, 100)), 0.0);
        QCOMPARE(entropy(*histogram(b, 0, 8)), 1.0);
        QByteArray all(256 * 4, '\0');
        for (int i = 0; i < all.size(); ++i) all[i] = char(i);
        QCOMPARE(entropy(*histogram(ByteBuffer(all), 0, all.size())), 8.0);
        QCOMPARE(entropy(Histogram{}), 0.0);
        QVERIFY(!histogram(ByteBuffer(all), 0, all.size(), [](qint64) { return false; }));

        // The map: zeros, then every byte value.
        QByteArray mixed(8192, '\0');
        mixed.append(all.repeated(8));
        const std::vector<double> map = entropyMap(ByteBuffer(mixed), 4, 4096);
        QCOMPARE(map.size(), size_t(4));
        QCOMPARE(map[0], 0.0);
        QCOMPARE(map[3], 8.0);
        QVERIFY(entropyMap(ByteBuffer(), 4).empty());
        QCOMPARE(entropyMap(ByteBuffer(QByteArray("ab")), 10).size(), size_t(10));  // more parts than bytes
    }

    void strings() {
        const QByteArray bytes("\x01\x02hello\0ab\0world!\xFF"
                               "w\0i\0d\0e\0\0\0x", 29);
        const ByteBuffer b(bytes);
        const auto ascii = *findStrings(b, 0, b.size(), 4, false, 100);
        QCOMPARE(ascii.size(), size_t(2));
        QCOMPARE(ascii[0].offset, 2);
        QCOMPARE(ascii[0].text, QStringLiteral("hello"));
        QCOMPARE(ascii[1].offset, 11);
        QCOMPARE(ascii[1].length, 6);
        QCOMPARE(ascii[1].text, QStringLiteral("world!"));
        const auto wide = *findStrings(b, 18, b.size(), 4, true, 100);
        QCOMPARE(wide.size(), size_t(1));
        QCOMPARE(wide[0].offset, 18);
        QCOMPARE(wide[0].length, 8);
        QCOMPARE(wide[0].text, QStringLiteral("wide"));
        QVERIFY(wide[0].utf16);
        // Two letters are not enough; the limit stops it.
        QCOMPARE(findStrings(b, 0, b.size(), 2, false, 100)->size(), size_t(3));
        QCOMPARE(findStrings(b, 0, b.size(), 2, false, 1)->size(), size_t(1));
        // Across the blocks it is read in, and a long one keeps 200 characters of text.
        QByteArray big(3 << 20, '\0');
        big.replace((1 << 20) - 3, 6, "abcdef");
        big.replace(2 << 20, 500, QByteArray(500, 'z'));
        const auto across = *findStrings(ByteBuffer(big), 0, big.size(), 4, false, 100);
        QCOMPARE(across.size(), size_t(2));
        QCOMPARE(across[0].offset, (1 << 20) - 3);
        QCOMPARE(across[0].text, QStringLiteral("abcdef"));
        QCOMPARE(across[1].length, 500);
        QCOMPARE(across[1].text.size(), 200);
    }

    // HX-25: the runs cover both files in order, equal runs are equal, and edits stay small.
    void alignment() {
        QRandomGenerator random(20261126);
        auto randomBytes = [&](qsizetype n) {
            QByteArray b(n, Qt::Uninitialized);
            for (char& c : b) c = char(random.bounded(256));
            return b;
        };
        auto check = [](const QByteArray& a, const QByteArray& b, const std::vector<DiffRun>& runs) {
            qint64 x = 0, y = 0;
            for (const DiffRun& r : runs) {
                QCOMPARE(r.aStart, x);
                QCOMPARE(r.bStart, y);
                if (r.kind == DiffRun::Equal) QCOMPARE(a.mid(r.aStart, r.aLength), b.mid(r.bStart, r.bLength));
                if (r.kind == DiffRun::Equal || r.kind == DiffRun::Changed) QCOMPARE(r.aLength, r.bLength);
                if (r.kind == DiffRun::Deleted) QCOMPARE(r.bLength, 0);
                if (r.kind == DiffRun::Inserted) QCOMPARE(r.aLength, 0);
                QVERIFY(r.aLength + r.bLength > 0);
                x += r.aLength;
                y += r.bLength;
            }
            QCOMPARE(x, a.size());
            QCOMPARE(y, b.size());
        };
        auto differing = [](const std::vector<DiffRun>& runs) {
            qint64 n = 0;
            for (const DiffRun& r : runs) n += r.kind == DiffRun::Equal ? 0 : std::max(r.aLength, r.bLength);
            return n;
        };

        const QByteArray a = randomBytes(200000);
        auto runs = alignBytes(a, a);
        QCOMPARE(runs->size(), size_t(1));
        // Bytes inserted at 1000: equal, inserted, equal; not the whole rest.
        QByteArray b = a;
        b.insert(1000, "INSERTED");
        runs = alignBytes(a, b);
        check(a, b, *runs);
        QCOMPARE(runs->size(), size_t(3));
        QCOMPARE((*runs)[1], (DiffRun{DiffRun::Inserted, 1000, 0, 1000, 8}));
        // Deleted, the other way.
        runs = alignBytes(b, a);
        QCOMPARE((*runs)[1], (DiffRun{DiffRun::Deleted, 1000, 8, 1000, 0}));
        // Changed in place.
        b = a;
        b.replace(5000, 4, "XXXX");
        runs = alignBytes(a, b);
        check(a, b, *runs);
        QVERIFY(differing(*runs) <= 4);
        // Many edits of every kind, at random: covered, and the differences about the edits.
        for (int round = 0; round < 20; ++round) {
            QByteArray x = randomBytes(random.bounded(1, 300000));
            QByteArray y = x;
            qint64 edited = 0;
            for (int k = 0; k < 10; ++k) {
                const qsizetype at = random.bounded(int(y.size()) + 1);
                const int n = random.bounded(1, 200);
                switch (random.bounded(3)) {
                case 0: y.insert(at, randomBytes(n)); break;
                case 1: y.remove(at, n); break;
                default: y.replace(at, n, randomBytes(n)); break;
                }
                edited += 2 * n;
            }
            runs = alignBytes(x, y);
            check(x, y, *runs);
            QVERIFY2(differing(*runs) <= edited + 64 * 10, qPrintable(QString::number(differing(*runs))));
        }
        // Small and repetitive: byte by byte.
        runs = alignBytes("abcabcabc", "abcXabcabcY");
        check("abcabcabc", "abcXabcabcY", *runs);
        QCOMPARE(differing(*runs), 2);
        // Nothing in common: changed, the rest only in one.
        runs = alignBytes(QByteArray(10000, 'a'), QByteArray(12000, 'b'));
        check(QByteArray(10000, 'a'), QByteArray(12000, 'b'), *runs);
        QCOMPARE(differing(*runs), 12000);
        QCOMPARE(alignBytes({}, "abc")->size(), size_t(1));
        // Cancelled.
        const QByteArray big = randomBytes(4 << 20);
        QCOMPARE(alignBytes(big, randomBytes(4 << 20), [](qint64) { return false; }), std::nullopt);
    }

    // HX-25: 32 MB with a hundred edits aligns in well under the time a person waits.
    void alignmentSpeed() {
        QRandomGenerator random(7);
        QByteArray a(32 << 20, Qt::Uninitialized);
        for (char& c : a) c = char(random.bounded(256));
        QByteArray b = a;
        for (int k = 0; k < 100; ++k) {
            const qsizetype at = random.bounded(int(b.size()));
            if (k % 2) b.insert(at, QByteArray(random.bounded(1, 500), 'x'));
            else b.remove(at, random.bounded(1, 500));
        }
        QElapsedTimer t;
        t.start();
        const auto runs = alignBytes(a, b);
        const qint64 ms = t.elapsed();
        qInfo("aligned 32 MB in %lld ms, %zu runs", ms, runs->size());
        QVERIFY(runs->size() < 1000);
        QVERIFY2(ms < 20000, qPrintable(QString::number(ms)));
    }

    void asCode() {
        const QByteArray b("MZ\x90\0\"\\\n", 7);
        QCOMPARE(codeText(CodeFormat::Hex, b), QStringLiteral("4D5A9000225C0A"));
        QCOMPARE(codeText(CodeFormat::Base64, b), QString::fromLatin1(b.toBase64()));
        QCOMPARE(codeText(CodeFormat::C, QByteArray("MZ")), QStringLiteral("unsigned char data[2] = {\n    0x4D, 0x5A\n};"));
        QCOMPARE(codeText(CodeFormat::C, QByteArray(13, 'A')).count(u'\n'), 3);  // 12 a line
        QCOMPARE(codeText(CodeFormat::Python, b), QStringLiteral("b\"MZ\\x90\\x00\\\"\\\\\\n\""));
        QCOMPARE(codeText(CodeFormat::Escaped, b), QStringLiteral("\"MZ\\x90\\x00\\\"\\\\\\n\""));
        // In C, a hex digit after "\x00" would be part of it: escaped as well.
        QCOMPARE(codeText(CodeFormat::Escaped, QByteArray("\0AZ", 3)), QStringLiteral("\"\\x00\\x41Z\""));
        QCOMPARE(codeText(CodeFormat::Python, QByteArray("\0AZ", 3)), QStringLiteral("b\"\\x00AZ\""));
    }
};

QTEST_GUILESS_MAIN(TestHexTools)
#include "tst_hextools.moc"

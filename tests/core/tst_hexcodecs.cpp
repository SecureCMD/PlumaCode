// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD
//
// HX-28: decompressing and decoding, compressing and encoding. HX-33: IPS and BPS patches.
// HX-29: XOR keys.

#include <QRandomGenerator>
#include <QTest>

#include "core/ByteBuffer.h"
#include "core/HexCodecs.h"
#include "core/HexPatches.h"
#include "core/HexTools.h"

using namespace plumacode;
using codecs::Codec;

class TestHexCodecs : public QObject {
    Q_OBJECT

private slots:
    // What other programs (Python's zlib, gzip and lzma) made, read back.
    void decodesKnownData() {
        const QByteArray text("hello hello hello PlumaCode");
        const std::pair<Codec, const char*> known[] = {
            {Codec::Zlib, "789ccb48cdc9c957c8402203724a73139df35352018dac0a17"},
            {Codec::Deflate, "cb48cdc9c957c8402203724a73139df3535201"},
            {Codec::Gzip, "1f8b08000000000002ffcb48cdc9c957c8402203724a73139df3535201ec4ffe8b1b000000"},
            {Codec::Xz, "fd377a585a000004e6d6b4460200210116000000742fe5a3e0001a00155d00341949ee8de95095dd6e14715b4b59adf79c01"
                        "53d000000000ef2c2f93823711230001311b757bbe6c1fb6f37d010000000004595a"},
            {Codec::Lzma, "5d00008000ffffffffffffffff00341949ee8de95095dd6e14715b4b59adf7a25f0242fffd1a9000"},
        };
        for (const auto& [codec, hex] : known) {
            const QByteArray data = QByteArray::fromHex(hex);
            const codecs::Result r = codecs::decode(codec, data);
            QVERIFY2(r.ok(), qPrintable(codecs::codecName(codec) + QStringLiteral(": ") + r.error));
            QCOMPARE(r.bytes, text);
            if (codec != Codec::Deflate) QCOMPARE(codecs::detect(data), std::optional(codec));
            // Cut short or damaged: an error, never a crash.
            QVERIFY(!codecs::decode(codec, data.first(data.size() - 5)).ok());
            QByteArray damaged = data;
            damaged[damaged.size() / 2] = char(damaged[damaged.size() / 2] ^ 0x55);
            const codecs::Result bad = codecs::decode(codec, damaged);
            QVERIFY(!bad.ok() || bad.bytes != text);
        }
        QCOMPARE(codecs::decode(Codec::Base64, "aGVs\nbG8=").bytes, QByteArray("hello"));
        QVERIFY(!codecs::decode(Codec::Base64, "a*b").ok());
        QCOMPARE(codecs::decode(Codec::HexText, "0x4D, 0x5A 90:00").bytes, QByteArray::fromHex("4D5A9000"));
        QVERIFY(!codecs::decode(Codec::HexText, "4D5").ok());
        QVERIFY(!codecs::decode(Codec::HexText, "4G").ok());
        QCOMPARE(codecs::detect("plain"), std::nullopt);
    }

    void roundTrips() {
        QByteArray data;
        for (int i = 0; i < 100000; ++i) data.append(char(i % 7 == 0 ? QRandomGenerator::global()->bounded(256) : 'a' + i % 26));
        for (const Codec codec : codecs::allCodecs()) {
            const codecs::Result packed = codecs::encode(codec, data);
            QVERIFY2(packed.ok(), qPrintable(packed.error));
            const codecs::Result back = codecs::decode(codec, packed.bytes);
            QVERIFY2(back.ok(), qPrintable(codecs::codecName(codec) + QStringLiteral(": ") + back.error));
            QCOMPARE(back.bytes, data);
        }
        QCOMPARE(codecs::encode(Codec::HexText, "\x4D\x5A").bytes, QByteArray("4D 5A"));
        // Two gzip members make one file.
        const QByteArray twice = codecs::encode(Codec::Gzip, "ab").bytes + codecs::encode(Codec::Gzip, "cd").bytes;
        QCOMPARE(codecs::decode(Codec::Gzip, twice).bytes, QByteArray("abcd"));
    }

    // A small input that would expand beyond the limit is refused.
    void bombs() {
        const QByteArray zeros(4 << 20, '\0');
        for (const Codec codec : {Codec::Zlib, Codec::Gzip, Codec::Xz}) {
            const codecs::Result packed = codecs::encode(codec, zeros);
            QVERIFY(packed.bytes.size() < 100000);
            const codecs::Result r = codecs::decode(codec, packed.bytes, 1 << 20);
            QVERIFY(!r.ok());
            QVERIFY(r.error.contains(QStringLiteral("512 MB")));
        }
    }

    void ipsPatches() {
        const QByteArray original = QByteArray::fromHex("00112233445566778899AABBCCDDEEFF");
        QByteArray modified = original;
        modified[2] = 'X';
        modified[5] = 'Y';  // close to the first: one record
        modified.append(QByteArray(20, 'Z'));  // run-length
        patches::Result p = patches::create(original, modified, patches::Format::Ips);
        QVERIFY(p.ok());
        QVERIFY(p.bytes.startsWith("PATCH") && p.bytes.endsWith("EOF"));
        QCOMPARE(patches::detect(p.bytes), std::optional(patches::Format::Ips));
        QCOMPARE(patches::apply(original, p.bytes).bytes, modified);
        // Shorter: the truncation extension.
        p = patches::create(original, original.left(10), patches::Format::Ips);
        QCOMPARE(patches::apply(original, p.bytes).bytes, original.left(10));
        // A change at 0x454F46 ("EOF") starts a byte earlier.
        QByteArray big(0x454F50, '\0');
        QByteArray changed = big;
        changed[0x454F46] = 1;
        p = patches::create(big, changed, patches::Format::Ips);
        QVERIFY(!p.bytes.mid(5, 3).startsWith("EOF"));
        QCOMPARE(patches::apply(big, p.bytes).bytes, changed);
        QVERIFY(!patches::create(QByteArray(17 << 20, '\0'), QByteArray(17 << 20, '\1'), patches::Format::Ips).ok());
        QVERIFY(!patches::apply(original, "PATCH\x00\x00").ok());
        QVERIFY(!patches::apply(original, "nothing").ok());
    }

    void bpsPatches() {
        // From a buffer: bytes inserted at the start copy the rest from the original.
        QByteArray original(100000, '\0');
        for (int i = 0; i < original.size(); ++i) original[i] = char(QRandomGenerator::global()->bounded(256));
        ByteBuffer buffer(original);
        buffer.insert(0, "inserted");
        buffer.overwrite(5000, "over");
        buffer.remove(60000, 100);
        patches::Result p = patches::create(buffer, patches::Format::Bps);
        QVERIFY2(p.ok(), qPrintable(p.error));
        QVERIFY(p.bytes.size() < 200);  // not the 100 KB after the insertion
        QCOMPARE(patches::apply(original, p.bytes).bytes, buffer.bytes());
        // From arrays, every random change, both ways; for the wrong original, refused.
        for (int round = 0; round < 50; ++round) {
            QByteArray a(QRandomGenerator::global()->bounded(1, 400), '\0');
            for (char& c : a) c = char(QRandomGenerator::global()->bounded(4));
            QByteArray b = a;
            for (int i = 0; i < 5; ++i) {
                const int at = QRandomGenerator::global()->bounded(int(b.size()));
                b.insert(at, char(QRandomGenerator::global()->bounded(256)));
            }
            b.chop(QRandomGenerator::global()->bounded(3));
            for (const auto format : {patches::Format::Bps, patches::Format::Ips}) {
                p = patches::create(a, b, format);
                QCOMPARE(patches::apply(a, p.bytes).bytes, b);
            }
            ByteBuffer edited(a);
            edited.insert(0, "x");
            edited.remove(qint64(a.size()) / 2, 1);
            p = patches::create(edited, patches::Format::Bps);
            QCOMPARE(patches::apply(a, p.bytes).bytes, edited.bytes());
        }
        p = patches::create(QByteArray("abc"), QByteArray("abd"), patches::Format::Bps);
        const patches::Result wrong = patches::apply(QByteArray("abx"), p.bytes);
        QVERIFY(!wrong.ok());
        QVERIFY(wrong.error.contains(QStringLiteral("CRC")));
        QByteArray damaged = p.bytes;
        damaged[6] = char(damaged[6] ^ 1);
        QVERIFY(!patches::apply(QByteArray("abc"), damaged).ok());
    }

    void xorKeys() {
        const QByteArray text("The quick brown fox jumps over the lazy dog. PlumaCode reads files of any size, "
                              "and the hex editor shows their bytes.");
        auto xored = [](const QByteArray& data, const QByteArray& key) {
            QByteArray out = data;
            for (qsizetype i = 0; i < out.size(); ++i) out[i] = char(out[i] ^ key[i % key.size()]);
            return out;
        };
        const auto single = hextools::singleByteXorKeys(xored(text, "\x5A"), 3);
        QCOMPARE(single.size(), size_t(3));
        QCOMPARE(single[0].key, QByteArray("\x5A"));
        QVERIFY(single[0].score > 0.9);
        QVERIFY(single[1].score < single[0].score);

        const QByteArray secret("K3y!");
        const QByteArray data = xored(QByteArray(17, '\x01') + text, secret);
        const auto keys = hextools::xorKeysForPlaintext(data, "quick brown", 8);
        QVERIFY(!keys.empty());
        QCOMPARE(keys[0].key, secret);
        QCOMPARE(keys[0].offset, 17 + 4);
        QVERIFY(keys[0].score > 0.8);
        QCOMPARE(hextools::alignKey(secret, 2), QByteArray("y!K3"));
        QVERIFY(hextools::xorKeysForPlaintext(data, "x", 8).empty());  // too short to tell
        QVERIFY(hextools::xorKeysForPlaintext(data, "not in it at all", 4).empty());
    }
};

QTEST_GUILESS_MAIN(TestHexCodecs)
#include "tst_hexcodecs.moc"

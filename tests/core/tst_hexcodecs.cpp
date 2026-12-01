// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// HX-28: decompressing and decoding, compressing and encoding. HX-33: IPS and BPS patches.
// HX-29: XOR keys. HX-32: Intel HEX and S-record. HX-34: character tables, relative search.

#include <QCoreApplication>
#include <QFile>
#include <QRandomGenerator>
#include <QTest>

#include "core/ByteBuffer.h"
#include "core/HexCodecs.h"
#include "core/HexDisasm.h"
#include "core/HexPatches.h"
#include "core/HexRecords.h"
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

    void intelHexAndSRecord() {
        using records::Format;
        // Wikipedia's examples.
        const QByteArray intel(":10010000214601360121470136007EFE09D2190140\n"
                               ":100110002146017E17C20001FF5F16002148011928\n"
                               ":10012000194E79234623965778239EDA3F01B2CAA7\n"
                               ":100130003F0156702B5E712B722B732146013421C7\n"
                               ":00000001FF\n");
        records::ReadResult r = records::read(intel);
        QVERIFY2(r.ok(), qPrintable(r.error));
        QCOMPARE(r.image.format, Format::IntelHex);
        QCOMPARE(r.image.base, quint64(0x100));
        QCOMPARE(r.image.bytes.size(), 64);
        QCOMPARE(r.image.bytes.left(4), QByteArray::fromHex("21460136"));
        QCOMPARE(records::read(records::write(Format::IntelHex, r.image.bytes, 0x100).text).image.bytes, r.image.bytes);
        const QByteArray srec("S00F000068656C6C6F202020202000003C\n"
                              "S11F00007C0802A6900100049421FFF07C6C1B787C8C23783C6000003863000026\n"
                              "S11F001C4BFFFFE5398000007D83637880010014382100107C0803A64E800020E9\n"
                              "S111003848656C6C6F20776F726C642E0A0042\n"
                              "S5030003F9\n"
                              "S9030000FC\n");
        r = records::read(srec);
        QVERIFY2(r.ok(), qPrintable(r.error));
        QCOMPARE(r.image.format, Format::SRecord);
        QCOMPARE(r.image.base, quint64(0));
        QCOMPARE(r.image.bytes.size(), 0x46);
        QVERIFY(r.image.bytes.endsWith(QByteArray("Hello world.\n\0", 14)));
        QCOMPARE(r.image.header.left(5), QByteArray("hello"));
        QCOMPARE(r.image.start, std::optional<quint64>(0));
        const QByteArray written = records::write(Format::SRecord, r.image.bytes, 0).text;
        QVERIFY(written.startsWith("S0") && written.contains("\nS1") && written.contains("\nS5") && written.contains("\nS9"));
        QCOMPARE(records::read(written).image.bytes, r.image.bytes);

        // Large addresses: extended linear records (04) across 64 KB, two ranges with a gap, a
        // start address; S3 records for 32-bit addresses.
        QByteArray a(100, 'a');
        QByteArray b(40, 'b');
        QByteArray two = records::write(Format::IntelHex, a, 0x0800FFE0).text;
        two.chop(QByteArray(":00000001FF\r\n").size());
        two += records::write(Format::IntelHex, b, 0x08020000, 0x08000101).text;
        QVERIFY(two.contains(":020000040801"));
        r = records::read(two);
        QVERIFY2(r.ok(), qPrintable(r.error));
        QCOMPARE(r.image.base, quint64(0x0800FFE0));
        QCOMPARE(r.image.ranges.size(), size_t(2));
        QCOMPARE(r.image.start, std::optional<quint64>(0x08000101));
        QCOMPARE(r.image.bytes.size(), 0x08020000 + 40 - 0x0800FFE0);
        QCOMPARE(r.image.bytes.mid(100, 3), QByteArray(3, char(0xFF)));  // the gap
        QCOMPARE(r.image.bytes.right(40), b);
        const QByteArray s3 = records::write(Format::SRecord, b, 0x08020000, 0x08000101).text;
        QVERIFY(s3.contains("\nS3") && s3.contains("\nS7"));
        QCOMPARE(records::read(s3).image.base, quint64(0x08020000));

        // Errors say the line.
        QByteArray bad = intel;
        bad.replace("2CAA7", "2CAA8");
        r = records::read(bad);
        QVERIFY(!r.ok());
        QCOMPARE(r.line, 3);
        QVERIFY(r.error.contains(QStringLiteral("checksum")));
        QCOMPARE(records::read("hello").line, 1);
        QVERIFY(!records::read(":10010000214601360121470136007EFE09D2190140\n:10010000214601360121470136007EFE09D2190140\n").ok());  // overlap
        QByteArray far = records::write(Format::IntelHex, "x", 0).text;
        far.chop(QByteArray(":00000001FF\r\n").size());
        far += records::write(Format::IntelHex, "y", 0x40000000).text;
        QVERIFY(records::read(far).error.contains(QStringLiteral("MB")));
        QVERIFY(!records::write(Format::IntelHex, "x", 0x100000000ULL).ok());
    }

    void characterTables() {
        QString error;
        QVERIFY(!hextools::parseCharTable("41=A\nnonsense\n", &error));
        QVERIFY(error.contains(QStringLiteral("2")));
        QVERIFY(!hextools::parseCharTable("4G=A\n", &error));
        const auto table = hextools::parseCharTable("# a table\n41=A\n42=B\n20= \n8283=the\n*FE\n/FF\n3D==\n");
        QVERIFY(table);
        QCOMPARE(table->longestKey, 2);
        QCOMPARE(table->decode.at(QByteArray("=")), QStringLiteral("="));
        const QByteArray bytes = QByteArray::fromHex("8283204142FE41FF00");
        QCOMPARE(hextools::tableDecode(*table, bytes), QStringLiteral("the AB\nA<00>"));
        QCOMPARE(hextools::tableEncode(*table, QStringLiteral("the AB")), std::optional(QByteArray::fromHex("8283204142")));
        QCOMPARE(hextools::tableEncode(*table, QStringLiteral("C")), std::nullopt);
        const auto cells = hextools::tableCells(*table, bytes, 0, int(bytes.size()));
        QCOMPARE(cells.size(), size_t(bytes.size()));
        QCOMPARE(cells[0].text, QStringLiteral("t"));
        QCOMPARE(cells[1].text, QString());
        QCOMPARE(cells[5].text, QStringLiteral("↵"));
        QVERIFY(!cells[8].printable);
        const auto again = hextools::parseCharTable(hextools::charTableText(*table));
        QVERIFY(again);
        QCOMPARE(again->decode, table->decode);
    }

    void relativeSearch() {
        // "HELLO" with A = 0x80, between other bytes.
        QByteArray data = QByteArray::fromHex("0011223344");
        for (const char c : QByteArray("HELLO WORLD")) data.append(c == ' ' ? char(0) : char(c - 'A' + 0x80));
        ByteBuffer buffer(data);
        const auto found = hextools::relativeSearch(buffer, QStringLiteral("HELLO"), 10);
        QVERIFY(found);
        QCOMPARE(found->size(), size_t(1));
        QCOMPARE(found->front().offset, 5);
        QCOMPARE(found->front().shift, 0x80 - 'A');
        const hextools::CharTable table = hextools::relativeTable(QStringLiteral("HELLO"), found->front().shift);
        QCOMPARE(hextools::tableDecode(table, buffer.read(5, 5)), QStringLiteral("HELLO"));
        QCOMPARE(hextools::relativeSearch(buffer, QStringLiteral("WORLD"), 10)->front().offset, 11);
        QVERIFY(hextools::relativeSearch(buffer, QStringLiteral("HELP"), 10)->empty());
        // Across the 1 MB blocks.
        QByteArray big(3 << 20, '\0');
        big.replace((1 << 20) - 2, 4, "ABCD");
        const auto across = hextools::relativeSearch(ByteBuffer(big), QStringLiteral("abcd"), 10);
        QCOMPARE(across->size(), size_t(1));
        QCOMPARE(across->front().offset, (1 << 20) - 2);
    }

    // HX-24.
    void disassembler() {
        using disasm::Arch;
        // x86-64: push rbp; mov rbp, rsp; call (the next instruction); ret; a byte that is none.
        const QByteArray x86 = QByteArray::fromHex("554889E5E800000000C3D6");
        auto ins = disasm::disassemble(Arch::X86_64, x86, 0x40, 0x1040, 100);
        QCOMPARE(ins.size(), size_t(5));
        QCOMPARE(ins[0].mnemonic, QStringLiteral("push"));
        QCOMPARE(ins[0].operands, QStringLiteral("rbp"));
        QCOMPARE(ins[1].offset, 0x41);
        QCOMPARE(ins[1].size, 3);
        QVERIFY(ins[2].branch);
        QCOMPARE(ins[2].target, std::optional<quint64>(0x1049));
        QCOMPARE(ins[3].mnemonic, QStringLiteral("ret"));
        QVERIFY(ins[4].data);
        QCOMPARE(ins[4].offset, 0x4A);
        QCOMPARE(disasm::disassemble(Arch::X86_64, x86, 0, 0, 2).size(), size_t(2));
        QCOMPARE(disasm::disassemble(Arch::X86_64, x86, 0, 0, 100, true)[1].operands, QStringLiteral("%rsp, %rbp"));
        // AArch64: stp; bl to itself.
        ins = disasm::disassemble(Arch::Arm64, QByteArray::fromHex("FD7BBFA900000094"), 0, 0x4000, 10);
        QCOMPARE(ins.size(), size_t(2));
        QCOMPARE(ins[0].mnemonic, QStringLiteral("stp"));
        QVERIFY(ins[1].branch);
        QCOMPARE(ins[1].target, std::optional<quint64>(0x4004));
        // RISC-V: j +8, relative to the instruction.
        ins = disasm::disassemble(Arch::RiscV64, QByteArray::fromHex("6F008000"), 0, 0x100, 10);
        QCOMPARE(ins.size(), size_t(1));
        QVERIFY(ins[0].branch);
        QCOMPARE(ins[0].target, std::optional<quint64>(0x108));
        for (const Arch arch : disasm::allArchs()) {
            QVERIFY(!disasm::archName(arch).isEmpty());
            QRandomGenerator random(1);
            QByteArray noise(4096, '\0');
            for (char& c : noise) c = char(random.bounded(256));
            const auto all = disasm::disassemble(arch, noise, 0, 0, 100000);
            qint64 covered = 0;
            for (const auto& i : all) {
                QCOMPARE(i.offset, covered);  // every byte, in order
                covered += i.size;
            }
            QVERIFY2(covered >= noise.size() - 8, qPrintable(disasm::archName(arch)));
        }

        // This test's own executable: its architecture and entry point.
        QFile self(QCoreApplication::applicationFilePath());
        QVERIFY(self.open(QIODevice::ReadOnly));
        const ByteBuffer exe(self.readAll());
        const std::optional<disasm::Executable> e = disasm::readExecutable(exe);
        QVERIFY(e);
#if defined(Q_PROCESSOR_ARM_64)
        QCOMPARE(e->arch, std::optional(Arch::Arm64));
#elif defined(Q_PROCESSOR_X86_64)
        QCOMPARE(e->arch, std::optional(Arch::X86_64));
#endif
        QVERIFY(!e->segments.empty());
        QVERIFY(e->entryOffset);
        const std::optional<quint64> entry = e->addressOf(*e->entryOffset);
        QVERIFY(entry);
        QCOMPARE(e->offsetOf(*entry), e->entryOffset);
        QVERIFY(!disasm::disassemble(*e->arch, exe.read(*e->entryOffset, 64), *e->entryOffset, *entry, 10).empty());
        QCOMPARE(disasm::readExecutable(ByteBuffer(QByteArray("not an executable"))), std::nullopt);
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

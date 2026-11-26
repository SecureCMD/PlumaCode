// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD
//
// HX-16: the structure templates: PNG, ZIP, ELF, PE and Mach-O files made here byte by byte,
// read back as their fields; the test's own executable (ELF, Mach-O or PE, as the system's);
// and the same files cut short and damaged at random, which must give shorter trees, never a
// crash or a read outside the file (the sanitizers' build checks that).

#include <QCoreApplication>
#include <QFile>
#include <QRandomGenerator>
#include <QTest>
#include <QtEndian>

#include "core/ByteBuffer.h"
#include "core/HexTemplates.h"
#include "core/HexTools.h"

using namespace plumacode;
using namespace plumacode::templates;

namespace {

// Bytes appended in either order.
struct Bytes {
    QByteArray data;
    bool big = false;
    Bytes& u(quint64 v, int n) {
        for (int i = 0; i < n; ++i) data.append(char((v >> (8 * (big ? n - 1 - i : i))) & 0xFF));
        return *this;
    }
    Bytes& raw(const QByteArray& b) {
        data.append(b);
        return *this;
    }
    Bytes& zeros(int n) {
        data.append(QByteArray(n, '\0'));
        return *this;
    }
};

QByteArray png() {
    Bytes b{{}, true};
    b.raw(QByteArray("\x89PNG\r\n\x1a\n", 8));
    auto chunk = [&](const char* type, const QByteArray& data, bool goodCrc = true) {
        b.u(quint64(data.size()), 4);
        const QByteArray typed = QByteArray(type) + data;
        b.raw(typed);
        b.u(hextools::crc32(typed) ^ (goodCrc ? 0 : 1), 4);
    };
    Bytes ihdr{{}, true};
    ihdr.u(640, 4).u(480, 4).u(8, 1).u(6, 1).u(0, 1).u(0, 1).u(0, 1);
    chunk("IHDR", ihdr.data);
    chunk("tEXt", QByteArray("Title\0Hello", 11));
    chunk("IDAT", QByteArray(20, 'x'), false);
    chunk("IEND", {});
    return b.data;
}

QByteArray zip() {
    Bytes b;
    const QByteArray name("hello.txt");
    const QByteArray content("Hello, zip!");
    // Local header, data.
    b.u(0x04034b50, 4).u(20, 2).u(0, 2).u(0, 2).u(0x6000, 2).u(0x5B7A, 2).u(hextools::crc32(content), 4);
    b.u(quint64(content.size()), 4).u(quint64(content.size()), 4).u(quint64(name.size()), 2).u(0, 2).raw(name).raw(content);
    const qint64 cd = b.data.size();
    b.u(0x02014b50, 4).u(20, 2).u(20, 2).u(0, 2).u(0, 2).u(0x6000, 2).u(0x5B7A, 2).u(hextools::crc32(content), 4);
    b.u(quint64(content.size()), 4).u(quint64(content.size()), 4).u(quint64(name.size()), 2).u(0, 2).u(0, 2).u(0, 2).u(0, 2).u(0, 4).u(0, 4).raw(name);
    const qint64 cdSize = b.data.size() - cd;
    b.u(0x06054b50, 4).u(0, 2).u(0, 2).u(1, 2).u(1, 2).u(quint64(cdSize), 4).u(quint64(cd), 4).u(0, 2);
    return b.data;
}

// A 64-bit little-endian ELF executable: header, one program header, three sections (null,
// .text, .shstrtab).
QByteArray elf() {
    Bytes b;
    const QByteArray names("\0.text\0.shstrtab\0", 17);
    const qint64 phoff = 64, text = 64 + 56, strtab = text + 16, shoff = strtab + names.size() + 7;  // aligned
    b.raw(QByteArray("\x7F" "ELF", 4)).u(2, 1).u(1, 1).u(1, 1).u(0, 1).zeros(8);
    b.u(2, 2).u(62, 2).u(1, 4).u(0x401000, 8).u(quint64(phoff), 8).u(quint64(shoff), 8).u(0, 4).u(64, 2).u(56, 2).u(1, 2).u(64, 2).u(3, 2).u(2, 2);
    b.u(1, 4).u(5, 4).u(0, 8).u(0x400000, 8).u(0x400000, 8).u(quint64(shoff + 3 * 64), 8).u(quint64(shoff + 3 * 64), 8).u(0x1000, 8);
    b.raw(QByteArray(16, '\x90'));
    b.raw(names);
    while (b.data.size() < shoff) b.u(0, 1);
    b.zeros(64);
    b.u(1, 4).u(1, 4).u(6, 8).u(0x401000, 8).u(quint64(text), 8).u(16, 8).u(0, 4).u(0, 4).u(16, 8).u(0, 8);
    b.u(7, 4).u(3, 4).u(0, 8).u(0, 8).u(quint64(strtab), 8).u(quint64(names.size()), 8).u(0, 4).u(0, 4).u(1, 8).u(0, 8);
    return b.data;
}

// A PE32+ with one section.
QByteArray pe() {
    Bytes b;
    b.raw("MZ").zeros(58).u(0x80, 4);
    while (b.data.size() < 0x80) b.u(0, 1);
    b.raw(QByteArray("PE\0\0", 4));
    const int optionalSize = 112 + 16 * 8;
    b.u(0x8664, 2).u(1, 2).u(1700000000, 4).u(0, 4).u(0, 4).u(quint64(optionalSize), 2).u(0x22, 2);
    const qint64 opt = b.data.size();
    b.u(0x20b, 2).u(14, 1).u(0, 1).u(0x200, 4).u(0, 4).u(0, 4).u(0x1000, 4).u(0x1000, 4).u(0x140000000, 8);
    b.u(0x1000, 4).u(0x200, 4).u(6, 2).u(0, 2).u(0, 2).u(0, 2).u(6, 2).u(0, 2).u(0, 4).u(0x2000, 4).u(0x200, 4).u(0, 4).u(3, 2).u(0x8160, 2);
    b.u(0x100000, 8).u(0x1000, 8).u(0x100000, 8).u(0x1000, 8).u(0, 4).u(16, 4);
    for (int i = 0; i < 16; ++i) b.u(i == 1 ? 0x1100 : 0, 4).u(i == 1 ? 40 : 0, 4);
    Q_ASSERT(b.data.size() - opt == optionalSize);
    b.raw(QByteArray(".text\0\0\0", 8)).u(16, 4).u(0x1000, 4).u(0x200, 4).u(0x200, 4).u(0, 4).u(0, 4).u(0, 2).u(0, 2).u(0x60000020, 4);
    while (b.data.size() < 0x200) b.u(0, 1);
    b.raw(QByteArray(0x200, '\xCC'));
    return b.data;
}

// A 64-bit Mach-O with __TEXT (one section) and LC_UUID; and the same inside a universal one.
QByteArray machO() {
    Bytes b;
    const int segment = 72 + 80;
    const int uuid = 24;
    b.u(0xFEEDFACF, 4).u(0x0100000C, 4).u(0, 4).u(2, 4).u(2, 4).u(quint64(segment + uuid), 4).u(0x200085, 4).u(0, 4);
    b.u(0x19, 4).u(quint64(segment), 4).raw(QByteArray("__TEXT").leftJustified(16, '\0')).u(0x100000000, 8).u(0x4000, 8).u(0, 8).u(0x300, 8);
    b.u(5, 4).u(5, 4).u(1, 4).u(0, 4);
    b.raw(QByteArray("__text").leftJustified(16, '\0')).raw(QByteArray("__TEXT").leftJustified(16, '\0')).u(0x100000200, 8).u(0x100, 8);
    b.u(0x200, 4).u(2, 4).u(0, 4).u(0, 4).u(0x80000400, 4).u(0, 4).u(0, 4).u(0, 4);
    b.u(0x1B, 4).u(quint64(uuid), 4).raw(QByteArray::fromHex("00112233445566778899AABBCCDDEEFF"));
    while (b.data.size() < 0x300) b.u(0, 1);
    return b.data;
}

QByteArray universal() {
    Bytes b{{}, true};
    const QByteArray one = machO();
    b.u(0xCAFEBABE, 4).u(1, 4).u(0x0100000C, 4).u(0, 4).u(0x1000, 4).u(quint64(one.size()), 4).u(12, 4);
    while (b.data.size() < 0x1000) b.u(0, 1);
    b.raw(one);
    return b.data;
}

const Field* find(const std::vector<Field>& fields, const QString& name) {
    for (const Field& f : fields) {
        if (f.name == name) return &f;
        if (const Field* in = find(f.children, name)) return in;
    }
    return nullptr;
}

int count(const std::vector<Field>& fields) {
    int n = 0;
    for (const Field& f : fields) n += 1 + count(f.children);
    return n;
}

// Every field inside the file, children inside their parents' file.
void checkBounds(const std::vector<Field>& fields, qint64 size) {
    for (const Field& f : fields) {
        QVERIFY2(f.offset >= 0 && f.length >= 0, qPrintable(f.name));
        QVERIFY2(f.problem || f.offset + f.length <= size, qPrintable(f.name));
        checkBounds(f.children, size);
    }
}

}  // namespace

class TestHexTemplates : public QObject {
    Q_OBJECT

private slots:
    void detection() {
        QCOMPARE(detect(ByteBuffer(png())), std::optional(Format::Png));
        QCOMPARE(detect(ByteBuffer(zip())), std::optional(Format::Zip));
        QCOMPARE(detect(ByteBuffer(elf())), std::optional(Format::Elf));
        QCOMPARE(detect(ByteBuffer(pe())), std::optional(Format::Pe));
        QCOMPARE(detect(ByteBuffer(machO())), std::optional(Format::MachO));
        QCOMPARE(detect(ByteBuffer(universal())), std::optional(Format::MachO));
        // A Java class starts with CAFEBABE too.
        QCOMPARE(detect(ByteBuffer(QByteArray::fromHex("CAFEBABE00000034"))), std::nullopt);
        QCOMPARE(detect(ByteBuffer(QByteArray("plain text"))), std::nullopt);
        QVERIFY(parse(ByteBuffer(QByteArray("plain text")), Format::Elf).empty());
    }

    void pngFields() {
        const std::vector<Field> f = parse(ByteBuffer(png()), Format::Png);
        QCOMPARE(f.size(), size_t(5));  // signature and four chunks
        QCOMPARE(find(f, QStringLiteral("Width"))->value, QStringLiteral("640"));
        QCOMPARE(find(f, QStringLiteral("Colour type"))->value, QStringLiteral("6 (RGBA)"));
        QCOMPARE(find(f, QStringLiteral("Chunk tEXt"))->children[2].value, QStringLiteral("Title: Hello"));
        const Field* idat = find(f, QStringLiteral("Chunk IDAT"));
        QVERIFY(idat->problem);  // its CRC is wrong
        QVERIFY(!find(f, QStringLiteral("Chunk IHDR"))->problem);
        QCOMPARE(f[1].offset, 8);
        QCOMPARE(f[1].length, 12 + 13);
    }

    void zipFields() {
        const QByteArray bytes = zip();
        const std::vector<Field> f = parse(ByteBuffer(bytes), Format::Zip);
        QCOMPARE(f.size(), size_t(3));  // the file, the directory, the end record (by offset)
        QCOMPARE(f[0].name, QStringLiteral("File hello.txt"));
        QCOMPARE(find(f[0].children, QStringLiteral("Data"))->length, 11);
        QCOMPARE(find(f[0].children, QStringLiteral("Modified"))->value, QStringLiteral("2025-11-26 12:00:00"));
        QCOMPARE(f[1].name, QStringLiteral("Central directory"));
        QCOMPARE(f[1].children[0].value, QStringLiteral("hello.txt"));
        QCOMPARE(f[2].name, QStringLiteral("End of central directory"));
        QCOMPARE(f[2].offset + f[2].length, bytes.size());
        // Without the end record: the local headers, and a note.
        const std::vector<Field> cut = parse(ByteBuffer(bytes.left(40)), Format::Zip);
        QVERIFY(!cut.empty());
        QVERIFY(cut.back().problem);
    }

    void elfFields() {
        const QByteArray bytes = elf();
        const std::vector<Field> f = parse(ByteBuffer(bytes), Format::Elf);
        QCOMPARE(find(f, QStringLiteral("Machine"))->value, QStringLiteral("62 (x86-64)"));
        QCOMPARE(find(f, QStringLiteral("Type"))->value, QStringLiteral("2 (executable)"));
        QCOMPARE(find(f, QStringLiteral("Program header 0"))->value, QStringLiteral("LOAD"));
        QCOMPARE(find(f, QStringLiteral("Section header 1 (.text)"))->value, QStringLiteral(".text"));
        const Field* text = find(f, QStringLiteral("Section .text"));
        QVERIFY(text);
        QCOMPARE(text->offset, 64 + 56);
        QCOMPARE(text->length, 16);
        checkBounds(f, bytes.size());
    }

    void peFields() {
        const QByteArray bytes = pe();
        const std::vector<Field> f = parse(ByteBuffer(bytes), Format::Pe);
        QCOMPARE(find(f, QStringLiteral("Machine"))->value, QStringLiteral("0x8664 (x64)"));
        QCOMPARE(find(find(f, QStringLiteral("Optional header"))->children, QStringLiteral("Magic"))->value, QStringLiteral("0x20B (PE32+)"));
        QCOMPARE(find(f, QStringLiteral("Subsystem"))->value, QStringLiteral("3 (Windows console)"));
        QCOMPARE(find(f, QStringLiteral("Import"))->value, QStringLiteral("0x1100, 40 bytes"));
        QCOMPARE(find(f, QStringLiteral("Time stamp"))->value, QStringLiteral("2023-11-14 22:13:20 UTC"));
        const Field* code = find(f, QStringLiteral("Contents of .text"));
        QVERIFY(code);
        QCOMPARE(code->offset, 0x200);
        QCOMPARE(code->length, 0x200);
        checkBounds(f, bytes.size());
        // MZ without PE: a DOS program.
        QByteArray dos = bytes.left(0x80);
        QVERIFY(parse(ByteBuffer(dos), Format::Pe).back().problem);
    }

    void machOFields() {
        const QByteArray bytes = machO();
        const std::vector<Field> f = parse(ByteBuffer(bytes), Format::MachO);
        QCOMPARE(find(f, QStringLiteral("CPU"))->value, QStringLiteral("0x100000C (ARM64)"));
        QCOMPARE(find(f, QStringLiteral("File type"))->value, QStringLiteral("2 (executable)"));
        QCOMPARE(find(f, QStringLiteral("LC_SEGMENT_64 __TEXT"))->value, QStringLiteral("__TEXT"));
        QVERIFY(find(f, QStringLiteral("Section __text")));
        QCOMPARE(find(f, QStringLiteral("LC_UUID"))->value, QStringLiteral("00112233445566778899AABBCCDDEEFF"));
        // __TEXT holds the header: it comes first (the larger at the same offset).
        QCOMPARE(f[0].name, QStringLiteral("Segment __TEXT"));
        QCOMPARE(f[1].name, QStringLiteral("Mach-O header"));
        checkBounds(f, bytes.size());

        const QByteArray fat = universal();
        const std::vector<Field> u = parse(ByteBuffer(fat), Format::MachO);
        QCOMPARE(u[0].name, QStringLiteral("Universal header"));
        QCOMPARE(find(u, QStringLiteral("Architecture 0"))->value, QStringLiteral("ARM64"));
        const Field* image = find(u, QStringLiteral("Image ARM64"));
        QVERIFY(image);
        QCOMPARE(image->offset, 0x1000);
        const Field* uuid = find(image->children, QStringLiteral("LC_UUID"));
        QVERIFY(uuid);
        QVERIFY(uuid->offset > 0x1000);  // offsets in the whole file
        checkBounds(u, fat.size());
    }

    // The executable running this test, in the system's own format.
    void ownExecutable() {
        QFile self(QCoreApplication::applicationFilePath());
        QVERIFY(self.open(QIODevice::ReadOnly));
        const ByteBuffer b(self.readAll());
        const std::optional<Format> format = detect(b);
        QVERIFY(format);
#if defined(Q_OS_MACOS)
        QCOMPARE(*format, Format::MachO);
#elif defined(Q_OS_WIN)
        QCOMPARE(*format, Format::Pe);
#else
        QCOMPARE(*format, Format::Elf);
#endif
        const std::vector<Field> f = parse(b, *format);
        QVERIFY(count(f) > 50);
        checkBounds(f, b.size());
    }

    // Cut short anywhere, or with bytes changed at random: no crash, nothing outside the file.
    void damaged() {
        QRandomGenerator random(20261126);
        for (const QByteArray& original : {png(), zip(), elf(), pe(), machO(), universal()}) {
            const Format format = *detect(ByteBuffer(original));
            for (qsizetype n = 0; n <= original.size(); n += std::max<qsizetype>(1, original.size() / 300)) {
                const ByteBuffer b(original.left(n));
                checkBounds(parse(b, format), n);
            }
            for (int round = 0; round < 300; ++round) {
                QByteArray bytes = original;
                for (int k = 0; k < 8; ++k) bytes[random.bounded(int(bytes.size()))] = char(random.bounded(256));
                // Now and then a huge count or offset.
                if (round % 3 == 0) {
                    const int at = random.bounded(int(bytes.size()) - 4);
                    qToLittleEndian<quint32>(0xFFFFFFF0u, bytes.data() + at);
                }
                checkBounds(parse(ByteBuffer(bytes), format), bytes.size());
            }
        }
    }
};

QTEST_GUILESS_MAIN(TestHexTemplates)
#include "tst_hextemplates.moc"

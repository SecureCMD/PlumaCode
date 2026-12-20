// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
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

// --- HX-30 ---------------------------------------------------------------------------------

QByteArray gif() {
    Bytes b;
    b.raw("GIF89a").u(10, 2).u(8, 2).u(0x80, 1).u(0, 1).u(0, 1);  // a global table of 2 colours
    b.raw(QByteArray::fromHex("000000FFFFFF"));
    b.u(0x21, 1).u(0xF9, 1).u(4, 1).u(0, 4).u(0, 1);  // graphic control
    b.u(0x2C, 1).u(0, 2).u(0, 2).u(10, 2).u(8, 2).u(0, 1).u(2, 1).u(3, 1).raw("abc").u(0, 1);
    b.u(0x3B, 1);
    return b.data;
}

QByteArray jpeg() {
    Bytes b{{}, true};
    b.u(0xFFD8, 2);
    b.u(0xFFE0, 2).u(16, 2).raw(QByteArray("JFIF\0", 5)).u(0x0101, 2).u(0, 1).u(1, 2).u(1, 2).u(0, 2);
    b.u(0xFFC0, 2).u(11, 2).u(8, 1).u(480, 2).u(640, 2).u(1, 1).u(0x011100, 3);
    b.u(0xFFDA, 2).u(8, 2).u(1, 1).u(0x0100, 2).u(0x3F00, 2).u(0, 1);
    b.raw(QByteArray::fromHex("1234FF0056FFD07890"));  // stuffed FF00 and a restart inside
    b.u(0xFFD9, 2);
    return b.data;
}

QByteArray bmp() {
    Bytes b;
    b.raw("BM").u(14 + 40 + 8 + 16, 4).u(0, 4).u(14 + 40 + 8, 4);
    b.u(40, 4).u(4, 4).u(quint32(-4), 4).u(1, 2).u(1, 2).u(0, 4).u(16, 4).u(2835, 4).u(2835, 4).u(2, 4).u(0, 4);
    b.u(0, 4).u(0xFFFFFF, 4);  // two colours
    b.zeros(16);
    return b.data;
}

QByteArray wav() {
    Bytes b;
    b.raw("RIFF").u(4 + 24 + 12 + 26, 4).raw("WAVE");
    b.raw("fmt ").u(16, 4).u(1, 2).u(2, 2).u(44100, 4).u(44100 * 4, 4).u(4, 2).u(16, 2);
    b.raw("data").u(3, 4).raw("abc").u(0, 1);  // odd: padded
    b.raw("LIST").u(18, 4).raw("INFO").raw("INAM").u(6, 4).raw("song!").u(0, 1);
    return b.data;
}

QByteArray mp4() {
    Bytes b{{}, true};
    b.u(20, 4).raw("ftyp").raw("isom").u(512, 4).raw("mp41");
    Bytes mvhd{{}, true};
    mvhd.u(0, 4).u(0, 4).u(0, 4).u(1000, 4).u(2500, 4).zeros(80);
    Bytes tkhd{{}, true};
    tkhd.u(0, 4).u(0, 4).u(0, 4).u(7, 4).zeros(72);
    Bytes trak{{}, true};
    trak.u(8 + quint64(tkhd.data.size()), 4).raw("tkhd").raw(tkhd.data);
    b.u(8 + 8 + quint64(mvhd.data.size()) + 8 + quint64(trak.data.size()), 4).raw("moov");
    b.u(8 + quint64(mvhd.data.size()), 4).raw("mvhd").raw(mvhd.data);
    b.u(8 + quint64(trak.data.size()), 4).raw("trak").raw(trak.data);
    b.u(1, 4).raw("mdat").u(16 + 4, 8).raw("data");  // a large size
    return b.data;
}

QByteArray pdf() {
    QByteArray b("%PDF-1.4\n");
    const qint64 o1 = b.size();
    b += "1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n";
    const qint64 o2 = b.size();
    b += "2 0 obj\n<< /Type /Pages /Kids [] /Count 0 >>\nendobj\n";
    const qint64 xref = b.size();
    b += "xref\n0 3\n0000000000 65535 f \n";
    b += QStringLiteral("%1 00000 n \n").arg(o1, 10, 10, QLatin1Char('0')).toLatin1();
    b += QStringLiteral("%1 00000 n \n").arg(o2, 10, 10, QLatin1Char('0')).toLatin1();
    b += "trailer\n<< /Size 3 /Root 1 0 R >>\nstartxref\n" + QByteArray::number(xref) + "\n%%EOF\n";
    return b;
}

QByteArray sqlite() {
    Bytes b{{}, true};
    b.raw(QByteArray("SQLite format 3\0", 16)).u(512, 2).u(1, 1).u(1, 1).u(0, 1).u(64, 1).u(32, 1).u(32, 1);
    b.u(1, 4).u(2, 4).u(0, 4).u(0, 4).u(1, 4).u(4, 4).u(0, 4).u(0, 4).u(1, 4).u(0, 4).u(0, 4).u(0, 4);
    b.zeros(100 - int(b.data.size()) - 8).u(1, 4).u(3045000, 4);
    b.u(13, 1).u(0, 2).u(0, 2).u(512, 2).u(0, 1);  // page 1: a leaf table, no cells
    b.zeros(512 - int(b.data.size()));
    b.u(13, 1).u(0, 2).u(1, 2).u(500, 2).u(0, 1).zeros(512 - 8);  // page 2
    return b.data;
}

QByteArray gzipped() {
    Bytes b;
    b.u(0x8B1F, 2).u(8, 1).u(8, 1).u(1700000000, 4).u(2, 1).u(3, 1).raw(QByteArray("notes.txt\0", 10));
    b.raw(QByteArray::fromHex("CB48CDC9C90700"));  // "hello", deflated
    b.u(0x3610A686, 4).u(5, 4);
    return b.data;
}

QByteArray tar() {
    QByteArray out;
    auto entry = [&](const QByteArray& name, const QByteArray& data, char type) {
        QByteArray h(512, '\0');
        h.replace(0, name.size(), name);
        h.replace(100, 7, "0000644");
        h.replace(124, 11, QByteArray::number(data.size(), 8).rightJustified(11, '0'));
        h.replace(136, 11, QByteArray::number(1700000000, 8).rightJustified(11, '0'));
        h[156] = type;
        h.replace(257, 6, QByteArray("ustar\0", 6));
        h.replace(263, 2, "00");
        h.replace(148, 8, "        ");
        int sum = 0;
        for (const char c : h) sum += uchar(c);
        h.replace(148, 7, QByteArray::number(sum, 8).rightJustified(6, '0') + '\0');
        out += h + data + QByteArray((512 - data.size() % 512) % 512, '\0');
    };
    entry("docs/", {}, '5');
    entry("docs/readme.txt", "Read me!\n", '0');
    out += QByteArray(1024, '\0');
    return out;
}

QByteArray javaClass() {
    Bytes b{{}, true};
    b.u(0xCAFEBABE, 4).u(0, 2).u(52, 2).u(6, 2);
    b.u(1, 1).u(5, 2).raw("Hello");          // #1
    b.u(7, 1).u(1, 2);                       // #2 class Hello
    b.u(1, 1).u(4, 2).raw("main");           // #3
    b.u(1, 1).u(22, 2).raw("([Ljava/lang/String;)V");  // #4
    b.u(5, 1).u(1, 8);                       // #5 long: two entries
    b.u(0x21, 2).u(2, 2).u(0, 2).u(0, 2);    // access, this, super, no interfaces
    b.u(0, 2);                               // no fields
    b.u(1, 2).u(9, 2).u(3, 2).u(4, 2).u(0, 2);  // a method without attributes
    b.u(0, 2);
    return b.data;
}

QByteArray dex() {
    QByteArray h(0x70 + 16, '\0');
    h.replace(0, 8, QByteArray("dex\n035\0", 8));
    auto put = [&](int at, quint32 v) { qToLittleEndian<quint32>(v, h.data() + at); };
    put(32, quint32(h.size()));
    put(36, 0x70);
    put(40, 0x12345678);
    put(56, 2);  // two string ids
    put(60, 0x70);
    put(104, 8);
    put(108, 0x78);
    quint32 a = 1, s = 0;
    for (qsizetype i = 12; i < h.size(); ++i) {
        a = (a + uchar(h[i])) % 65521;
        s = (s + a) % 65521;
    }
    put(8, s << 16 | a);
    return h;
}

QByteArray wasm() {
    Bytes b;
    b.raw(QByteArray("\0asm", 4)).u(1, 4);
    b.u(1, 1).u(7, 1).u(1, 1).u(0x60, 1).u(2, 1).u(0x7F, 1).u(0x7F, 1).u(1, 1).u(0x7F, 1);  // type: (i32, i32) -> i32
    b.u(3, 1).u(2, 1).u(1, 1).u(0, 1);                                                     // function
    b.u(7, 1).u(7, 1).u(1, 1).u(3, 1).raw("add").u(0, 1).u(0, 1);                          // export "add"
    b.u(0, 1).u(5, 1).u(4, 1).raw("name");                                                 // custom "name"
    return b.data;
}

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
        // A Java class starts with CAFEBABE too (HX-30).
        QCOMPARE(detect(ByteBuffer(QByteArray::fromHex("CAFEBABE00000034"))), std::optional(Format::JavaClass));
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
    // HX-30.
    void moreFormats() {
        const std::pair<QByteArray, Format> samples[] = {
            {gif(), Format::Gif}, {jpeg(), Format::Jpeg}, {bmp(), Format::Bmp}, {wav(), Format::Riff}, {mp4(), Format::IsoBmff},
            {pdf(), Format::Pdf}, {sqlite(), Format::Sqlite}, {gzipped(), Format::Gzip}, {tar(), Format::Tar},
            {javaClass(), Format::JavaClass}, {dex(), Format::Dex}, {wasm(), Format::Wasm}};
        for (const auto& [bytes, format] : samples) {
            QCOMPARE(detect(ByteBuffer(bytes)), std::optional(format));
            const std::vector<Field> f = parse(ByteBuffer(bytes), format);
            QVERIFY2(!f.empty(), qPrintable(formatName(format)));
            checkBounds(f, bytes.size());
            for (const Field& field : f) QVERIFY2(!field.problem, qPrintable(formatName(format) + QStringLiteral(": ") + field.name));
            QVERIFY(parse(ByteBuffer(QByteArray("plain text")), format).empty());
        }
        std::vector<Field> f = parse(ByteBuffer(gif()), Format::Gif);
        QCOMPARE(find(f, QStringLiteral("Image 1"))->value, QStringLiteral("10×8"));
        QCOMPARE(f.back().name, QStringLiteral("Trailer"));
        f = parse(ByteBuffer(jpeg()), Format::Jpeg);
        QCOMPARE(find(f, QStringLiteral("SOF0 (baseline)"))->value, QStringLiteral("640×480"));
        QCOMPARE(find(f, QStringLiteral("Scan data"))->length, 9);
        QCOMPARE(f.back().name, QStringLiteral("EOI (end of image)"));
        f = parse(ByteBuffer(bmp()), Format::Bmp);
        QCOMPARE(find(f, QStringLiteral("DIB header"))->value, QStringLiteral("4×4, 1 bits"));
        QVERIFY(find(f, QStringLiteral("Height"))->value.contains(QStringLiteral("top-down")));
        {
            // A height of -2^31, which has no int opposite (found by fuzz_hex).
            QByteArray tall = bmp();
            tall.replace(22, 4, QByteArray("\0\0\0\x80", 4));
            QCOMPARE(find(parse(ByteBuffer(tall), Format::Bmp), QStringLiteral("DIB header"))->value, QStringLiteral("4×2147483648, 1 bits"));
        }
        QCOMPARE(find(f, QStringLiteral("Colour table"))->length, 8);
        f = parse(ByteBuffer(wav()), Format::Riff);
        QCOMPARE(find(f, QStringLiteral("Chunk fmt "))->value, QStringLiteral("44100 Hz, 16 bits, 2 channels"));
        QCOMPARE(find(f, QStringLiteral("Chunk INAM"))->offset, qint64(wav().indexOf("INAM")));
        f = parse(ByteBuffer(mp4()), Format::IsoBmff);
        QCOMPARE(f[0].value, QStringLiteral("isom"));
        QCOMPARE(find(f, QStringLiteral("Box mvhd"))->value, QStringLiteral("2.50 s"));
        QCOMPARE(find(f, QStringLiteral("Box tkhd"))->value, QStringLiteral("track 7"));
        QCOMPARE(find(f, QStringLiteral("Box mdat"))->length, 20);
        f = parse(ByteBuffer(pdf()), Format::Pdf);
        QCOMPARE(find(f, QStringLiteral("Object 1"))->value, QStringLiteral("Catalog"));
        QCOMPARE(find(f, QStringLiteral("Object 2"))->value, QStringLiteral("Pages"));
        QVERIFY(find(f, QStringLiteral("Cross-reference table")));
        // Without the table: the objects are found anyway.
        QByteArray noXref = pdf();
        noXref.replace("startxref", "startXXXX");
        QVERIFY(find(parse(ByteBuffer(noXref), Format::Pdf), QStringLiteral("Object 2")));
        f = parse(ByteBuffer(sqlite()), Format::Sqlite);
        QCOMPARE(find(f, QStringLiteral("Page size"))->value, QStringLiteral("512"));
        QCOMPARE(find(f, QStringLiteral("Page 2"))->value, QStringLiteral("leaf table, 1 cells"));
        f = parse(ByteBuffer(gzipped()), Format::Gzip);
        QCOMPARE(f[0].value, QStringLiteral("notes.txt"));
        QCOMPARE(find(f, QStringLiteral("Compressed data"))->length, 7);
        f = parse(ByteBuffer(tar()), Format::Tar);
        QCOMPARE(f.size(), size_t(3));
        QCOMPARE(f[1].value, QStringLiteral("docs/readme.txt"));
        QCOMPARE(find(f[1].children, QStringLiteral("Type"))->value, QStringLiteral("file"));
        QCOMPARE(find(f[1].children, QStringLiteral("Data"))->length, 9);
        QByteArray badTar = tar();
        badTar[600] = 'X';  // the second header's name: its checksum no longer matches
        QVERIFY(find(parse(ByteBuffer(badTar), Format::Tar), QStringLiteral("Checksum"))->problem ||
                parse(ByteBuffer(badTar), Format::Tar)[1].problem);
        f = parse(ByteBuffer(javaClass()), Format::JavaClass);
        QCOMPARE(f[0].value, QStringLiteral("Java 8"));
        QCOMPARE(find(f, QStringLiteral("Class"))->value, QStringLiteral("Hello"));
        QCOMPARE(find(f, QStringLiteral("main"))->value, QStringLiteral("([Ljava/lang/String;)V"));
        f = parse(ByteBuffer(dex()), Format::Dex);
        QCOMPARE(find(f, QStringLiteral("String IDs"))->value, QStringLiteral("2"));
        QByteArray badDex = dex();
        badDex[0x75] = 1;
        QVERIFY(parse(ByteBuffer(badDex), Format::Dex)[0].problem);  // the Adler-32
        f = parse(ByteBuffer(wasm()), Format::Wasm);
        QCOMPARE(find(f, QStringLiteral("Section export"))->value, QStringLiteral("1 exports"));
        QCOMPARE(find(f, QStringLiteral("add"))->value, QStringLiteral("function"));
        QCOMPARE(find(f, QStringLiteral("Section custom"))->value, QStringLiteral("name"));
        // A section, or an export's name, that says it is 2^64 - 1 bytes long (found by fuzz_hex:
        // the offset plus the size overflowed): marked, and nothing reads past the end.
        for (const QByteArray& tail : {QByteArray("\x01\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF\x01", 11),
                                       QByteArray("\x07\x0D\x01\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF\x01", 13)}) {
            const QByteArray huge = QByteArray("\0asm\x01\0\0\0", 8) + tail;
            const std::vector<Field> parsed = parse(ByteBuffer(huge), Format::Wasm);
            checkBounds(parsed, huge.size());
            QVERIFY(parsed.size() >= 2 && parsed[1].problem);
        }
    }

    void damaged() {
        QRandomGenerator random(20261126);
        for (const QByteArray& original : {png(), zip(), elf(), pe(), machO(), universal(), gif(), jpeg(), bmp(), wav(), mp4(), pdf(),
                                           sqlite(), gzipped(), tar(), javaClass(), dex(), wasm()}) {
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

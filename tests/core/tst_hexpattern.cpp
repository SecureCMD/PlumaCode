// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// HX-23: structure templates of your own: the language, the tree it gives, errors that say the
// line, and bad files that give shorter trees.

#include <QFile>
#include <QRandomGenerator>
#include <QTest>

#include "core/ByteBuffer.h"
#include "core/HexPattern.h"

using namespace plumacode;
using templates::Field;

namespace {

const Field* find(const std::vector<Field>& fields, const QString& name) {
    for (const Field& f : fields) {
        if (f.name == name) return &f;
        if (const Field* in = find(f.children, name)) return in;
    }
    return nullptr;
}

hexpat::Template compile(const QString& source) {
    hexpat::Error error;
    std::optional<hexpat::Template> t = hexpat::Template::compile(source, &error);
    if (!t) qFatal("line %d: %s", error.line, qPrintable(error.message));
    return std::move(*t);
}

const char* kFormat = "#pragma name \"Demo\"\n"
                      "#pragma magic 44 45 4D 4F @ 0\n"
                      "enum Kind : u8 { Text = 1, Image, Sound = 0x10 }\n"
                      "bitfield Flags { compressed : 1; encrypted : 1; level : 4; }\n"
                      "struct Entry { u16 offset; u8 size; char tag[2]; }\n"
                      "struct Header {\n"
                      "    char magic[4];\n"
                      "    be u16 version;      // big endian\n"
                      "    Kind kind;\n"
                      "    Flags flags;\n"
                      "    u8 count;\n"
                      "    Entry entries[count];\n"
                      "    if (version >= 2 && kind == Kind::Image) { u32 stamp; } else { padding[4]; }\n"
                      "    char comment[];\n"
                      "    float ratio;\n"
                      "    s16 delta;\n"
                      "}\n"
                      "Header header @ 0;\n"
                      "u8 data[filesize - $ - 2];\n"
                      "u16 last @ filesize - 2;\n"
                      "u8 first @ header.entries[1].offset;\n";

QByteArray sample() {
    QByteArray b("DEMO");
    b += QByteArray::fromHex("0002");          // version 2, big endian
    b += char(2);                               // Image
    b += char(0b00010101);                      // compressed, not encrypted, level 5
    b += char(2);                               // two entries
    b += QByteArray::fromHex("0300") + char(7) + "ab";
    b += QByteArray::fromHex("0500") + char(9) + "cd";
    b += QByteArray::fromHex("78563412");       // stamp
    b += QByteArray("hello\0", 6);
    b += QByteArray::fromHex("0000C03F");       // 1.5
    b += QByteArray::fromHex("FEFF");           // -2
    b += "xyz";
    b += QByteArray::fromHex("3412");
    return b;
}

}  // namespace

class TestHexPattern : public QObject {
    Q_OBJECT

private slots:
    void fields() {
        const hexpat::Template t = compile(QString::fromLatin1(kFormat));
        QCOMPARE(t.name(), QStringLiteral("Demo"));
        const QByteArray bytes = sample();
        QVERIFY(t.matches(ByteBuffer(bytes)));
        QVERIFY(!t.matches(ByteBuffer(QByteArray("NOPE"))));
        hexpat::Error error;
        const std::vector<Field> f = t.run(ByteBuffer(bytes), &error);
        QVERIFY2(error.message.isEmpty(), qPrintable(error.message));
        QCOMPARE(f.size(), size_t(4));
        QCOMPARE(f[0].name, QStringLiteral("header"));
        QCOMPARE(f[0].offset, 0);
        QCOMPARE(find(f, QStringLiteral("magic"))->value, QStringLiteral("\"DEMO\""));
        QCOMPARE(find(f, QStringLiteral("version"))->value, QStringLiteral("2"));
        QCOMPARE(find(f, QStringLiteral("kind"))->value, QStringLiteral("Image (2)"));
        const Field* flags = find(f, QStringLiteral("flags"));
        QCOMPARE(flags->children.size(), size_t(3));
        QCOMPARE(flags->children[0].value, QStringLiteral("1"));
        QCOMPARE(flags->children[1].value, QStringLiteral("0"));
        QCOMPARE(flags->children[2].value, QStringLiteral("5"));
        const Field* entries = find(f, QStringLiteral("entries"));
        QCOMPARE(entries->children.size(), size_t(2));
        QCOMPARE(entries->offset, 9);
        QCOMPARE(entries->length, 10);
        QCOMPARE(entries->children[1].children[0].value, QStringLiteral("5"));
        QCOMPARE(entries->children[1].children[2].value, QStringLiteral("\"cd\""));
        QCOMPARE(find(f, QStringLiteral("stamp"))->value, QString::number(0x12345678));
        QVERIFY(!find(f, QStringLiteral("padding")));
        QCOMPARE(find(f, QStringLiteral("comment"))->value, QStringLiteral("\"hello\""));
        QCOMPARE(find(f, QStringLiteral("ratio"))->value, QStringLiteral("1.5"));
        QCOMPARE(find(f, QStringLiteral("delta"))->value, QStringLiteral("-2"));
        QCOMPARE(f[0].length, 35);
        QCOMPARE(f[1].name, QStringLiteral("data"));
        QCOMPARE(f[1].length, 3);
        QCOMPARE(f[2].value, QString::number(0x1234));
        QCOMPARE(f[3].offset, 5);  // placed by an earlier field
        // Version 1: the other branch.
        QByteArray v1 = bytes;
        v1[5] = 1;
        const std::vector<Field> g = t.run(ByteBuffer(v1));
        QVERIFY(find(g, QStringLiteral("padding")));
        QVERIFY(!find(g, QStringLiteral("stamp")));
    }

    void errors() {
        auto line = [](const QString& source) {
            hexpat::Error e;
            return hexpat::Template::compile(source, &e) ? 0 : e.line;
        };
        QCOMPARE(line(QStringLiteral("struct A {\n  u8 a;\n  u9 b;\n}\nA a @ 0;")), 3);
        QCOMPARE(line(QStringLiteral("u8 a @ 0;\nu8 b[ ;")), 2);
        QCOMPARE(line(QStringLiteral("#pragma endian middle\nu8 a;")), 1);
        QCOMPARE(line(QStringLiteral("struct A { u8 a; }\nstruct A { u8 b; }")), 2);
        QCOMPARE(line(QStringLiteral("u32 x[];")), 1);  // only char arrays may end at a zero
        QCOMPARE(line(QStringLiteral("enum E : float { A }\nE e;")), 1);
        QVERIFY(line(QStringLiteral("// nothing placed\nstruct A { u8 a; }")) > 0);
        QCOMPARE(line(QStringLiteral("u8 a; u8 b @ a;")), 0);

        // At run time: the fields up to the problem, the last one marked.
        const hexpat::Template t = compile(QStringLiteral("struct S { u8 n; u32 values[n]; }\nS s;\nu8 after;"));
        hexpat::Error error;
        const std::vector<Field> f = t.run(ByteBuffer(QByteArray::fromHex("05 01000000 02000000")), &error);
        QCOMPARE(error.line, 1);
        QVERIFY(!error.message.isEmpty());
        QCOMPARE(f.size(), size_t(1));
        QVERIFY(f[0].problem);
        const hexpat::Template unread = compile(QStringLiteral("u8 a[b];\nu8 b;"));
        unread.run(ByteBuffer(QByteArray(4, 'x')), &error);
        QVERIFY(error.message.contains(QStringLiteral("b")));
        const hexpat::Template zero = compile(QStringLiteral("u8 a; u8 b[10 / a];"));
        zero.run(ByteBuffer(QByteArray(4, '\0')), &error);
        QVERIFY(error.message.contains(QStringLiteral("zero")));
    }

    // The example in README.md compiles and reads what it describes.
    void readmeExample() {
        QFile readme(QStringLiteral(PLUMACODE_SOURCE_DIR "/README.md"));
        QVERIFY(readme.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(readme.readAll());
        const qsizetype start = text.indexOf(QLatin1String("#pragma name \"Sprite sheet\""));
        QVERIFY(start > 0);
        const qsizetype end = text.indexOf(QLatin1String("```"), start);
        QString source = text.mid(start, end - start);
        source.replace(QStringLiteral("\n  "), QStringLiteral("\n"));  // the list's indentation
        const hexpat::Template t = compile(source);
        QByteArray bytes("SPR1");
        bytes += QByteArray::fromHex("0002") + char(3) + char(0b00001010) + QByteArray::fromHex("0100");
        bytes += QByteArray::fromHex("0A00 1400 10 20") + QByteArray("hero\0", 5);
        bytes += QByteArray::fromHex("DDCCBBAA") + QByteArray(8, 'p');
        QVERIFY(t.matches(ByteBuffer(bytes)));
        hexpat::Error error;
        const std::vector<Field> f = t.run(ByteBuffer(bytes), &error);
        QVERIFY2(error.message.isEmpty(), qPrintable(error.message));
        QCOMPARE(find(f, QStringLiteral("mode"))->value, QStringLiteral("Rgba (3)"));
        QCOMPARE(find(f, QStringLiteral("frames"))->value, QStringLiteral("2"));
        QCOMPARE(find(f, QStringLiteral("name"))->value, QStringLiteral("\"hero\""));
        QCOMPARE(find(f, QStringLiteral("pixels"))->length, 8);
    }

    // Random bytes under a template that trusts them: shorter trees, never a hang or a crash.
    void damaged() {
        const hexpat::Template t = compile(QStringLiteral("struct Node { u8 kind; u16 count; if (kind == 1) { Node children[count]; } else { u8 data[count]; } }\n"
                                                         "Node root @ 0;\nchar name[] @ 3;\nu32 big[0xFFFFFFFF];"));
        QRandomGenerator random(23);
        for (int round = 0; round < 300; ++round) {
            QByteArray bytes(random.bounded(1, 2000), '\0');
            for (char& c : bytes) c = char(random.bounded(4));
            hexpat::Error error;
            const std::vector<Field> f = t.run(ByteBuffer(bytes), &error);
            std::function<void(const std::vector<Field>&)> check = [&](const std::vector<Field>& fields) {
                for (const Field& x : fields) {
                    QVERIFY(x.offset >= 0 && x.length >= 0 && x.offset + x.length <= bytes.size());
                    check(x.children);
                }
            };
            check(f);
        }
        // Deep nesting stops.
        QByteArray deep(500, '\x01');
        hexpat::Error error;
        t.run(ByteBuffer(deep), &error);
        QVERIFY(!error.message.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestHexPattern)
#include "tst_hexpattern.moc"

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD
//
// Byte-exact round trips of core/TextFile (F-03, MD-04).

#include <QRandomGenerator>
#include <QTest>

#include "core/TextFile.h"

using plumacode::decodeText;
using plumacode::Encoding;
using plumacode::encodeText;
using plumacode::LineEnding;

Q_DECLARE_METATYPE(plumacode::Encoding)
Q_DECLARE_METATYPE(plumacode::LineEnding)

class TestTextFile : public QObject {
    Q_OBJECT

private slots:
    void roundTrip_data();
    void roundTrip();
    void randomBytesRoundTrip();
    void randomUnicodeRoundTrip();
    void mixedLineEndingsAreReportedAndNormalized();
    void latin1RejectsCharactersItCannotHold();
    void editedTextKeepsTheFileFormat();
    void decodeAsForcedEncoding();
    void binaryDetection();
};

void TestTextFile::roundTrip_data() {
    QTest::addColumn<QByteArray>("bytes");
    QTest::addColumn<Encoding>("encoding");
    QTest::addColumn<LineEnding>("ending");
    QTest::addColumn<QString>("text");

    QTest::newRow("empty") << QByteArray() << Encoding::Utf8 << LineEnding::LF << QString();
    QTest::newRow("LF") << QByteArray("# a\n\nb\n") << Encoding::Utf8 << LineEnding::LF << QStringLiteral("# a\n\nb\n");
    QTest::newRow("CRLF") << QByteArray("# a\r\n\r\nb\r\n") << Encoding::Utf8 << LineEnding::CRLF
                          << QStringLiteral("# a\n\nb\n");
    QTest::newRow("CR") << QByteArray("a\rb\r") << Encoding::Utf8 << LineEnding::CR << QStringLiteral("a\nb\n");
    QTest::newRow("no final newline") << QByteArray("a\nb") << Encoding::Utf8 << LineEnding::LF << QStringLiteral("a\nb");
    QTest::newRow("only newlines") << QByteArray("\n\n\n") << Encoding::Utf8 << LineEnding::LF << QStringLiteral("\n\n\n");
    QTest::newRow("trailing spaces and tabs")
        << QByteArray("a  \n\tb\t \n") << Encoding::Utf8 << LineEnding::LF << QStringLiteral("a  \n\tb\t \n");
    QTest::newRow("UTF-8 multilingual") << QByteArray("ñ á 日本語 🎉\n") << Encoding::Utf8 << LineEnding::LF
                                        << QStringLiteral("ñ á 日本語 🎉\n");
    QTest::newRow("nbsp and separators") << QByteArray("a\xC2\xA0" "b\xE2\x80\xA8" "c\n") << Encoding::Utf8
                                         << LineEnding::LF << QStringLiteral("a b c\n");
    QTest::newRow("UTF-8 BOM") << QByteArray("\xEF\xBB\xBF# a\n") << Encoding::Utf8Bom << LineEnding::LF
                               << QStringLiteral("# a\n");
    QTest::newRow("UTF-8 BOM twice") << QByteArray("\xEF\xBB\xBF\xEF\xBB\xBF" "a") << Encoding::Utf8Bom
                                     << LineEnding::LF << QStringLiteral("﻿a");
    QTest::newRow("U+FEFF inside") << QByteArray("a\xEF\xBB\xBF" "b") << Encoding::Utf8 << LineEnding::LF
                                   << QStringLiteral("a﻿b");
    QTest::newRow("UTF-16 LE") << QByteArray("\xFF\xFE" "a\0\r\0\n\0", 8) << Encoding::Utf16LE << LineEnding::CRLF
                               << QStringLiteral("a\n");
    QTest::newRow("UTF-16 BE") << QByteArray("\xFE\xFF\0a\0\n", 6) << Encoding::Utf16BE << LineEnding::LF
                               << QStringLiteral("a\n");
    QTest::newRow("Latin-1") << QByteArray("caf\xE9\r\n") << Encoding::Latin1 << LineEnding::CRLF
                             << QStringLiteral("café\n");
    QTest::newRow("invalid UTF-8 tail") << QByteArray("ok \xE2\x82") << Encoding::Latin1 << LineEnding::LF
                                        << QString::fromLatin1("ok \xE2\x82");
}

void TestTextFile::roundTrip() {
    QFETCH(QByteArray, bytes);
    QFETCH(Encoding, encoding);
    QFETCH(LineEnding, ending);
    QFETCH(QString, text);
    const auto decoded = decodeText(bytes);
    QCOMPARE(decoded.text, text);
    QCOMPARE(decoded.format.encoding, encoding);
    QCOMPARE(decoded.format.lineEnding, ending);
    QVERIFY(!decoded.format.mixedLineEndings);
    const auto encoded = encodeText(decoded.text, decoded.format);
    QVERIFY(encoded.has_value());
    QCOMPARE(*encoded, bytes);
}

// Any bytes with a single line ending style survive decode + encode unchanged.
void TestTextFile::randomBytesRoundTrip() {
    QRandomGenerator rng(20261105);
    const QByteArray endings[] = {"\n", "\r\n", "\r"};
    for (int i = 0; i < 5000; ++i) {
        const QByteArray& ending = endings[rng.bounded(3)];
        QByteArray bytes;
        const int length = int(rng.bounded(200));
        for (int k = 0; k < length; ++k) {
            const int r = int(rng.bounded(100));
            if (r < 8) {
                bytes += ending;
            } else {
                char c;
                do c = char(rng.bounded(256));
                while (c == '\r' || c == '\n');
                bytes += c;
            }
        }
        const auto decoded = decodeText(bytes);
        const auto encoded = encodeText(decoded.text, decoded.format);
        QVERIFY2(encoded.has_value() && *encoded == bytes, qPrintable(QStringLiteral("case %1: %2").arg(i).arg(QString::fromLatin1(bytes.toHex()))));
    }
}

// Valid Unicode text in every encoding survives encode + decode + encode.
void TestTextFile::randomUnicodeRoundTrip() {
    QRandomGenerator rng(20261106);
    const char32_t samples[] = {U'a', U' ', U'\t', U'#', U'*', U'é', U' ', U' ', U' ',
                                U'﻿', U'日', U'🎉', U'́', U'�', U'\U0010FFFF'};
    const Encoding encodings[] = {Encoding::Utf8, Encoding::Utf8Bom, Encoding::Utf16LE, Encoding::Utf16BE};
    const LineEnding endings[] = {LineEnding::LF, LineEnding::CRLF, LineEnding::CR};
    for (int i = 0; i < 5000; ++i) {
        QString text;
        const int length = int(rng.bounded(80));
        for (int k = 0; k < length; ++k) {
            if (rng.bounded(10) == 0) {
                text += u'\n';
            } else {
                const char32_t cp = samples[rng.bounded(int(std::size(samples)))];
                text += QString::fromUcs4(&cp, 1);
            }
        }
        plumacode::TextFormat format;
        format.encoding = encodings[rng.bounded(4)];
        format.lineEnding = endings[rng.bounded(3)];
        // A leading U+FEFF in plain UTF-8 would be read back as a BOM: that file is "UTF-8 with
        // BOM" by definition. Skip that one ambiguous combination.
        if (format.encoding == Encoding::Utf8 && text.startsWith(QChar(0xFEFF))) text.prepend(u'a');
        const auto bytes = encodeText(text, format);
        QVERIFY(bytes.has_value());
        const auto decoded = decodeText(*bytes);
        QCOMPARE(decoded.text, text);
        QCOMPARE(decoded.format.encoding, format.encoding);
        if (text.contains(u'\n')) QCOMPARE(decoded.format.lineEnding, format.lineEnding);
        QCOMPARE(encodeText(decoded.text, decoded.format).value(), *bytes);
    }
}

void TestTextFile::mixedLineEndingsAreReportedAndNormalized() {
    const auto decoded = decodeText("a\r\nb\r\nc\nd\r\n");
    QVERIFY(decoded.format.mixedLineEndings);
    QCOMPARE(decoded.format.lineEnding, LineEnding::CRLF);  // the most frequent
    QCOMPARE(decoded.text, QStringLiteral("a\nb\nc\nd\n"));
    QCOMPARE(encodeText(decoded.text, decoded.format).value(), QByteArray("a\r\nb\r\nc\r\nd\r\n"));
}

void TestTextFile::latin1RejectsCharactersItCannotHold() {
    plumacode::TextFormat format;
    format.encoding = Encoding::Latin1;
    QVERIFY(encodeText(QStringLiteral("café"), format).has_value());
    QVERIFY(!encodeText(QStringLiteral("日本"), format).has_value());
}

void TestTextFile::editedTextKeepsTheFileFormat() {
    auto decoded = decodeText("\xEF\xBB\xBF" "a\r\nb\r\n");
    decoded.text.insert(2, QStringLiteral("new line\n"));
    QCOMPARE(encodeText(decoded.text, decoded.format).value(), QByteArray("\xEF\xBB\xBF" "a\r\nnew line\r\nb\r\n"));
}


void TestTextFile::decodeAsForcedEncoding() {
    using plumacode::decodeTextAs;
    // UTF-8 bytes read as Latin-1 give mojibake, and save back byte for byte.
    const QByteArray utf8("a\xC3\xB1o\r\n");
    const auto latin = decodeTextAs(utf8, Encoding::Latin1);
    QVERIFY(latin);
    QCOMPARE(latin->text, QStringLiteral("a\u00C3\u00B1o\n"));
    QCOMPARE(latin->format.lineEnding, LineEnding::CRLF);
    QCOMPARE(encodeText(latin->text, latin->format).value(), utf8);

    // Latin-1 bytes are not valid UTF-8.
    QVERIFY(!decodeTextAs(QByteArray("a\xF1o"), Encoding::Utf8));
    // A BOM is kept when forcing UTF-8 on a file that has one.
    const auto bom = decodeTextAs(QByteArray("\xEF\xBB\xBFx"), Encoding::Utf8);
    QVERIFY(bom);
    QCOMPARE(bom->format.encoding, Encoding::Utf8Bom);
    QCOMPARE(bom->text, QStringLiteral("x"));
    // UTF-16 without a BOM, and odd lengths.
    const auto le = decodeTextAs(QByteArray("a\0b\0", 4), Encoding::Utf16LE);
    QVERIFY(le);
    QCOMPARE(le->text, QStringLiteral("ab"));
    QVERIFY(!decodeTextAs(QByteArray("a\0b", 3), Encoding::Utf16LE));
}

void TestTextFile::binaryDetection() {
    using plumacode::looksBinary;
    QVERIFY(!looksBinary(QByteArray("plain text\n")));
    QVERIFY(looksBinary(QByteArray("\x89PNG\r\n\x1A\n\0\0\0\rIHDR", 16)));
    QVERIFY(!looksBinary(QByteArray("\xFF\xFE" "a\0", 4)));  // UTF-16 text has NUL bytes
    // Only the first 8 KiB are looked at.
    QByteArray late(9000, 'a');
    late[8500] = '\0';
    QVERIFY(!looksBinary(late));
    late[100] = '\0';
    QVERIFY(looksBinary(late));
}

QTEST_APPLESS_MAIN(TestTextFile)
#include "tst_textfile.moc"

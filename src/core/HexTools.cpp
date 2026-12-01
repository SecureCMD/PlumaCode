// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "core/HexTools.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QLocale>
#include <QSet>
#include <QStringList>
#include <QStringDecoder>
#include <QTimeZone>

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>

#include "core/ByteBuffer.h"

namespace plumacode::hextools {

namespace {

const char kDigits[] = "0123456789ABCDEF";

// The `size` bytes at the start of `bytes` as an unsigned number.
quint64 readUnsigned(QByteArrayView bytes, int size, bool bigEndian) {
    quint64 v = 0;
    for (int i = 0; i < size; ++i) {
        const quint64 b = uchar(bytes[bigEndian ? i : size - 1 - i]);
        v = (v << 8) | b;
    }
    return v;
}

QByteArray writeUnsigned(quint64 v, int size, bool bigEndian) {
    QByteArray out(size, '\0');
    for (int i = 0; i < size; ++i) out[bigEndian ? size - 1 - i : i] = char((v >> (8 * i)) & 0xFF);
    return out;
}

qint64 signExtend(quint64 v, int size) {
    if (size >= 8) return qint64(v);
    const int bits = 8 * size;
    const quint64 sign = quint64(1) << (bits - 1);
    return qint64((v ^ sign) - sign);
}

// The length of the UTF-8 sequence that starts with `lead`; 0 when it cannot start one.
int utf8Length(uchar lead) {
    if (lead < 0x80) return 1;
    if (lead >= 0xC2 && lead <= 0xDF) return 2;
    if (lead >= 0xE0 && lead <= 0xEF) return 3;
    if (lead >= 0xF0 && lead <= 0xF4) return 4;
    return 0;
}

std::optional<char32_t> utf8Char(QByteArrayView bytes) {
    if (bytes.isEmpty()) return std::nullopt;
    const int n = utf8Length(uchar(bytes[0]));
    if (n == 0 || bytes.size() < n) return std::nullopt;
    QStringDecoder decoder(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    const QString s = decoder(bytes.first(n));
    if (decoder.hasError()) return std::nullopt;
    const QList<uint> ucs = s.toUcs4();
    if (ucs.size() != 1) return std::nullopt;
    return char32_t(ucs.first());
}

std::optional<QString> formatTime(qint64 seconds) {
    // QDateTime goes far beyond what a date is useful for; years of five digits are not.
    constexpr qint64 kLimit = 253402300799;  // 9999-12-31 23:59:59
    constexpr qint64 kFirst = -62135596800;  // 0001-01-01 00:00:00
    if (seconds > kLimit || seconds < kFirst) return std::nullopt;
    return QDateTime::fromSecsSinceEpoch(seconds, QTimeZone::UTC).toString(QStringLiteral("yyyy-MM-dd HH:mm:ss 'UTC'"));
}

std::optional<qint64> parseTime(QString text) {
    text = text.trimmed();
    bool ok = false;
    const qint64 seconds = text.toLongLong(&ok);
    if (ok) return seconds;
    for (const char* suffix : {" UTC", "UTC", "Z"})
        if (text.endsWith(QLatin1String(suffix), Qt::CaseInsensitive)) text.chop(qsizetype(std::strlen(suffix)));
    text = text.trimmed().replace(u'T', u' ');
    for (const char* format : {"yyyy-MM-dd HH:mm:ss", "yyyy-MM-dd HH:mm", "yyyy-MM-dd"}) {
        QDateTime t = QDateTime::fromString(text, QLatin1String(format));
        if (t.isValid()) {
            t.setTimeZone(QTimeZone::UTC);
            return t.toSecsSinceEpoch();
        }
    }
    return std::nullopt;
}

// An integer as typed: decimal with its sign, or 0x… for its bits.
std::optional<QByteArray> parseInteger(QString text, int size, bool isSigned, bool bigEndian) {
    text = text.trimmed().remove(u'_');
    if (text.isEmpty()) return std::nullopt;
    bool ok = false;
    if (text.startsWith(QLatin1String("0x"), Qt::CaseInsensitive)) {
        const quint64 v = text.mid(2).toULongLong(&ok, 16);
        if (!ok || text.size() <= 2) return std::nullopt;
        if (size < 8 && v >> (8 * size)) return std::nullopt;
        return writeUnsigned(v, size, bigEndian);
    }
    if (isSigned) {
        const qint64 v = text.toLongLong(&ok, 10);
        if (!ok) return std::nullopt;
        if (size < 8) {
            const qint64 max = (qint64(1) << (8 * size - 1)) - 1;
            if (v > max || v < -max - 1) return std::nullopt;
        }
        return writeUnsigned(quint64(v), size, bigEndian);
    }
    if (text.startsWith(u'-')) return std::nullopt;
    const quint64 v = text.toULongLong(&ok, 10);
    if (!ok || (size < 8 && v >> (8 * size))) return std::nullopt;
    return writeUnsigned(v, size, bigEndian);
}

}  // namespace

const std::vector<Value>& allValues() {
    static const std::vector<Value> values{Value::Binary, Value::Int8, Value::UInt8, Value::Int16, Value::UInt16,
                                           Value::Int32, Value::UInt32, Value::Int64, Value::UInt64, Value::Float32,
                                           Value::Float64, Value::Utf8, Value::UnixTime32, Value::UnixTime64};
    return values;
}

int valueSize(Value value) {
    switch (value) {
    case Value::Binary:
    case Value::Int8:
    case Value::UInt8: return 1;
    case Value::Int16:
    case Value::UInt16: return 2;
    case Value::Int32:
    case Value::UInt32:
    case Value::Float32:
    case Value::UnixTime32:
    case Value::Utf8: return 4;
    case Value::Int64:
    case Value::UInt64:
    case Value::Float64:
    case Value::UnixTime64: return 8;
    }
    return 1;
}

int valueLength(Value value, QByteArrayView bytes) {
    if (value == Value::Utf8) return bytes.isEmpty() ? 0 : std::max(1, utf8Length(uchar(bytes[0])));
    return valueSize(value);
}

std::optional<QString> formatValue(Value value, QByteArrayView bytes, bool bigEndian) {
    const int size = valueSize(value);
    if (value == Value::Utf8) {
        const std::optional<char32_t> c = utf8Char(bytes);
        if (!c) return std::nullopt;
        const QString code = QStringLiteral("U+%1").arg(uint(*c), 4, 16, QLatin1Char('0')).toUpper();
        if (!QChar::isPrint(*c) || QChar::isSpace(*c)) return code;
        return QString::fromUcs4(&*c, 1) + QStringLiteral("  ") + code;
    }
    if (bytes.size() < size) return std::nullopt;
    const quint64 u = readUnsigned(bytes, size, bigEndian);
    switch (value) {
    case Value::Binary: return QStringLiteral("%1").arg(u, 8, 2, QLatin1Char('0'));
    case Value::Int8:
    case Value::Int16:
    case Value::Int32:
    case Value::Int64: return QString::number(signExtend(u, size));
    case Value::UInt8:
    case Value::UInt16:
    case Value::UInt32:
    case Value::UInt64: return QString::number(u);
    case Value::Float32: {
        const float f = std::bit_cast<float>(quint32(u));
        return QLocale::c().toString(double(f), 'g', 9);
    }
    case Value::Float64: return QLocale::c().toString(std::bit_cast<double>(u), 'g', 17);
    case Value::UnixTime32: return formatTime(signExtend(u, 4));
    case Value::UnixTime64: return formatTime(qint64(u));
    case Value::Utf8: break;
    }
    return std::nullopt;
}

std::optional<QByteArray> parseValue(Value value, const QString& text, bool bigEndian) {
    const QString t = text.trimmed();
    switch (value) {
    case Value::Binary: {
        if (t.isEmpty() || t.size() > 8) return std::nullopt;
        bool ok = false;
        const uint v = t.toUInt(&ok, 2);
        if (!ok) return std::nullopt;
        return QByteArray(1, char(v));
    }
    case Value::Int8: return parseInteger(t, 1, true, bigEndian);
    case Value::UInt8: return parseInteger(t, 1, false, bigEndian);
    case Value::Int16: return parseInteger(t, 2, true, bigEndian);
    case Value::UInt16: return parseInteger(t, 2, false, bigEndian);
    case Value::Int32: return parseInteger(t, 4, true, bigEndian);
    case Value::UInt32: return parseInteger(t, 4, false, bigEndian);
    case Value::Int64: return parseInteger(t, 8, true, bigEndian);
    case Value::UInt64: return parseInteger(t, 8, false, bigEndian);
    case Value::Float32: {
        bool ok = false;
        const double d = QLocale::c().toDouble(t, &ok);
        if (!ok || (std::isfinite(d) && std::abs(d) > double(std::numeric_limits<float>::max()))) return std::nullopt;
        return writeUnsigned(std::bit_cast<quint32>(float(d)), 4, bigEndian);
    }
    case Value::Float64: {
        bool ok = false;
        const double d = QLocale::c().toDouble(t, &ok);
        if (!ok) return std::nullopt;
        return writeUnsigned(std::bit_cast<quint64>(d), 8, bigEndian);
    }
    case Value::Utf8: {
        if (text.isEmpty()) return std::nullopt;
        if (t.startsWith(QLatin1String("U+"), Qt::CaseInsensitive) && t.size() > 2) {
            bool ok = false;
            const uint code = t.mid(2).toUInt(&ok, 16);
            if (!ok || code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF)) return std::nullopt;
            const char32_t c = code;
            return QString::fromUcs4(&c, 1).toUtf8();
        }
        // A space is a character too: not trimmed.
        if (text.toUcs4().size() != 1) return std::nullopt;
        return text.toUtf8();
    }
    case Value::UnixTime32: {
        const std::optional<qint64> s = parseTime(t);
        if (!s || *s > std::numeric_limits<qint32>::max() || *s < std::numeric_limits<qint32>::min()) return std::nullopt;
        return writeUnsigned(quint64(*s), 4, bigEndian);
    }
    case Value::UnixTime64: {
        const std::optional<qint64> s = parseTime(t);
        if (!s) return std::nullopt;
        return writeUnsigned(quint64(*s), 8, bigEndian);
    }
    }
    return std::nullopt;
}

// --- Checksums -----------------------------------------------------------------------------

const std::vector<Checksum>& allChecksums() {
    static const std::vector<Checksum> all{Checksum::Crc32, Checksum::Md5, Checksum::Sha1, Checksum::Sha256, Checksum::Sha512};
    return all;
}

QString checksumName(Checksum checksum) {
    switch (checksum) {
    case Checksum::Crc32: return QStringLiteral("CRC-32");
    case Checksum::Md5: return QStringLiteral("MD5");
    case Checksum::Sha1: return QStringLiteral("SHA-1");
    case Checksum::Sha256: return QStringLiteral("SHA-256");
    case Checksum::Sha512: return QStringLiteral("SHA-512");
    }
    return {};
}

quint32 crc32(QByteArrayView bytes, quint32 crc) {
    static const std::array<quint32, 256> table = [] {
        std::array<quint32, 256> t{};
        for (quint32 i = 0; i < 256; ++i) {
            quint32 c = i;
            for (int k = 0; k < 8; ++k) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            t[i] = c;
        }
        return t;
    }();
    crc = ~crc;
    for (const char b : bytes) crc = table[(crc ^ uchar(b)) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

std::optional<std::vector<QString>> checksums(const ByteBuffer& buffer, qint64 start, qint64 end,
                                              const std::function<bool(qint64)>& progress) {
    start = std::clamp<qint64>(start, 0, buffer.size());
    end = std::clamp<qint64>(end, start, buffer.size());
    quint32 crc = 0;
    QCryptographicHash md5(QCryptographicHash::Md5);
    QCryptographicHash sha1(QCryptographicHash::Sha1);
    QCryptographicHash sha256(QCryptographicHash::Sha256);
    QCryptographicHash sha512(QCryptographicHash::Sha512);
    constexpr qint64 kBlock = 1 << 20;
    for (qint64 at = start; at < end; at += kBlock) {
        const QByteArray block = buffer.read(at, std::min(kBlock, end - at));
        crc = crc32(block, crc);
        md5.addData(block);
        sha1.addData(block);
        sha256.addData(block);
        sha512.addData(block);
        if (progress && !progress(at + block.size() - start)) return std::nullopt;
    }
    return std::vector<QString>{QStringLiteral("%1").arg(crc, 8, 16, QLatin1Char('0')),
                                QString::fromLatin1(md5.result().toHex()), QString::fromLatin1(sha1.result().toHex()),
                                QString::fromLatin1(sha256.result().toHex()), QString::fromLatin1(sha512.result().toHex())};
}

// --- Operations ----------------------------------------------------------------------------

QByteArray apply(Operation operation, QByteArrayView bytes, QByteArrayView operand) {
    QByteArray out(bytes.data(), bytes.size());
    if (operand.isEmpty()) return out;
    for (qsizetype i = 0; i < out.size(); ++i) {
        const uchar a = uchar(out[i]);
        const uchar b = uchar(operand[i % operand.size()]);
        uchar r = a;
        switch (operation) {
        case Operation::Xor: r = a ^ b; break;
        case Operation::And: r = a & b; break;
        case Operation::Or: r = a | b; break;
        case Operation::Add: r = uchar(a + b); break;
        case Operation::Subtract: r = uchar(a - b); break;
        }
        out[i] = char(r);
    }
    return out;
}

QByteArray fill(QByteArrayView pattern, qint64 length) {
    if (pattern.isEmpty() || length <= 0) return {};
    QByteArray out;
    out.reserve(length);
    while (out.size() < length) out.append(pattern.first(std::min<qsizetype>(pattern.size(), length - out.size())));
    return out;
}

QByteArray reversed(QByteArrayView bytes) {
    QByteArray out(bytes.data(), bytes.size());
    std::reverse(out.begin(), out.end());
    return out;
}

std::optional<QByteArray> swapped(QByteArrayView bytes, int width) {
    if (width < 1 || bytes.size() % width) return std::nullopt;
    QByteArray out(bytes.data(), bytes.size());
    for (qsizetype i = 0; i < out.size(); i += width) std::reverse(out.begin() + i, out.begin() + i + width);
    return out;
}

// --- As code -------------------------------------------------------------------------------

QString codeText(CodeFormat format, QByteArrayView bytes) {
    QString out;
    auto hexByte = [&](uchar b) {
        out += QLatin1Char(kDigits[b >> 4]);
        out += QLatin1Char(kDigits[b & 15]);
    };
    switch (format) {
    case CodeFormat::Hex:
        for (const char b : bytes) hexByte(uchar(b));
        return out;
    case CodeFormat::Base64: return QString::fromLatin1(QByteArray(bytes.data(), bytes.size()).toBase64());
    case CodeFormat::C: {
        out = QStringLiteral("unsigned char data[%1] = {").arg(bytes.size());
        for (qsizetype i = 0; i < bytes.size(); ++i) {
            if (i % 12 == 0) out += QStringLiteral("\n    ");
            else out += u' ';
            out += QStringLiteral("0x");
            hexByte(uchar(bytes[i]));
            if (i + 1 < bytes.size()) out += u',';
        }
        out += bytes.isEmpty() ? QStringLiteral("};") : QStringLiteral("\n};");
        return out;
    }
    case CodeFormat::Python:
    case CodeFormat::Escaped: {
        const bool python = format == CodeFormat::Python;
        out = python ? QStringLiteral("b\"") : QStringLiteral("\"");
        bool afterHex = false;  // in C, "\x4D" and a hex digit after it would be one escape
        for (const char ch : bytes) {
            const uchar b = uchar(ch);
            const bool isHexDigit = std::isxdigit(b);
            if (b == '\\') out += QStringLiteral("\\\\");
            else if (b == '"') out += QStringLiteral("\\\"");
            else if (b == '\n') out += QStringLiteral("\\n");
            else if (b == '\r') out += QStringLiteral("\\r");
            else if (b == '\t') out += QStringLiteral("\\t");
            else if (b >= 0x20 && b < 0x7F && !(afterHex && isHexDigit)) out += QLatin1Char(char(b));
            else {
                out += QStringLiteral("\\x");
                hexByte(b);
                afterHex = !python;
                continue;
            }
            afterHex = false;
        }
        out += u'"';
        return out;
    }
    }
    return out;
}

// --- Text column ---------------------------------------------------------------------------

namespace {

// Code page 037 (EBCDIC, US and Canada) to Unicode.
const char16_t kEbcdic[256] = {
    0x0000, 0x0001, 0x0002, 0x0003, 0x009C, 0x0009, 0x0086, 0x007F,
    0x0097, 0x008D, 0x008E, 0x000B, 0x000C, 0x000D, 0x000E, 0x000F,
    0x0010, 0x0011, 0x0012, 0x0013, 0x009D, 0x0085, 0x0008, 0x0087,
    0x0018, 0x0019, 0x0092, 0x008F, 0x001C, 0x001D, 0x001E, 0x001F,
    0x0080, 0x0081, 0x0082, 0x0083, 0x0084, 0x000A, 0x0017, 0x001B,
    0x0088, 0x0089, 0x008A, 0x008B, 0x008C, 0x0005, 0x0006, 0x0007,
    0x0090, 0x0091, 0x0016, 0x0093, 0x0094, 0x0095, 0x0096, 0x0004,
    0x0098, 0x0099, 0x009A, 0x009B, 0x0014, 0x0015, 0x009E, 0x001A,
    0x0020, 0x00A0, 0x00E2, 0x00E4, 0x00E0, 0x00E1, 0x00E3, 0x00E5,
    0x00E7, 0x00F1, 0x00A2, 0x002E, 0x003C, 0x0028, 0x002B, 0x007C,
    0x0026, 0x00E9, 0x00EA, 0x00EB, 0x00E8, 0x00ED, 0x00EE, 0x00EF,
    0x00EC, 0x00DF, 0x0021, 0x0024, 0x002A, 0x0029, 0x003B, 0x00AC,
    0x002D, 0x002F, 0x00C2, 0x00C4, 0x00C0, 0x00C1, 0x00C3, 0x00C5,
    0x00C7, 0x00D1, 0x00A6, 0x002C, 0x0025, 0x005F, 0x003E, 0x003F,
    0x00F8, 0x00C9, 0x00CA, 0x00CB, 0x00C8, 0x00CD, 0x00CE, 0x00CF,
    0x00CC, 0x0060, 0x003A, 0x0023, 0x0040, 0x0027, 0x003D, 0x0022,
    0x00D8, 0x0061, 0x0062, 0x0063, 0x0064, 0x0065, 0x0066, 0x0067,
    0x0068, 0x0069, 0x00AB, 0x00BB, 0x00F0, 0x00FD, 0x00FE, 0x00B1,
    0x00B0, 0x006A, 0x006B, 0x006C, 0x006D, 0x006E, 0x006F, 0x0070,
    0x0071, 0x0072, 0x00AA, 0x00BA, 0x00E6, 0x00B8, 0x00C6, 0x00A4,
    0x00B5, 0x007E, 0x0073, 0x0074, 0x0075, 0x0076, 0x0077, 0x0078,
    0x0079, 0x007A, 0x00A1, 0x00BF, 0x00D0, 0x00DD, 0x00DE, 0x00AE,
    0x005E, 0x00A3, 0x00A5, 0x00B7, 0x00A9, 0x00A7, 0x00B6, 0x00BC,
    0x00BD, 0x00BE, 0x005B, 0x005D, 0x00AF, 0x00A8, 0x00B4, 0x00D7,
    0x007B, 0x0041, 0x0042, 0x0043, 0x0044, 0x0045, 0x0046, 0x0047,
    0x0048, 0x0049, 0x00AD, 0x00F4, 0x00F6, 0x00F2, 0x00F3, 0x00F5,
    0x007D, 0x004A, 0x004B, 0x004C, 0x004D, 0x004E, 0x004F, 0x0050,
    0x0051, 0x0052, 0x00B9, 0x00FB, 0x00FC, 0x00F9, 0x00FA, 0x00FF,
    0x005C, 0x00F7, 0x0053, 0x0054, 0x0055, 0x0056, 0x0057, 0x0058,
    0x0059, 0x005A, 0x00B2, 0x00D4, 0x00D6, 0x00D2, 0x00D3, 0x00D5,
    0x0030, 0x0031, 0x0032, 0x0033, 0x0034, 0x0035, 0x0036, 0x0037,
    0x0038, 0x0039, 0x00B3, 0x00DB, 0x00DC, 0x00D9, 0x00DA, 0x009F,
};

QChar ebcdicChar(uchar b) {
    return QChar(kEbcdic[b]);
}

std::optional<uchar> ebcdicByte(char16_t c) {
    static const std::array<int, 256> reverse = [] {
        std::array<int, 256> r{};
        r.fill(-1);
        for (int b = 0; b < 256; ++b)
            if (kEbcdic[b] < 256) r[kEbcdic[b]] = b;
        return r;
    }();
    if (c >= 256 || reverse[c] < 0) return std::nullopt;
    return uchar(reverse[c]);
}

bool printableChar(char32_t c) {
    return c >= 0x20 && c != 0x7F && !(c >= 0x80 && c < 0xA0) && QChar::isPrint(c);
}

}  // namespace

const std::vector<TextEncoding>& allTextEncodings() {
    static const std::vector<TextEncoding> all{TextEncoding::Ascii, TextEncoding::Latin1, TextEncoding::Utf8, TextEncoding::Ebcdic};
    return all;
}

QString textEncodingId(TextEncoding encoding) {
    switch (encoding) {
    case TextEncoding::Ascii: return QStringLiteral("ascii");
    case TextEncoding::Latin1: return QStringLiteral("latin1");
    case TextEncoding::Utf8: return QStringLiteral("utf8");
    case TextEncoding::Ebcdic: return QStringLiteral("ebcdic");
    }
    return {};
}

std::optional<TextEncoding> textEncodingFromId(const QString& id) {
    for (const TextEncoding e : allTextEncodings())
        if (textEncodingId(e) == id) return e;
    return std::nullopt;
}

std::vector<TextCell> textCells(TextEncoding encoding, QByteArrayView bytes, qsizetype from, qsizetype count) {
    std::vector<TextCell> cells;
    cells.reserve(size_t(std::max<qsizetype>(0, count)));
    const QString dot = QStringLiteral(".");
    if (encoding != TextEncoding::Utf8) {
        for (qsizetype i = from; i < from + count && i < bytes.size(); ++i) {
            const uchar b = uchar(bytes[i]);
            const char32_t c = encoding == TextEncoding::Ebcdic ? ebcdicChar(b).unicode() : b;
            const bool ok = encoding == TextEncoding::Ascii ? b >= 0x20 && b < 0x7F : printableChar(c);
            cells.push_back(ok ? TextCell{QString(QChar(char16_t(c))), true} : TextCell{dot, false});
        }
        return cells;
    }
    // UTF-8: from up to 3 bytes before, to know whether the first bytes end a character.
    qsizetype skipUntil = 0;
    for (qsizetype i = std::max<qsizetype>(0, from - 3); i < from + count && i < bytes.size(); ++i) {
        if (i < skipUntil) {
            if (i >= from) cells.push_back({QString(), true});
            continue;
        }
        const std::optional<char32_t> c = utf8Char(bytes.sliced(i));
        if (c) {
            skipUntil = i + utf8Length(uchar(bytes[i]));
            if (i >= from) cells.push_back(printableChar(*c) ? TextCell{QString::fromUcs4(&*c, 1), true} : TextCell{dot, false});
        } else if (i >= from) {
            cells.push_back({dot, false});
        }
    }
    return cells;
}

std::optional<QByteArray> encodeText(TextEncoding encoding, const QString& text) {
    switch (encoding) {
    case TextEncoding::Ascii:
    case TextEncoding::Utf8: return text.toUtf8();
    case TextEncoding::Latin1: {
        for (const QChar c : text)
            if (c.unicode() > 0xFF) return std::nullopt;
        return text.toLatin1();
    }
    case TextEncoding::Ebcdic: {
        QByteArray out;
        out.reserve(text.size());
        for (const QChar c : text) {
            const std::optional<uchar> b = ebcdicByte(c.unicode());
            if (!b) return std::nullopt;
            out.append(char(*b));
        }
        return out;
    }
    }
    return std::nullopt;
}

QString decodeText(TextEncoding encoding, QByteArrayView bytes) {
    switch (encoding) {
    case TextEncoding::Ascii: {
        QStringDecoder utf8(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
        QString text = utf8(bytes);
        return utf8.hasError() ? QString::fromLatin1(bytes) : text;
    }
    case TextEncoding::Latin1: return QString::fromLatin1(bytes);
    case TextEncoding::Utf8: return QString::fromUtf8(bytes);
    case TextEncoding::Ebcdic: {
        QString out(bytes.size(), Qt::Uninitialized);
        for (qsizetype i = 0; i < bytes.size(); ++i) out[i] = ebcdicChar(uchar(bytes[i]));
        return out;
    }
    }
    return {};
}

// --- Statistics and strings ----------------------------------------------------------------

std::optional<Histogram> histogram(const ByteBuffer& buffer, qint64 start, qint64 end,
                                   const std::function<bool(qint64)>& progress) {
    Histogram h{};
    start = std::clamp<qint64>(start, 0, buffer.size());
    end = std::clamp<qint64>(end, start, buffer.size());
    constexpr qint64 kBlock = 1 << 20;
    for (qint64 at = start; at < end; at += kBlock) {
        const QByteArray block = buffer.read(at, std::min(kBlock, end - at));
        for (const char b : block) ++h[uchar(b)];
        if (progress && !progress(at + block.size() - start)) return std::nullopt;
    }
    return h;
}

double entropy(const Histogram& histogram) {
    qint64 total = 0;
    for (const qint64 n : histogram) total += n;
    if (total == 0) return 0;
    double bits = 0;
    for (const qint64 n : histogram) {
        if (n == 0) continue;
        const double p = double(n) / double(total);
        bits -= p * std::log2(p);
    }
    return bits;
}

std::vector<double> entropyMap(const ByteBuffer& buffer, int parts, qint64 sample) {
    std::vector<double> out;
    if (parts <= 0 || buffer.isEmpty()) return out;
    out.reserve(size_t(parts));
    const qint64 size = buffer.size();
    for (int i = 0; i < parts; ++i) {
        const qint64 from = size * i / parts;
        const qint64 to = std::max(from + 1, size * (i + 1) / parts);
        Histogram h{};
        for (const char b : buffer.read(from, std::min(sample, to - from))) ++h[uchar(b)];
        out.push_back(entropy(h));
    }
    return out;
}

std::optional<std::vector<FoundString>> findStrings(const ByteBuffer& buffer, qint64 start, qint64 end, int minLength,
                                                    bool utf16, qint64 limit,
                                                    const std::function<bool(qint64)>& progress) {
    std::vector<FoundString> out;
    start = std::clamp<qint64>(start, 0, buffer.size());
    end = std::clamp<qint64>(end, start, buffer.size());
    minLength = std::max(1, minLength);
    const int step = utf16 ? 2 : 1;
    auto printable = [](uchar c) { return (c >= 0x20 && c < 0x7F) || c == '\t'; };
    // The run being read: where it started, its characters (the first 200), and its length.
    qint64 runStart = -1;
    qint64 runChars = 0;
    QString runText;
    auto finish = [&] {
        if (runStart >= 0 && runChars >= minLength && qint64(out.size()) < limit)
            out.push_back({runStart, runChars * step, runText, utf16});
        runStart = -1;
        runChars = 0;
        runText.clear();
    };
    constexpr qint64 kBlock = 1 << 20;  // even, so UTF-16 pairs are not cut
    for (qint64 at = start; at < end && qint64(out.size()) < limit; at += kBlock) {
        const QByteArray block = buffer.read(at, std::min(kBlock, end - at));
        for (qsizetype i = 0; i + step <= block.size(); i += step) {
            const uchar c = uchar(block[i]);
            const bool ok = printable(c) && (!utf16 || block[i + 1] == '\0');
            if (!ok) {
                finish();
                continue;
            }
            if (runStart < 0) runStart = at + i;
            if (runText.size() < 200) runText += QLatin1Char(char(c));
            ++runChars;
        }
        if (progress && !progress(at + block.size() - start)) return std::nullopt;
    }
    finish();
    return out;
}

// --- Bookmarks -----------------------------------------------------------------------------

quint32 bookmarkColour(int index) {
    static const quint32 colours[kBookmarkColours] = {0xE5C07B, 0x98C379, 0x61AFEF, 0xE06C75, 0xC678DD, 0xD19A66};
    return colours[((index % kBookmarkColours) + kBookmarkColours) % kBookmarkColours];
}

// --- Patterns ------------------------------------------------------------------------------

bool BytePattern::hasWildcards() const {
    return std::any_of(mask.begin(), mask.end(), [](char m) { return uchar(m) != 0xFF; });
}

std::optional<BytePattern> parseHexPattern(const QString& text) {
    BytePattern out;
    int digits = 0;  // of the byte being read
    uchar value = 0;
    uchar mask = 0;
    for (qsizetype i = 0; i < text.size(); ++i) {
        const QChar c = text[i];
        if (c == u'0' && digits == 0 && i + 1 < text.size() && (text[i + 1] == u'x' || text[i + 1] == u'X')) {
            ++i;
            continue;
        }
        if (c.isSpace() || c == u',' || c == u':' || c == u'-' || c == u';') {
            if (digits == 1) return std::nullopt;  // half a byte
            continue;
        }
        int d = -1;
        const char16_t u = c.unicode();
        if (u >= '0' && u <= '9') d = u - '0';
        else if (u >= 'a' && u <= 'f') d = u - 'a' + 10;
        else if (u >= 'A' && u <= 'F') d = u - 'A' + 10;
        else if (u != '?') return std::nullopt;
        value = uchar(value << 4 | (d < 0 ? 0 : d));
        mask = uchar(mask << 4 | (d < 0 ? 0 : 0xF));
        if (++digits == 2) {
            out.bytes.append(char(value));
            out.mask.append(char(mask));
            digits = 0;
            value = mask = 0;
        }
    }
    if (digits != 0 || out.bytes.isEmpty()) return std::nullopt;
    return out;
}

// --- HX-29 ---------------------------------------------------------------------------------

double textScore(QByteArrayView bytes) {
    if (bytes.isEmpty()) return 0;
    qint64 points = 0;
    for (const char ch : bytes) {
        const uchar c = uchar(ch);
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == ' ') points += 4;
        else if (c >= '0' && c <= '9') points += 3;
        else if (c >= 0x21 && c < 0x7F) points += 2;
        else if (c == '\n' || c == '\r' || c == '\t') points += 2;
    }
    return double(points) / (4.0 * double(bytes.size()));
}

std::vector<XorKey> singleByteXorKeys(QByteArrayView data, int count) {
    // A histogram is enough: each key's score is a sum over the 256 byte values.
    std::array<qint64, 256> histogram{};
    for (const char c : data) ++histogram[uchar(c)];
    std::vector<XorKey> keys;
    for (int k = 0; k < 256; ++k) {
        qint64 points = 0;
        for (int b = 0; b < 256; ++b) {
            if (!histogram[size_t(b)]) continue;
            const char decoded = char(b ^ k);
            points += qint64(textScore(QByteArrayView(&decoded, 1)) * 4) * histogram[size_t(b)];
        }
        keys.push_back({QByteArray(1, char(k)), data.isEmpty() ? 0 : double(points) / (4.0 * double(data.size())), -1});
    }
    std::stable_sort(keys.begin(), keys.end(), [](const XorKey& a, const XorKey& b) { return a.score > b.score; });
    keys.resize(size_t(std::clamp(count, 0, 256)));
    return keys;
}

QByteArray alignKey(const QByteArray& key, qint64 at) {
    if (key.isEmpty()) return key;
    const qsizetype shift = qsizetype(at % key.size());
    return key.mid(shift) + key.left(shift);
}

namespace {

// The key's own shortest period ("ABAB" is "AB").
QByteArray shortestKey(const QByteArray& key) {
    for (qsizetype p = 1; p < key.size(); ++p) {
        if (key.size() % p) continue;
        bool periodic = true;
        for (qsizetype i = p; i < key.size() && periodic; ++i) periodic = key[i] == key[i - p];
        if (periodic) return key.left(p);
    }
    return key;
}

}  // namespace

std::vector<XorKey> xorKeysForPlaintext(QByteArrayView data, QByteArrayView plaintext, int maxLength, int limit) {
    std::vector<XorKey> found;
    const qsizetype m = plaintext.size();
    const int longest = std::min<int>(maxLength, int(m / 2));
    if (m < 2 || longest < 1 || data.size() < m) return found;
    auto x = std::vector<uchar>(size_t(m));
    auto failure = std::vector<qsizetype>(size_t(m));
    QSet<QByteArray> seen;
    for (qsizetype p = 0; p + m <= data.size(); ++p) {
        for (qsizetype j = 0; j < m; ++j) x[size_t(j)] = uchar(data[p + j]) ^ uchar(plaintext[j]);
        // The shortest period of x (Knuth-Morris-Pratt's failure function).
        failure[0] = 0;
        for (qsizetype j = 1; j < m; ++j) {
            qsizetype k = failure[size_t(j - 1)];
            while (k > 0 && x[size_t(j)] != x[size_t(k)]) k = failure[size_t(k - 1)];
            failure[size_t(j)] = x[size_t(j)] == x[size_t(k)] ? k + 1 : k;
        }
        const qsizetype period = m - failure[size_t(m - 1)];
        if (period > longest) continue;
        QByteArray key(period, '\0');
        for (qsizetype j = 0; j < period; ++j) key[(p + j) % period] = char(x[size_t(j)]);
        key = shortestKey(key);
        if (seen.contains(key)) continue;
        seen.insert(key);
        found.push_back({key, 0, p});
        if (found.size() >= 1000) break;
    }
    // Scored on what the whole data (its first 64 KB) becomes.
    const QByteArrayView sample = data.first(std::min<qsizetype>(data.size(), 64 * 1024));
    for (XorKey& k : found) {
        QByteArray decoded(sample.size(), Qt::Uninitialized);
        for (qsizetype i = 0; i < sample.size(); ++i) decoded[i] = char(sample[i] ^ k.key[i % k.key.size()]);
        k.score = textScore(decoded);
    }
    std::stable_sort(found.begin(), found.end(), [](const XorKey& a, const XorKey& b) { return a.score > b.score; });
    if (found.size() > size_t(std::max(0, limit))) found.resize(size_t(std::max(0, limit)));
    return found;
}

// --- HX-34 ---------------------------------------------------------------------------------

std::optional<CharTable> parseCharTable(QByteArrayView text, QString* error) {
    // UTF-8, else Latin-1 (older tables).
    QString all = QString::fromUtf8(text);
    if (all.contains(QChar::ReplacementCharacter)) all = QString::fromLatin1(text);
    CharTable table;
    const QStringList lines = all.split(u'\n');
    for (qsizetype n = 0; n < lines.size(); ++n) {
        QString line = lines[n];
        if (line.endsWith(u'\r')) line.chop(1);
        if (line.trimmed().isEmpty() || line.startsWith(u'#') || line.startsWith(u';') || line.startsWith(u'@')) continue;
        QString key;
        QString value;
        if (line.startsWith(u'*')) {  // a new line
            key = line.mid(1).trimmed();
            value = QStringLiteral("\n");
        } else if (line.startsWith(u'/')) {  // the end of a string
            key = line.mid(1).trimmed();
            if (const qsizetype eq = key.indexOf(u'='); eq >= 0) key = key.left(eq);
            value = QString();
        } else {
            const qsizetype eq = line.indexOf(u'=');
            if (eq <= 0) {
                if (error) *error = QCoreApplication::translate("HexTools", "Line %1 is not “hex digits=text”.").arg(n + 1);
                return std::nullopt;
            }
            key = line.left(eq).trimmed();
            value = line.mid(eq + 1);
        }
        const QByteArray bytes = QByteArray::fromHex(key.toLatin1());
        if (key.isEmpty() || key.size() % 2 || bytes.size() * 2 != key.size() || bytes.toHex().compare(key.toLatin1(), Qt::CaseInsensitive) != 0) {
            if (error) *error = QCoreApplication::translate("HexTools", "Line %1: “%2” are not hex digits.").arg(n + 1).arg(key);
            return std::nullopt;
        }
        table.decode[bytes] = value;
        table.longestKey = std::max(table.longestKey, int(bytes.size()));
        if (!value.isEmpty()) table.encode.emplace_back(value, bytes);
    }
    if (table.decode.empty()) {
        if (error) *error = QCoreApplication::translate("HexTools", "There are no characters in the table.");
        return std::nullopt;
    }
    // The longest text first, so that "the" is written as its own bytes before "t"; the first
    // of equal texts in the file stays.
    std::stable_sort(table.encode.begin(), table.encode.end(), [](const auto& a, const auto& b) { return a.first.size() > b.first.size(); });
    return table;
}

QByteArray charTableText(const CharTable& table) {
    QByteArray out;
    for (const auto& [bytes, text] : table.decode) {
        if (text == QLatin1String("\n")) out += '*' + bytes.toHex().toUpper() + '\n';
        else out += bytes.toHex().toUpper() + '=' + text.toUtf8() + '\n';
    }
    return out;
}

namespace {

// The key at `at` (the longest that matches) and its text; length 0 when none.
std::pair<int, const QString*> tableMatch(const CharTable& table, QByteArrayView bytes, qsizetype at) {
    for (int n = std::min<int>(table.longestKey, int(bytes.size() - at)); n >= 1; --n) {
        const auto it = table.decode.find(bytes.sliced(at, n).toByteArray());
        if (it != table.decode.end()) return {n, &it->second};
    }
    return {0, nullptr};
}

}  // namespace

std::vector<TextCell> tableCells(const CharTable& table, QByteArrayView bytes, qsizetype from, qsizetype count) {
    std::vector<TextCell> cells;
    cells.reserve(size_t(count));
    qsizetype at = from;
    while (qsizetype(cells.size()) < count) {
        if (at >= bytes.size()) {
            cells.push_back({QStringLiteral("."), false});
            ++at;
            continue;
        }
        const auto [n, text] = tableMatch(table, bytes, at);
        if (n == 0) {
            cells.push_back({QStringLiteral("."), false});
            ++at;
            continue;
        }
        // A new line or the end of a string, shown as a mark; a long text by its first character.
        QString shown = *text == QLatin1String("\n") ? QStringLiteral("↵") : text->isEmpty() ? QStringLiteral("¶") : text->left(1);
        if (shown.at(0).isHighSurrogate() && text->size() > 1) shown = text->left(2);
        cells.push_back({shown, true});
        for (int k = 1; k < n && qsizetype(cells.size()) < count; ++k) cells.push_back({QString(), true});
        at += n;
    }
    return cells;
}

std::optional<QByteArray> tableEncode(const CharTable& table, const QString& text) {
    QByteArray out;
    qsizetype at = 0;
    while (at < text.size()) {
        bool found = false;
        for (const auto& [chars, bytes] : table.encode) {
            if (QStringView(text).sliced(at).startsWith(chars)) {
                out += bytes;
                at += chars.size();
                found = true;
                break;
            }
        }
        if (!found) return std::nullopt;
    }
    return out;
}

QString tableDecode(const CharTable& table, QByteArrayView bytes) {
    QString out;
    qsizetype at = 0;
    while (at < bytes.size()) {
        const auto [n, text] = tableMatch(table, bytes, at);
        if (n == 0) {
            out += QStringLiteral("<%1>").arg(uchar(bytes[at]), 2, 16, QLatin1Char('0')).toUpper();
            ++at;
        } else {
            out += *text;
            at += n;
        }
    }
    return out;
}

std::optional<std::vector<RelativeMatch>> relativeSearch(const ByteBuffer& buffer, const QString& text, qint64 limit,
                                                         const std::function<bool(qint64)>& progress) {
    std::vector<RelativeMatch> found;
    const QList<uint> chars = text.toUcs4();
    const qsizetype m = chars.size();
    if (m < 2) return found;
    auto diff = std::vector<uchar>(size_t(m));
    for (qsizetype j = 0; j < m; ++j) diff[size_t(j)] = uchar(chars[j] - chars[0]);
    constexpr qint64 kChunk = 1 << 20;
    const qint64 size = buffer.size();
    for (qint64 start = 0; start + m <= size; start += kChunk) {
        if (progress && !progress(start)) return std::nullopt;
        const QByteArray block = buffer.read(start, kChunk + m - 1);
        const qsizetype last = block.size() - m;
        for (qsizetype i = 0; i <= last && i < kChunk; ++i) {
            const uchar first = uchar(block[i]);
            qsizetype j = 1;
            while (j < m && uchar(uchar(block[i + j]) - first) == diff[size_t(j)]) ++j;
            if (j < m) continue;
            found.push_back({start + i, int(uchar(first - uchar(chars[0])))});
            if (qint64(found.size()) >= limit) return found;
        }
    }
    return found;
}

CharTable relativeTable(const QString& text, int shift) {
    CharTable table;
    auto add = [&](char32_t from, char32_t to) {
        for (char32_t c = from; c <= to; ++c) {
            const QByteArray bytes(1, char((c + char32_t(shift)) & 0xFF));
            if (table.decode.count(bytes)) continue;
            const QString s = QString::fromUcs4(&c, 1);
            table.decode[bytes] = s;
            table.encode.emplace_back(s, bytes);
        }
    };
    bool upper = false, lower = false, digits = false;
    for (const QChar c : text) {
        upper |= c >= u'A' && c <= u'Z';
        lower |= c >= u'a' && c <= u'z';
        digits |= c >= u'0' && c <= u'9';
    }
    if (upper || (!lower && !digits)) add(U'A', U'Z');
    if (lower) add(U'a', U'z');
    if (digits) add(U'0', U'9');
    table.longestKey = 1;
    return table;
}

// --- HX-25 ---------------------------------------------------------------------------------

namespace {

class Aligner {
public:
    Aligner(QByteArrayView a, QByteArrayView b, const std::function<bool(qint64)>& progress) : a_(a), b_(b), progress_(progress) {}

    std::optional<std::vector<DiffRun>> run() {
        qint64 p = 0;
        const qint64 n = std::min(a_.size(), b_.size());
        while (p < n && a_[p] == b_[p]) ++p;
        qint64 s = 0;
        while (s < n - p && a_[a_.size() - 1 - s] == b_[b_.size() - 1 - s]) ++s;
        add(DiffRun::Equal, 0, p, 0, p);
        if (!anchors(p, a_.size() - s, p, b_.size() - s)) return std::nullopt;
        add(DiffRun::Equal, a_.size() - s, s, b_.size() - s, s);
        return tidy();
    }

private:
    static constexpr qint64 kWindow = 32;
    static constexpr qint64 kSmall = 4096;
    static constexpr int kMaxEdits = 1024;

    void add(DiffRun::Kind kind, qint64 a, qint64 al, qint64 b, qint64 bl) {
        if (al <= 0 && bl <= 0) return;
        if (!runs_.empty()) {
            DiffRun& last = runs_.back();
            if (last.kind == kind && last.aStart + last.aLength == a && last.bStart + last.bLength == b) {
                last.aLength += al;
                last.bLength += bl;
                return;
            }
        }
        runs_.push_back({kind, a, al, b, bl});
    }

    // A gap: byte by byte when small, else as changed (and the rest only in one).
    void gap(qint64 as, qint64 ae, qint64 bs, qint64 be) {
        // Their own common start and end first.
        while (as < ae && bs < be && a_[as] == b_[bs]) {
            add(DiffRun::Equal, as, 1, bs, 1);
            ++as;
            ++bs;
        }
        qint64 tail = 0;
        while (as < ae - tail && bs < be - tail && a_[ae - 1 - tail] == b_[be - 1 - tail]) ++tail;
        ae -= tail;
        be -= tail;
        if (!(ae - as <= kSmall && be - bs <= kSmall && myers(as, ae, bs, be))) {
            const qint64 n = std::min(ae - as, be - bs);
            add(DiffRun::Changed, as, n, bs, n);
            if (ae - as > n) add(DiffRun::Deleted, as + n, ae - as - n, bs + n, 0);
            if (be - bs > n) add(DiffRun::Inserted, as + n, 0, bs + n, be - bs - n);
        }
        add(DiffRun::Equal, ae, tail, be, tail);
    }

    // Myers' O((N+M)D) diff; false (nothing added) when it takes more than kMaxEdits edits.
    bool myers(qint64 as, qint64 ae, qint64 bs, qint64 be) {
        const int n = int(ae - as);
        const int m = int(be - bs);
        if (n == 0 || m == 0) {
            add(DiffRun::Deleted, as, n, bs, 0);
            add(DiffRun::Inserted, as + n, 0, bs, m);
            return true;
        }
        const int max = std::min(n + m, kMaxEdits);
        const int offset = max + 1;
        std::vector<int> v(size_t(2 * max + 3), 0);
        std::vector<std::vector<int>> trace;
        int found = -1;
        for (int d = 0; d <= max && found < 0; ++d) {
            trace.push_back(v);
            for (int k = -d; k <= d; k += 2) {
                int x = (k == -d || (k != d && v[size_t(offset + k - 1)] < v[size_t(offset + k + 1)])) ? v[size_t(offset + k + 1)]
                                                                                                   : v[size_t(offset + k - 1)] + 1;
                int y = x - k;
                while (x < n && y < m && a_[as + x] == b_[bs + y]) {
                    ++x;
                    ++y;
                }
                v[size_t(offset + k)] = x;
                if (x >= n && y >= m) {
                    found = d;
                    break;
                }
            }
        }
        if (found < 0) return false;
        // Back from the end: each step one edit and the equal bytes after it.
        struct Step {
            DiffRun::Kind kind;
            int x, y, length;
        };
        std::vector<Step> steps;
        int x = n, y = m;
        for (int d = found; d > 0; --d) {
            const std::vector<int>& vd = trace[size_t(d)];
            const int k = x - y;
            const bool down = k == -d || (k != d && vd[size_t(offset + k - 1)] < vd[size_t(offset + k + 1)]);
            const int pk = down ? k + 1 : k - 1;
            const int px = vd[size_t(offset + pk)];
            const int py = px - pk;
            const int sx = down ? px : px + 1;  // after the edit
            const int sy = down ? py + 1 : py;
            if (x > sx) steps.push_back({DiffRun::Equal, sx, sy, x - sx});
            steps.push_back({down ? DiffRun::Inserted : DiffRun::Deleted, px, py, 1});
            x = px;
            y = py;
        }
        if (x > 0) steps.push_back({DiffRun::Equal, 0, 0, x});
        for (auto it = steps.rbegin(); it != steps.rend(); ++it) {
            switch (it->kind) {
            case DiffRun::Equal: add(DiffRun::Equal, as + it->x, it->length, bs + it->y, it->length); break;
            case DiffRun::Deleted: add(DiffRun::Deleted, as + it->x, 1, bs + it->y, 0); break;
            case DiffRun::Inserted: add(DiffRun::Inserted, as + it->x, 0, bs + it->y, 1); break;
            default: break;
            }
        }
        return true;
    }

    // The window of a with hash `h` nearest to `want`, not before `ai`; -1 when none.
    static qint64 candidate(const std::vector<std::pair<quint64, qint64>>& index, quint64 h, qint64 ai, qint64 ae, qint64 want) {
        auto it = std::lower_bound(index.begin(), index.end(), std::pair{h, want});
        qint64 best = -1;
        for (auto c : {it, it == index.begin() ? index.end() : std::prev(it)}) {
            if (c == index.end() || c->first != h || c->second < ai || c->second + kWindow > ae) continue;
            if (best < 0 || std::abs(c->second - want) < std::abs(best - want)) best = c->second;
        }
        return best;
    }
    bool same(qint64 p, qint64 j) const {
        return QByteArrayView(a_.data() + p, kWindow) == QByteArrayView(b_.data() + j, kWindow);
    }

    // Runs of kWindow bytes or more in both, in order, found by a rolling hash of b's windows
    // looked up among a's windows at every kWindow bytes (so any common run of 2·kWindow is
    // seen); the gaps between them go to gap().
    bool anchors(qint64 as, qint64 ae, qint64 bs, qint64 be) {
        if (ae - as < 2 * kWindow || be - bs < 2 * kWindow) {
            gap(as, ae, bs, be);
            return true;
        }
        constexpr quint64 kBase = 1099511628211ULL;
        quint64 top = 1;  // kBase^(kWindow-1)
        for (qint64 i = 1; i < kWindow; ++i) top *= kBase;
        auto hashAt = [&](QByteArrayView data, qint64 at) {
            quint64 h = 0;
            for (qint64 i = 0; i < kWindow; ++i) h = h * kBase + uchar(data[at + i]);
            return h;
        };
        std::vector<std::pair<quint64, qint64>> index;
        index.reserve(size_t((ae - as) / kWindow + 1));
        for (qint64 p = as; p + kWindow <= ae; p += kWindow) index.emplace_back(hashAt(a_, p), p);
        std::sort(index.begin(), index.end());

        qint64 ai = as;
        qint64 bi = bs;
        qint64 j = bs;
        quint64 h = j + kWindow <= be ? hashAt(b_, j) : 0;
        qint64 lastReport = j;
        while (j + kWindow <= be) {
            if (progress_ && j - lastReport > (1 << 20)) {
                lastReport = j;
                if (!progress_(j)) return false;
            }
            // A window of b also in a. Any common run of 2·kWindow bytes shows within kWindow
            // steps, so the windows up to kWindow on are looked at too, and the match nearest
            // to the diagonal so far wins (periodic data matches at many places).
            qint64 bestP = -1;
            qint64 bestJ = -1;
            if (const qint64 p0 = candidate(index, h, ai, ae, ai + (j - bi)); p0 >= 0 && same(p0, j)) {
                bestP = p0;
                bestJ = j;
                quint64 hh = h;
                for (qint64 jj = j + 1; jj < j + kWindow && jj + kWindow <= be && std::abs((bestP - bestJ) - (ai - bi)) > 0; ++jj) {
                    hh = (hh - top * uchar(b_[jj - 1])) * kBase + uchar(b_[jj - 1 + kWindow]);
                    const qint64 p = candidate(index, hh, ai, ae, ai + (jj - bi));
                    if (p >= 0 && std::abs((p - jj) - (ai - bi)) < std::abs((bestP - bestJ) - (ai - bi)) && same(p, jj)) {
                        bestP = p;
                        bestJ = jj;
                    }
                }
            }
            if (bestP >= 0) {
                qint64 p = bestP;
                qint64 q = bestJ;
                while (p > ai && q > bi && a_[p - 1] == b_[q - 1]) {
                    --p;
                    --q;
                }
                qint64 length = 0;
                while (p + length < ae && q + length < be && a_[p + length] == b_[q + length]) ++length;
                gap(ai, p, bi, q);
                add(DiffRun::Equal, p, length, q, length);
                ai = p + length;
                bi = q + length;
                j = bi;
                if (j + kWindow <= be) h = hashAt(b_, j);
                continue;
            }
            if (j + kWindow < be) h = (h - top * uchar(b_[j])) * kBase + uchar(b_[j + kWindow]);
            ++j;
        }
        gap(ai, ae, bi, be);
        return true;
    }

    // A deletion next to an insertion is a change (as far as they both go).
    std::vector<DiffRun> tidy() {
        std::vector<DiffRun> out;
        auto push = [&out](DiffRun r) {
            if (r.aLength <= 0 && r.bLength <= 0) return;
            if (!out.empty()) {
                DiffRun& last = out.back();
                if (last.kind == r.kind && last.aStart + last.aLength == r.aStart && last.bStart + last.bLength == r.bStart) {
                    last.aLength += r.aLength;
                    last.bLength += r.bLength;
                    return;
                }
            }
            out.push_back(r);
        };
        for (size_t i = 0; i < runs_.size(); ++i) {
            DiffRun r = runs_[i];
            if (i + 1 < runs_.size() && ((r.kind == DiffRun::Deleted && runs_[i + 1].kind == DiffRun::Inserted) ||
                                         (r.kind == DiffRun::Inserted && runs_[i + 1].kind == DiffRun::Deleted))) {
                const DiffRun& del = r.kind == DiffRun::Deleted ? r : runs_[i + 1];
                const DiffRun& ins = r.kind == DiffRun::Inserted ? r : runs_[i + 1];
                const qint64 n = std::min(del.aLength, ins.bLength);
                push({DiffRun::Changed, del.aStart, n, ins.bStart, n});
                push({DiffRun::Deleted, del.aStart + n, del.aLength - n, ins.bStart + n, 0});
                push({DiffRun::Inserted, del.aStart + del.aLength, 0, ins.bStart + n, ins.bLength - n});
                ++i;
                continue;
            }
            push(r);
        }
        return out;
    }

    QByteArrayView a_;
    QByteArrayView b_;
    const std::function<bool(qint64)>& progress_;
    std::vector<DiffRun> runs_;
};

}  // namespace

std::optional<std::vector<DiffRun>> alignBytes(QByteArrayView a, QByteArrayView b, const std::function<bool(qint64)>& progress) {
    return Aligner(a, b, progress).run();
}

}  // namespace plumacode::hextools

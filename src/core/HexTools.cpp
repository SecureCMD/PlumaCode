// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "core/HexTools.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QLocale>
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

}  // namespace plumacode::hextools

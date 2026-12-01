// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "core/HexRecords.h"

#include <QCoreApplication>

#include <algorithm>
#include <map>

namespace plumacode::records {

namespace {

struct HexRecords {
    Q_DECLARE_TR_FUNCTIONS(HexRecords)
};

int hexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

// The bytes of a line's hex digits; nullopt when it has anything else or an odd count.
std::optional<QByteArray> hexBytes(QByteArrayView digits) {
    if (digits.size() % 2) return std::nullopt;
    QByteArray out(digits.size() / 2, Qt::Uninitialized);
    for (qsizetype i = 0; i < out.size(); ++i) {
        const int hi = hexValue(digits[2 * i]);
        const int lo = hexValue(digits[2 * i + 1]);
        if (hi < 0 || lo < 0) return std::nullopt;
        out[i] = char(hi << 4 | lo);
    }
    return out;
}

quint64 bigEndian(QByteArrayView b) {
    quint64 v = 0;
    for (const char c : b) v = v << 8 | uchar(c);
    return v;
}

}  // namespace

QString formatName(Format format) {
    return format == Format::IntelHex ? QStringLiteral("Intel HEX") : QStringLiteral("S-record");
}

std::optional<Format> detect(QByteArrayView text) {
    for (const char c : text) {
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
        if (c == ':') return Format::IntelHex;
        if (c == 'S' || c == 's') return Format::SRecord;
        return std::nullopt;
    }
    return std::nullopt;
}

ReadResult read(QByteArrayView text, char fill, qint64 maxSpan) {
    ReadResult result;
    const std::optional<Format> format = detect(text);
    if (!format) {
        result.error = HexRecords::tr("Not Intel HEX or S-record: the first line starts with neither “:” nor “S”.");
        result.line = 1;
        return result;
    }
    result.image.format = *format;
    // The data by address, then laid out at the end (records may come in any order).
    std::map<quint64, QByteArray> data;
    quint64 upper = 0;  // Intel HEX: the extended linear (04) or segment (02) address
    bool ended = false;
    int lineNumber = 0;
    auto fail = [&](const QString& why) {
        result.error = why;
        result.line = lineNumber;
        return result;
    };
    qsizetype at = 0;
    while (at < text.size()) {
        qsizetype end = text.indexOf('\n', at);
        if (end < 0) end = text.size();
        QByteArrayView line = text.sliced(at, end - at).trimmed();
        at = end + 1;
        ++lineNumber;
        if (line.isEmpty()) continue;
        if (ended) return fail(HexRecords::tr("There are records after the end record."));
        if (*format == Format::IntelHex) {
            if (line[0] != ':') return fail(HexRecords::tr("An Intel HEX line starts with “:”."));
            const std::optional<QByteArray> b = hexBytes(line.sliced(1));
            if (!b || b->size() < 5) return fail(HexRecords::tr("Not hex digits, or too short."));
            const int count = uchar((*b)[0]);
            if (b->size() != count + 5) return fail(HexRecords::tr("The byte count does not match the line."));
            uchar sum = 0;
            for (const char c : *b) sum = uchar(sum + uchar(c));
            if (sum != 0) return fail(HexRecords::tr("Wrong checksum."));
            const quint64 address = bigEndian(b->sliced(1, 2));
            const int type = uchar((*b)[3]);
            const QByteArray payload = b->sliced(4, count);
            switch (type) {
            case 0:
                if (data.count(upper + address)) return fail(HexRecords::tr("Records overlap at address 0x%1.").arg(QString::number(upper + address, 16).toUpper()));
                data[upper + address] = payload;
                break;
            case 1: ended = true; break;
            case 2:
                if (count != 2) return fail(HexRecords::tr("A segment address record has 2 bytes."));
                upper = bigEndian(payload) << 4;
                break;
            case 3:
                if (count != 4) return fail(HexRecords::tr("A start address record has 4 bytes."));
                result.image.start = (bigEndian(payload.first(2)) << 4) + bigEndian(payload.sliced(2));
                break;
            case 4:
                if (count != 2) return fail(HexRecords::tr("A linear address record has 2 bytes."));
                upper = bigEndian(payload) << 16;
                break;
            case 5:
                if (count != 4) return fail(HexRecords::tr("A start address record has 4 bytes."));
                result.image.start = bigEndian(payload);
                break;
            default: return fail(HexRecords::tr("Unknown record type %1.").arg(type, 2, 16, QLatin1Char('0')));
            }
        } else {
            if ((line[0] != 'S' && line[0] != 's') || line.size() < 4) return fail(HexRecords::tr("An S-record line starts with “S” and its type."));
            const int type = line[1] - '0';
            if (type < 0 || type > 9 || type == 4) return fail(HexRecords::tr("Unknown record type S%1.").arg(QChar::fromLatin1(line[1])));
            const std::optional<QByteArray> b = hexBytes(line.sliced(2));
            if (!b || b->size() < 3) return fail(HexRecords::tr("Not hex digits, or too short."));
            const int count = uchar((*b)[0]);
            if (b->size() != count + 1) return fail(HexRecords::tr("The byte count does not match the line."));
            uchar sum = 0;
            for (const char c : *b) sum = uchar(sum + uchar(c));
            if (sum != 0xFF) return fail(HexRecords::tr("Wrong checksum."));
            static const int addressBytes[10] = {2, 2, 3, 4, 0, 2, 3, 4, 3, 2};
            const int width = addressBytes[type];
            if (count < width + 1) return fail(HexRecords::tr("The byte count does not match the line."));
            const quint64 address = bigEndian(b->sliced(1, width));
            const QByteArray payload = b->sliced(1 + width, count - width - 1);
            if (type == 0) result.image.header = payload;
            else if (type >= 1 && type <= 3) {
                if (data.count(address)) return fail(HexRecords::tr("Records overlap at address 0x%1.").arg(QString::number(address, 16).toUpper()));
                data[address] = payload;
            }
            else if (type >= 7) {
                result.image.start = address;
                ended = true;
            }
            // S5 and S6 (counts) are only checks of tools; they are not needed here.
        }
    }
    if (data.empty()) {
        lineNumber = 0;
        return fail(HexRecords::tr("There are no data records."));
    }
    // Joined: consecutive records into ranges.
    std::vector<std::pair<quint64, QByteArray>> runs;
    for (auto& [address, bytes] : data) {
        if (!runs.empty() && runs.back().first + quint64(runs.back().second.size()) == address) runs.back().second += bytes;
        else if (!runs.empty() && runs.back().first + quint64(runs.back().second.size()) > address) {
            lineNumber = 0;
            return fail(HexRecords::tr("Records overlap at address 0x%1.").arg(QString::number(address, 16).toUpper()));
        } else runs.emplace_back(address, std::move(bytes));
    }
    const quint64 base = runs.front().first;
    const quint64 top = runs.back().first + quint64(runs.back().second.size());
    if (top - base > quint64(maxSpan)) {
        lineNumber = 0;
        return fail(HexRecords::tr("The addresses span %1 MB, more than %2 MB.").arg((top - base) >> 20).arg(maxSpan >> 20));
    }
    Image& image = result.image;
    image.base = base;
    image.bytes = QByteArray(qsizetype(top - base), fill);
    for (const auto& [address, bytes] : runs) {
        std::copy(bytes.cbegin(), bytes.cend(), image.bytes.begin() + qsizetype(address - base));
        image.ranges.emplace_back(address, address + quint64(bytes.size()));
    }
    return result;
}

WriteResult write(Format format, QByteArrayView bytes, quint64 base, std::optional<quint64> start, int perLine, const QByteArray& header) {
    WriteResult result;
    const quint64 top = base + quint64(bytes.size());
    if (format == Format::IntelHex) {
        if (top > (quint64(1) << 32)) {
            result.error = HexRecords::tr("Intel HEX has addresses of 32 bits: up to 0xFFFFFFFF.");
            return result;
        }
        if (perLine <= 0) perLine = 16;
        perLine = std::min(perLine, 255);
        QByteArray& out = result.text;
        auto record = [&out](int type, quint64 address, QByteArrayView payload) {
            QByteArray b;
            b.append(char(payload.size()));
            b.append(char((address >> 8) & 0xFF));
            b.append(char(address & 0xFF));
            b.append(char(type));
            b.append(payload);
            uchar sum = 0;
            for (const char c : b) sum = uchar(sum + uchar(c));
            b.append(char(uchar(-sum)));
            out.append(':');
            out.append(b.toHex().toUpper());
            out.append("\r\n");
        };
        quint64 upper = 0;
        qsizetype i = 0;
        while (i < bytes.size()) {
            const quint64 address = base + quint64(i);
            if ((address >> 16) != upper) {
                upper = address >> 16;
                const char u[2] = {char((upper >> 8) & 0xFF), char(upper & 0xFF)};
                record(4, 0, QByteArrayView(u, 2));
            }
            // Not across a 64 KB boundary: the address of a record is 16 bits.
            const qsizetype n = std::min<qsizetype>({perLine, bytes.size() - i, qsizetype(0x10000 - (address & 0xFFFF))});
            record(0, address & 0xFFFF, bytes.sliced(i, n));
            i += n;
        }
        if (start) {
            const char s[4] = {char((*start >> 24) & 0xFF), char((*start >> 16) & 0xFF), char((*start >> 8) & 0xFF), char(*start & 0xFF)};
            record(5, 0, QByteArrayView(s, 4));
        }
        record(1, 0, {});
        return result;
    }
    if (perLine <= 0) perLine = 32;
    const quint64 last = std::max(top, start.value_or(0));
    const int width = last <= 0x10000 ? 2 : last <= 0x1000000 ? 3 : 4;
    if (last > (quint64(1) << 32)) {
        result.error = HexRecords::tr("S-record has addresses of 32 bits: up to 0xFFFFFFFF.");
        return result;
    }
    perLine = std::min(perLine, 255 - width - 1);
    QByteArray& out = result.text;
    auto record = [&out](int type, int width, quint64 address, QByteArrayView payload) {
        QByteArray b;
        b.append(char(width + payload.size() + 1));
        for (int k = width - 1; k >= 0; --k) b.append(char((address >> (8 * k)) & 0xFF));
        b.append(payload);
        uchar sum = 0;
        for (const char c : b) sum = uchar(sum + uchar(c));
        b.append(char(uchar(~sum)));
        out.append('S');
        out.append(char('0' + type));
        out.append(b.toHex().toUpper());
        out.append('\n');
    };
    record(0, 2, 0, header.left(64));
    const int dataType = width - 1;  // S1, S2, S3
    qint64 count = 0;
    for (qsizetype i = 0; i < bytes.size(); i += perLine, ++count)
        record(dataType, width, base + quint64(i), bytes.sliced(i, std::min<qsizetype>(perLine, bytes.size() - i)));
    if (count <= 0xFFFF) record(5, 2, quint64(count), {});
    else if (count <= 0xFFFFFF) record(6, 3, quint64(count), {});
    record(10 - dataType, width, start.value_or(0), {});  // S9, S8, S7
    return result;
}

}  // namespace plumacode::records

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// HX-32: Intel HEX and Motorola S-record, the text files firmware comes in: each line some bytes
// and the address they go to, with a checksum. Read as the bytes they describe, from the lowest
// address (gaps filled, as erased flash, with FF), and written from bytes and a base address.

#pragma once

#include <QByteArray>
#include <QString>

#include <optional>
#include <utility>
#include <vector>

namespace plumacode::records {

enum class Format { IntelHex, SRecord };
QString formatName(Format format);
// From the first line's first character (":" or "S").
std::optional<Format> detect(QByteArrayView text);

struct Image {
    Format format = Format::IntelHex;
    quint64 base = 0;  // the lowest address with data
    QByteArray bytes;  // from base to the highest, gaps filled
    // The address ranges that had data, [start, end), sorted and joined.
    std::vector<std::pair<quint64, quint64>> ranges;
    std::optional<quint64> start;  // the start address (entry point), if given
    QByteArray header;             // S-record's S0 text
};

struct ReadResult {
    Image image;
    QString error;  // empty when it worked
    int line = 0;   // where the error is
    bool ok() const { return error.isEmpty(); }
};

// Addresses more than `maxSpan` apart are refused (a gap of gigabytes would be filled).
ReadResult read(QByteArrayView text, char fill = char(0xFF), qint64 maxSpan = qint64(256) << 20);

struct WriteResult {
    QByteArray text;
    QString error;
    bool ok() const { return error.isEmpty(); }
};
// `bytes` at `base`, `perLine` bytes a record (16 for Intel HEX, 32 for S-record by default),
// with the start address and the S0 header if given; lines end in CRLF in Intel HEX (as tools
// write it) and LF in S-record.
WriteResult write(Format format, QByteArrayView bytes, quint64 base, std::optional<quint64> start = {}, int perLine = 0,
                  const QByteArray& header = QByteArrayLiteral("PlumaCode"));

}  // namespace plumacode::records

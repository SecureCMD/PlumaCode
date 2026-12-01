// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// HX-33: the changes made to a file in the hex editor as a patch, and patches applied. IPS (the
// classic one of ROM hacking: offsets of 24 bits, so files up to 16 MB, with run-length records
// and the truncation extension) and BPS (any size; copies from the original as well as new
// bytes, so inserting does not make the rest a change; CRC-32 of the original, the result and
// the patch).

#pragma once

#include <QByteArray>
#include <QString>

#include <optional>

namespace plumacode {

class ByteBuffer;

namespace patches {

enum class Format { Ips, Bps };

struct Result {
    QByteArray bytes;
    QString error;  // empty when it worked
    bool ok() const { return error.isEmpty(); }
};

// The patch that turns the bytes `buffer` was opened with into its current ones.
Result create(const ByteBuffer& buffer, Format format);
// The same from two arrays (IPS; BPS with only source and target reads).
Result create(QByteArrayView original, QByteArrayView modified, Format format);
// `source` with `patch` applied; the format is read from the patch.
Result apply(QByteArrayView source, QByteArrayView patch);
std::optional<Format> detect(QByteArrayView patch);

}  // namespace patches
}  // namespace plumacode

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// HX-28: the hex editor's selection decompressed or decoded, and compressed or encoded: zlib,
// raw deflate and gzip (with the zlib that libgit2 bundles), .xz and .lzma (liblzma), Base64
// and hex digits in text. In a library of its own (plumacodecs), so that the core stays
// without them.

#pragma once

#include <QByteArray>
#include <QString>

#include <optional>
#include <vector>

namespace plumacode::codecs {

enum class Codec { Zlib, Deflate, Gzip, Xz, Lzma, Base64, HexText };
const std::vector<Codec>& allCodecs();
QString codecName(Codec codec);
// "zlib", "deflate"…: for commands and tests.
QString codecId(Codec codec);

struct Result {
    QByteArray bytes;
    QString error;  // empty when it worked
    bool ok() const { return error.isEmpty(); }
};

// Output larger than this is refused (a small file can claim to expand to gigabytes).
inline constexpr qint64 kMaxOutput = qint64(512) << 20;

Result decode(Codec codec, QByteArrayView bytes, qint64 maxOutput = kMaxOutput);
Result encode(Codec codec, QByteArrayView bytes);
// The codec the first bytes say (gzip, xz, zlib, lzma), if any.
std::optional<Codec> detect(QByteArrayView bytes);

}  // namespace plumacode::codecs

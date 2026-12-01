// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "core/HexCodecs.h"

#include <QCoreApplication>

#include <cctype>
#include <limits>

#include <lzma.h>
#include <zlib.h>

#include "core/HexTools.h"

namespace plumacode::codecs {

namespace {

// The messages' translation context.
struct HexCodecs {
    Q_DECLARE_TR_FUNCTIONS(HexCodecs)
};

QString tooLarge() {
    return HexCodecs::tr("The result would be larger than 512 MB.");
}

// zlib's inflate or deflate over all of `in`; `windowBits` picks the wrapper (15 zlib, -15 raw).
Result zlibInflate(QByteArrayView in, int windowBits, qint64 maxOutput, qsizetype* consumed = nullptr) {
    z_stream z{};
    if (inflateInit2(&z, windowBits) != Z_OK) return {{}, HexCodecs::tr("Could not start zlib.")};
    QByteArray out;
    z.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(in.data()));
    z.avail_in = uInt(std::min<qsizetype>(in.size(), std::numeric_limits<uInt>::max()));
    int status = Z_OK;
    char chunk[64 * 1024];
    while (status == Z_OK) {
        z.next_out = reinterpret_cast<Bytef*>(chunk);
        z.avail_out = sizeof chunk;
        status = inflate(&z, Z_NO_FLUSH);
        if (status != Z_OK && status != Z_STREAM_END) break;
        out.append(chunk, qsizetype(sizeof chunk - z.avail_out));
        if (out.size() > maxOutput) {
            inflateEnd(&z);
            return {{}, tooLarge()};
        }
        if (status == Z_OK && z.avail_in == 0 && z.avail_out != 0) {
            status = Z_BUF_ERROR;  // the data ends before the stream does
            break;
        }
    }
    if (consumed) *consumed = qsizetype(z.total_in);
    inflateEnd(&z);
    if (status != Z_STREAM_END) {
        if (status == Z_BUF_ERROR) return {{}, HexCodecs::tr("The compressed data ends too soon.")};
        return {{}, HexCodecs::tr("Not valid compressed data (%1).").arg(QString::fromLatin1(z.msg ? z.msg : "zlib"))};
    }
    return {out, {}};
}

Result zlibDeflate(QByteArrayView in, int windowBits) {
    z_stream z{};
    if (deflateInit2(&z, Z_BEST_COMPRESSION, Z_DEFLATED, windowBits, 8, Z_DEFAULT_STRATEGY) != Z_OK)
        return {{}, HexCodecs::tr("Could not start zlib.")};
    QByteArray out(qsizetype(deflateBound(&z, uLong(in.size()))), Qt::Uninitialized);
    z.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(in.data()));
    z.avail_in = uInt(in.size());
    z.next_out = reinterpret_cast<Bytef*>(out.data());
    z.avail_out = uInt(out.size());
    const int status = deflate(&z, Z_FINISH);
    out.truncate(qsizetype(z.total_out));
    deflateEnd(&z);
    if (status != Z_STREAM_END) return {{}, HexCodecs::tr("Could not compress the bytes.")};
    return {out, {}};
}

quint32 le32(QByteArrayView b, qsizetype at) {
    return quint32(uchar(b[at])) | quint32(uchar(b[at + 1])) << 8 | quint32(uchar(b[at + 2])) << 16 |
           quint32(uchar(b[at + 3])) << 24;
}

// RFC 1952: the header (with its optional fields), raw deflate, then CRC-32 and size. The zlib
// libgit2 bundles is built without gzip, so the wrapper is read here.
Result gunzip(QByteArrayView in, qint64 maxOutput) {
    QByteArray all;
    qsizetype at = 0;
    while (at < in.size()) {  // members one after the other make one file
        const QByteArrayView b = in.sliced(at);
        if (b.size() < 18 || uchar(b[0]) != 0x1F || uchar(b[1]) != 0x8B)
            return {{}, all.isEmpty() ? HexCodecs::tr("Not gzip data: it starts with 1F 8B.") : HexCodecs::tr("There is something after the gzip data.")};
        if (b[2] != 8) return {{}, HexCodecs::tr("Not deflate inside the gzip data.")};
        const uchar flags = uchar(b[3]);
        qsizetype p = 10;
        if (flags & 4) {  // FEXTRA
            if (p + 2 > b.size()) return {{}, HexCodecs::tr("The compressed data ends too soon.")};
            p += 2 + (uchar(b[p]) | uchar(b[p + 1]) << 8);
        }
        for (const uchar f : {uchar(8), uchar(16)})  // FNAME, FCOMMENT: zero-terminated
            if (flags & f) {
                while (p < b.size() && b[p] != 0) ++p;
                ++p;
            }
        if (flags & 2) p += 2;  // FHCRC
        if (p >= b.size()) return {{}, HexCodecs::tr("The compressed data ends too soon.")};
        qsizetype used = 0;
        Result r = zlibInflate(b.sliced(p), -15, maxOutput - all.size(), &used);
        if (!r.ok()) return r;
        p += used;
        if (p + 8 > b.size()) return {{}, HexCodecs::tr("The compressed data ends too soon.")};
        if (le32(b, p) != hextools::crc32(r.bytes)) return {{}, HexCodecs::tr("The CRC-32 of the gzip data does not match.")};
        if (le32(b, p + 4) != quint32(r.bytes.size())) return {{}, HexCodecs::tr("The size in the gzip data does not match.")};
        all += r.bytes;
        at += p + 8;
    }
    return {all, {}};
}

Result gzip(QByteArrayView in) {
    Result r = zlibDeflate(in, -15);
    if (!r.ok()) return r;
    QByteArray out = QByteArray::fromHex("1F8B08000000000002FF");  // no name, no time, best compression, unknown OS
    out += r.bytes;
    const quint32 crc = hextools::crc32(in);
    const quint32 size = quint32(in.size());
    for (const quint32 v : {crc, size})
        for (int i = 0; i < 4; ++i) out.append(char((v >> (8 * i)) & 0xFF));
    return {out, {}};
}

QString lzmaError(lzma_ret ret, const QString& name) {
    switch (ret) {
    case LZMA_FORMAT_ERROR: return HexCodecs::tr("Not %1 data.").arg(name);
    case LZMA_DATA_ERROR: return HexCodecs::tr("The %1 data is damaged.").arg(name);
    case LZMA_BUF_ERROR: return HexCodecs::tr("The compressed data ends too soon.");
    case LZMA_MEMLIMIT_ERROR:
    case LZMA_MEM_ERROR: return HexCodecs::tr("Not enough memory.");
    case LZMA_OPTIONS_ERROR: return HexCodecs::tr("The %1 data uses options this version does not know.").arg(name);
    default: return HexCodecs::tr("Not valid %1 data.").arg(name);
    }
}

Result lzmaRun(lzma_stream& s, QByteArrayView in, qint64 maxOutput, const QString& name) {
    QByteArray out;
    s.next_in = reinterpret_cast<const uint8_t*>(in.data());
    s.avail_in = size_t(in.size());
    uint8_t chunk[64 * 1024];
    lzma_ret ret = LZMA_OK;
    while (ret == LZMA_OK) {
        s.next_out = chunk;
        s.avail_out = sizeof chunk;
        ret = lzma_code(&s, LZMA_FINISH);
        out.append(reinterpret_cast<const char*>(chunk), qsizetype(sizeof chunk - s.avail_out));
        if (out.size() > maxOutput) {
            lzma_end(&s);
            return {{}, tooLarge()};
        }
    }
    lzma_end(&s);
    if (ret != LZMA_STREAM_END) return {{}, lzmaError(ret, name)};
    return {out, {}};
}

}  // namespace

const std::vector<Codec>& allCodecs() {
    static const std::vector<Codec> all{Codec::Zlib, Codec::Deflate, Codec::Gzip, Codec::Xz, Codec::Lzma, Codec::Base64, Codec::HexText};
    return all;
}

QString codecName(Codec codec) {
    switch (codec) {
    case Codec::Zlib: return QStringLiteral("zlib");
    case Codec::Deflate: return HexCodecs::tr("Deflate (raw)");
    case Codec::Gzip: return QStringLiteral("gzip");
    case Codec::Xz: return QStringLiteral("xz");
    case Codec::Lzma: return QStringLiteral("LZMA (.lzma)");
    case Codec::Base64: return QStringLiteral("Base64");
    case Codec::HexText: return HexCodecs::tr("Hex digits");
    }
    return {};
}

QString codecId(Codec codec) {
    switch (codec) {
    case Codec::Zlib: return QStringLiteral("zlib");
    case Codec::Deflate: return QStringLiteral("deflate");
    case Codec::Gzip: return QStringLiteral("gzip");
    case Codec::Xz: return QStringLiteral("xz");
    case Codec::Lzma: return QStringLiteral("lzma");
    case Codec::Base64: return QStringLiteral("base64");
    case Codec::HexText: return QStringLiteral("hex");
    }
    return {};
}

Result decode(Codec codec, QByteArrayView bytes, qint64 maxOutput) {
    switch (codec) {
    case Codec::Zlib: return zlibInflate(bytes, 15, maxOutput);
    case Codec::Deflate: return zlibInflate(bytes, -15, maxOutput);
    case Codec::Gzip: return gunzip(bytes, maxOutput);
    case Codec::Xz: {
        lzma_stream s = LZMA_STREAM_INIT;
        if (lzma_stream_decoder(&s, UINT64_MAX, LZMA_CONCATENATED) != LZMA_OK) return {{}, HexCodecs::tr("Could not start liblzma.")};
        return lzmaRun(s, bytes, maxOutput, QStringLiteral("xz"));
    }
    case Codec::Lzma: {
        lzma_stream s = LZMA_STREAM_INIT;
        if (lzma_alone_decoder(&s, UINT64_MAX) != LZMA_OK) return {{}, HexCodecs::tr("Could not start liblzma.")};
        return lzmaRun(s, bytes, maxOutput, QStringLiteral("LZMA"));
    }
    case Codec::Base64: {
        const QByteArray text = bytes.toByteArray().simplified().replace(' ', QByteArray());
        const auto r = QByteArray::fromBase64Encoding(text, QByteArray::AbortOnBase64DecodingErrors);
        if (!r) return {{}, HexCodecs::tr("Not Base64 text.")};
        return {*r, {}};
    }
    case Codec::HexText: {
        QByteArray digits;
        QByteArray text = bytes.toByteArray();
        text.replace("0x", " ").replace("0X", " ");
        for (const char c : std::as_const(text)) {
            if (std::isxdigit(uchar(c))) digits.append(c);
            else if (!(std::isspace(uchar(c)) || c == ',' || c == ':' || c == '-' || c == ';'))
                return {{}, HexCodecs::tr("Not hex digits: “%1”.").arg(QChar::fromLatin1(c))};
        }
        if (digits.size() % 2) return {{}, HexCodecs::tr("An odd number of hex digits.")};
        return {QByteArray::fromHex(digits), {}};
    }
    }
    return {};
}

Result encode(Codec codec, QByteArrayView bytes) {
    switch (codec) {
    case Codec::Zlib: return zlibDeflate(bytes, 15);
    case Codec::Deflate: return zlibDeflate(bytes, -15);
    case Codec::Gzip: return gzip(bytes);
    case Codec::Xz: {
        lzma_stream s = LZMA_STREAM_INIT;
        if (lzma_easy_encoder(&s, 6, LZMA_CHECK_CRC64) != LZMA_OK) return {{}, HexCodecs::tr("Could not start liblzma.")};
        return lzmaRun(s, bytes, std::numeric_limits<qint64>::max(), QStringLiteral("xz"));
    }
    case Codec::Lzma: {
        lzma_options_lzma options;
        lzma_lzma_preset(&options, 6);
        lzma_stream s = LZMA_STREAM_INIT;
        if (lzma_alone_encoder(&s, &options) != LZMA_OK) return {{}, HexCodecs::tr("Could not start liblzma.")};
        return lzmaRun(s, bytes, std::numeric_limits<qint64>::max(), QStringLiteral("LZMA"));
    }
    case Codec::Base64: return {bytes.toByteArray().toBase64(), {}};
    case Codec::HexText: return {bytes.toByteArray().toHex(' ').toUpper(), {}};
    }
    return {};
}

std::optional<Codec> detect(QByteArrayView b) {
    auto starts = [&](const char* hex) {
        const QByteArray magic = QByteArray::fromHex(hex);
        return b.size() >= magic.size() && b.first(magic.size()) == magic;
    };
    if (starts("1F8B08")) return Codec::Gzip;
    if (starts("FD377A585A00")) return Codec::Xz;
    // zlib: CMF 0x78 (deflate, 32 KB window) and a header checksum.
    if (b.size() >= 2 && uchar(b[0]) == 0x78 && ((uchar(b[0]) << 8) | uchar(b[1])) % 31 == 0) return Codec::Zlib;
    // .lzma: the properties byte (lc+lp*9+pb*45 < 225, usually 0x5D) and a dictionary size.
    if (b.size() >= 13 && uchar(b[0]) == 0x5D && uchar(b[1]) == 0 && uchar(b[2]) == 0) return Codec::Lzma;
    return std::nullopt;
}

}  // namespace plumacode::codecs

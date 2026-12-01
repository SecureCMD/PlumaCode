// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "core/HexPatches.h"

#include <QCoreApplication>

#include <algorithm>
#include <vector>

#include "core/ByteBuffer.h"
#include "core/HexTools.h"

namespace plumacode::patches {

namespace {

struct HexPatches {
    Q_DECLARE_TR_FUNCTIONS(HexPatches)
};

constexpr qint64 kIpsLimit = 0xFFFFFF;  // the largest offset IPS writes
constexpr qint64 kIpsEof = 0x454F46;    // "EOF": an offset a record cannot start at

void put24(QByteArray& out, qint64 v) {
    out.append(char((v >> 16) & 0xFF));
    out.append(char((v >> 8) & 0xFF));
    out.append(char(v & 0xFF));
}

void put16(QByteArray& out, qint64 v) {
    out.append(char((v >> 8) & 0xFF));
    out.append(char(v & 0xFF));
}

void put32le(QByteArray& out, quint32 v) {
    for (int i = 0; i < 4; ++i) out.append(char((v >> (8 * i)) & 0xFF));
}

quint32 get32le(QByteArrayView b, qsizetype at) {
    return quint32(uchar(b[at])) | quint32(uchar(b[at + 1])) << 8 | quint32(uchar(b[at + 2])) << 16 |
           quint32(uchar(b[at + 3])) << 24;
}

// BPS's numbers: 7 bits a byte, the last one with the high bit, each continuation one less.
void putNumber(QByteArray& out, quint64 v) {
    for (;;) {
        const quint64 x = v & 0x7F;
        v >>= 7;
        if (v == 0) {
            out.append(char(0x80 | x));
            return;
        }
        out.append(char(x));
        --v;
    }
}

std::optional<quint64> getNumber(QByteArrayView b, qsizetype& at) {
    quint64 v = 0;
    quint64 shift = 1;
    for (int i = 0; i < 10; ++i) {
        if (at >= b.size()) return std::nullopt;
        const uchar x = uchar(b[at++]);
        v += (x & 0x7F) * shift;
        if (x & 0x80) return v;
        shift <<= 7;
        v += shift;
    }
    return std::nullopt;
}

Result createIps(QByteArrayView original, QByteArrayView modified) {
    if (modified.size() > kIpsLimit + 1 || original.size() > kIpsLimit + 1)
        return {{}, HexPatches::tr("IPS patches are for files up to 16 MB; use BPS.")};
    QByteArray out("PATCH");
    const qsizetype n = modified.size();
    auto differs = [&](qsizetype i) { return i >= original.size() || modified[i] != original[i]; };
    qsizetype i = 0;
    while (i < n) {
        if (!differs(i)) {
            ++i;
            continue;
        }
        qsizetype start = i;
        if (start == kIpsEof) --start;  // "EOF" would end the patch: the byte before too
        // The run of changes, joining changes fewer than 6 bytes apart (a record costs 5).
        qsizetype end = i + 1;
        while (end < n && end - start < 0xFFFF) {
            if (differs(end)) {
                ++end;
                continue;
            }
            qsizetype same = end;
            while (same < n && same - end < 6 && !differs(same)) ++same;
            if (same < n && same - end < 6 && differs(same) && same - start < 0xFFFF) end = same;
            else break;
        }
        end = std::min(end, start + 0xFFFF);
        const QByteArrayView run = modified.sliced(start, end - start);
        const bool repeated = run.size() >= 8 && std::all_of(run.begin(), run.end(), [&](char c) { return c == run[0]; });
        put24(out, start);
        if (repeated) {
            put16(out, 0);
            put16(out, run.size());
            out.append(run[0]);
        } else {
            put16(out, run.size());
            out.append(run.data(), run.size());
        }
        i = end;
    }
    out.append("EOF");
    if (modified.size() < original.size()) put24(out, modified.size());  // truncation
    return {out, {}};
}

Result applyIps(QByteArrayView source, QByteArrayView patch) {
    QByteArray out = source.toByteArray();
    qsizetype at = 5;
    auto bad = [] { return Result{{}, HexPatches::tr("The IPS patch is damaged.")}; };
    for (;;) {
        if (at + 3 > patch.size()) return bad();
        if (patch.sliced(at, 3) == "EOF") {
            at += 3;
            break;
        }
        const qint64 offset = qint64(uchar(patch[at])) << 16 | qint64(uchar(patch[at + 1])) << 8 | uchar(patch[at + 2]);
        at += 3;
        if (at + 2 > patch.size()) return bad();
        qint64 size = qint64(uchar(patch[at])) << 8 | uchar(patch[at + 1]);
        at += 2;
        QByteArray data;
        if (size == 0) {
            if (at + 3 > patch.size()) return bad();
            size = qint64(uchar(patch[at])) << 8 | uchar(patch[at + 1]);
            data = QByteArray(size, patch[at + 2]);
            at += 3;
        } else {
            if (at + size > patch.size()) return bad();
            data = patch.sliced(at, size).toByteArray();
            at += size;
        }
        if (offset + size > out.size()) out.resize(offset + size, '\0');
        std::copy(data.cbegin(), data.cend(), out.begin() + offset);
    }
    if (at + 3 <= patch.size()) {
        const qint64 size = qint64(uchar(patch[at])) << 16 | qint64(uchar(patch[at + 1])) << 8 | uchar(patch[at + 2]);
        if (size < out.size()) out.truncate(size);
    }
    return {out, {}};
}

enum BpsAction { SourceRead = 0, TargetRead = 1, SourceCopy = 2, TargetCopy = 3 };

void putAction(QByteArray& out, BpsAction action, qint64 length) {
    putNumber(out, (quint64(length - 1) << 2) | quint64(action));
}

QByteArray bpsHeader(qint64 sourceSize, qint64 targetSize) {
    QByteArray out("BPS1");
    putNumber(out, quint64(sourceSize));
    putNumber(out, quint64(targetSize));
    putNumber(out, 0);  // no metadata
    return out;
}

void bpsFooter(QByteArray& out, quint32 sourceCrc, quint32 targetCrc) {
    put32le(out, sourceCrc);
    put32le(out, targetCrc);
    put32le(out, hextools::crc32(out));
}

Result applyBps(QByteArrayView source, QByteArrayView patch) {
    auto bad = [] { return Result{{}, HexPatches::tr("The BPS patch is damaged.")}; };
    if (patch.size() < 4 + 3 + 12) return bad();
    const qsizetype end = patch.size() - 12;
    if (get32le(patch, end + 8) != hextools::crc32(patch.first(end + 8))) return bad();
    qsizetype at = 4;
    const auto sourceSize = getNumber(patch, at);
    const auto targetSize = getNumber(patch, at);
    const auto metadata = getNumber(patch, at);
    if (!sourceSize || !targetSize || !metadata || *targetSize > quint64(512) << 20) return bad();
    at += qsizetype(*metadata);
    if (*sourceSize != quint64(source.size()) || get32le(patch, end) != hextools::crc32(source))
        return {{}, HexPatches::tr("This patch is for other bytes: the original's size or CRC-32 differs.")};
    QByteArray out(qsizetype(*targetSize), '\0');
    qint64 outAt = 0;
    qint64 sourceRel = 0;
    qint64 targetRel = 0;
    while (at < end) {
        const auto data = getNumber(patch, at);
        if (!data) return bad();
        const int action = int(*data & 3);
        const qint64 length = qint64(*data >> 2) + 1;
        if (length <= 0 || outAt + length > out.size()) return bad();
        switch (action) {
        case SourceRead:
            if (outAt + length > source.size()) return bad();
            std::copy_n(source.data() + outAt, length, out.data() + outAt);
            break;
        case TargetRead:
            if (at + length > end) return bad();
            std::copy_n(patch.data() + at, length, out.data() + outAt);
            at += length;
            break;
        case SourceCopy:
        case TargetCopy: {
            const auto rel = getNumber(patch, at);
            if (!rel) return bad();
            const qint64 delta = (*rel & 1 ? -1 : 1) * qint64(*rel >> 1);
            qint64& base = action == SourceCopy ? sourceRel : targetRel;
            base += delta;
            if (action == SourceCopy) {
                if (base < 0 || base + length > source.size()) return bad();
                std::copy_n(source.data() + base, length, out.data() + outAt);
            } else {
                if (base < 0 || base >= outAt) return bad();
                for (qint64 i = 0; i < length; ++i) out[outAt + i] = out[base + i];  // may overlap: byte by byte
            }
            base += length;
            break;
        }
        }
        outAt += length;
    }
    if (outAt != out.size() || get32le(patch, end + 4) != hextools::crc32(out)) return bad();
    return {out, {}};
}

}  // namespace

std::optional<Format> detect(QByteArrayView patch) {
    if (patch.startsWith("PATCH")) return Format::Ips;
    if (patch.startsWith("BPS1")) return Format::Bps;
    return std::nullopt;
}

Result create(QByteArrayView original, QByteArrayView modified, Format format) {
    if (format == Format::Ips) return createIps(original, modified);
    QByteArray out = bpsHeader(original.size(), modified.size());
    qsizetype i = 0;
    while (i < modified.size()) {
        const bool same = i < original.size() && modified[i] == original[i];
        qsizetype j = i + 1;
        while (j < modified.size() && (j < original.size() && modified[j] == original[j]) == same) ++j;
        putAction(out, same ? SourceRead : TargetRead, j - i);
        if (!same) out.append(modified.data() + i, j - i);
        i = j;
    }
    bpsFooter(out, hextools::crc32(original), hextools::crc32(modified));
    return {out, {}};
}

Result create(const ByteBuffer& buffer, Format format) {
    if (!buffer.isComplete()) return {{}, HexPatches::tr("Read all the file first.")};
    const QByteArray original = buffer.readOriginal(0, buffer.originalSize());
    if (format == Format::Ips) return createIps(original, buffer.bytes());
    // BPS from the pieces: what comes from the original is copied from it, wherever it is now.
    QByteArray out = bpsHeader(original.size(), buffer.size());
    qint64 outAt = 0;
    qint64 sourceRel = 0;
    for (const ByteBuffer::Span& s : buffer.spans()) {
        if (s.length <= 0) continue;
        if (s.added) {
            putAction(out, TargetRead, s.length);
            out += buffer.read(outAt, s.length);
        } else if (s.start == outAt) {
            putAction(out, SourceRead, s.length);
        } else {
            putAction(out, SourceCopy, s.length);
            const qint64 delta = s.start - sourceRel;
            putNumber(out, (quint64(delta < 0 ? -delta : delta) << 1) | (delta < 0 ? 1 : 0));
            sourceRel = s.start + s.length;
        }
        outAt += s.length;
    }
    bpsFooter(out, hextools::crc32(original), hextools::crc32(buffer.bytes()));
    return {out, {}};
}

Result apply(QByteArrayView source, QByteArrayView patch) {
    const std::optional<Format> format = detect(patch);
    if (!format) return {{}, HexPatches::tr("Not an IPS or BPS patch.")};
    return *format == Format::Ips ? applyIps(source, patch) : applyBps(source, patch);
}

}  // namespace plumacode::patches

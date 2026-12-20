// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// HX-30: more structure templates: GIF, JPEG, BMP, RIFF (WAV, AVI, WebP), ISO BMFF (MP4, MOV,
// HEIF), PDF, SQLite, gzip, tar, Java class, DEX and WebAssembly. Each reads only within the
// file and caps what the file counts, as the others (HexTemplatesInternal.h).

#include <QRegularExpression>

#include "core/HexTemplatesInternal.h"
#include "core/HexTools.h"

namespace plumacode::templates::detail {

namespace {

QString fourCc(const QByteArray& b) {
    QString out;
    for (const char c : b) out += (uchar(c) >= 0x20 && uchar(c) < 0x7F) ? QChar::fromLatin1(c) : QChar(u'·');
    return out;
}

// Unsigned LEB128 (WebAssembly, DEX); nullopt past the end or longer than 10 bytes.
std::optional<quint64> uleb(const Reader& r, qint64& at) {
    quint64 v = 0;
    for (int shift = 0; shift < 70; shift += 7) {
        const std::optional<quint64> b = r.u(at, 1);
        if (!b) return std::nullopt;
        ++at;
        v |= quint64(*b & 0x7F) << shift;
        if (!(*b & 0x80)) return v;
    }
    return std::nullopt;
}

// The next `pattern` at or after `from` within `limit` bytes; -1 when none.
qint64 findAfter(const Reader& r, QByteArrayView pattern, qint64 from, qint64 limit = qint64(64) << 20) {
    const std::optional<qint64> at = r.buffer().find(pattern, from);
    return at && *at - from <= limit ? *at : -1;
}

Field ends(const QString& name, qint64 offset) {
    Field f = group(name, offset, 0, note(QT_TRANSLATE_NOOP("HexTemplates", "(the file ends here)")));
    f.problem = true;
    return f;
}

}  // namespace

// --- GIF -----------------------------------------------------------------------------------

std::vector<Field> parseGif(const ByteBuffer& buffer) {
    Reader r(buffer, false);
    std::vector<Field> out;
    const QByteArray sig = r.bytes(0, 6);
    if (sig != "GIF87a" && sig != "GIF89a") return out;
    out.push_back(group(QStringLiteral("Header"), 0, 6, QString::fromLatin1(sig)));
    Field screen = group(QStringLiteral("Logical screen"), 6, 7);
    Builder s{r, screen};
    s.number(QStringLiteral("Width"), 6, 2);
    s.number(QStringLiteral("Height"), 8, 2);
    const std::optional<quint64> packed = s.number(QStringLiteral("Flags"), 10, 1, true);
    s.number(QStringLiteral("Background colour"), 11, 1);
    s.number(QStringLiteral("Aspect ratio"), 12, 1);
    out.push_back(screen);
    qint64 at = 13;
    if (packed && (*packed & 0x80)) {
        const qint64 size = 3 * (qint64(1) << ((*packed & 7) + 1));
        out.push_back(group(QStringLiteral("Global colour table"), at, size, QStringLiteral("%1 colours").arg(size / 3)));
        at += size;
    }
    // Data sub-blocks: a size byte and that many bytes, until a zero.
    auto subBlocks = [&](qint64 from) -> qint64 {
        qint64 p = from;
        for (int n = 0; n < 1 << 20; ++n) {
            const std::optional<quint64> size = r.u(p, 1);
            if (!size) return -1;
            p += 1 + qint64(*size);
            if (*size == 0) return p;
        }
        return -1;
    };
    int images = 0;
    for (int n = 0; n < kMaxEntries; ++n) {
        const std::optional<quint64> kind = r.u(at, 1);
        if (!kind) {
            out.push_back(ends(QStringLiteral("Trailer"), at));
            break;
        }
        if (*kind == 0x3B) {
            out.push_back(group(QStringLiteral("Trailer"), at, 1));
            break;
        }
        if (*kind == 0x21) {
            static const Names labels{{0xF9, "graphic control"}, {0xFE, "comment"}, {0xFF, "application"}, {0x01, "plain text"}};
            const std::optional<quint64> label = r.u(at + 1, 1);
            const qint64 end = subBlocks(at + 2);
            Field e = group(QStringLiteral("Extension"), at, end < 0 ? r.size() - at : end - at);
            Builder b{r, e};
            b.number(QStringLiteral("Label"), at + 1, 1, true, &labels);
            if (label) {
                const auto it = labels.find(*label);
                e.value = it != labels.end() ? QLatin1String(it->second) : hex(*label);
                if (*label == 0xFF) e.value += QStringLiteral(": ") + r.text(at + 3, 11);
            }
            if (end < 0) e.problem = true;
            out.push_back(e);
            if (end < 0) break;
            at = end;
        } else if (*kind == 0x2C) {
            Field img = group(QStringLiteral("Image %1").arg(++images), at, 10);
            Builder b{r, img};
            b.number(QStringLiteral("Left"), at + 1, 2);
            b.number(QStringLiteral("Top"), at + 3, 2);
            const auto w = b.number(QStringLiteral("Width"), at + 5, 2);
            const auto h = b.number(QStringLiteral("Height"), at + 7, 2);
            const std::optional<quint64> flags = b.number(QStringLiteral("Flags"), at + 9, 1, true);
            if (w && h) img.value = QStringLiteral("%1×%2").arg(*w).arg(*h);
            qint64 p = at + 10;
            if (flags && (*flags & 0x80)) {
                const qint64 size = 3 * (qint64(1) << ((*flags & 7) + 1));
                b.bytes(QStringLiteral("Local colour table"), p, size);
                p += size;
            }
            b.number(QStringLiteral("LZW code size"), p, 1);
            const qint64 end = subBlocks(p + 1);
            b.bytes(QStringLiteral("Image data"), p + 1, end < 0 ? r.size() - p - 1 : end - p - 1);
            img.length = (end < 0 ? r.size() : end) - at;
            if (end < 0) img.problem = true;
            out.push_back(img);
            if (end < 0) break;
            at = end;
        } else {
            Field f = group(QStringLiteral("Unknown block"), at, 1, hex(*kind));
            f.problem = true;
            out.push_back(f);
            break;
        }
    }
    return out;
}

// --- JPEG ----------------------------------------------------------------------------------

std::vector<Field> parseJpeg(const ByteBuffer& buffer) {
    Reader r(buffer, true);
    std::vector<Field> out;
    if (r.u(0, 2) != std::optional<quint64>(0xFFD8)) return out;
    out.push_back(group(QStringLiteral("Start of image"), 0, 2, QStringLiteral("SOI")));
    static const std::map<int, const char*> names{
        {0xC0, "SOF0 (baseline)"}, {0xC1, "SOF1"}, {0xC2, "SOF2 (progressive)"}, {0xC4, "DHT (Huffman tables)"},
        {0xDB, "DQT (quantization tables)"}, {0xDD, "DRI"}, {0xDA, "SOS (start of scan)"}, {0xD9, "EOI (end of image)"},
        {0xE0, "APP0"}, {0xE1, "APP1"}, {0xE2, "APP2"}, {0xED, "APP13"}, {0xEE, "APP14"}, {0xFE, "COM (comment)"}};
    qint64 at = 2;
    for (int n = 0; n < kMaxEntries; ++n) {
        // Fill bytes (FF FF…) before a marker.
        while (r.u(at, 1) == std::optional<quint64>(0xFF) && r.u(at + 1, 1) == std::optional<quint64>(0xFF)) ++at;
        const std::optional<quint64> marker = r.u(at, 2);
        if (!marker) {
            out.push_back(ends(QStringLiteral("End of image"), at));
            break;
        }
        if ((*marker >> 8) != 0xFF) {
            Field f = group(QStringLiteral("Not a marker"), at, 2, hex(*marker));
            f.problem = true;
            out.push_back(f);
            break;
        }
        const int code = int(*marker & 0xFF);
        const auto it = names.find(code);
        QString name = it != names.end() ? QLatin1String(it->second) : QStringLiteral("Marker %1").arg(hex(quint64(code)));
        if (code == 0xD9) {
            out.push_back(group(name, at, 2));
            break;
        }
        if (code >= 0xD0 && code <= 0xD7) {  // restart markers, without a length
            at += 2;
            continue;
        }
        Field seg = group(name, at, 4);
        Builder b{r, seg};
        const std::optional<quint64> length = b.number(QStringLiteral("Length"), at + 2, 2);
        if (!length || *length < 2) {
            seg.problem = true;
            out.push_back(seg);
            break;
        }
        const qint64 data = at + 4;
        const qint64 dataLength = qint64(*length) - 2;
        if (code == 0xE0 || code == 0xE1) {
            const QString id = r.cString(data, 16);
            seg.value = id;
            if (id == QLatin1String("Exif")) seg.value = QStringLiteral("Exif");
        } else if (code == 0xC0 || code == 0xC1 || code == 0xC2) {
            b.number(QStringLiteral("Precision"), data, 1);
            const auto h = b.number(QStringLiteral("Height"), data + 1, 2);
            const auto w = b.number(QStringLiteral("Width"), data + 3, 2);
            b.number(QStringLiteral("Components"), data + 5, 1);
            if (w && h) seg.value = QStringLiteral("%1×%2").arg(*w).arg(*h);
        } else if (code == 0xFE) {
            seg.value = QString::fromLatin1(r.bytes(data, std::min<qint64>(dataLength, 120)));
        }
        b.bytes(QStringLiteral("Data"), data, dataLength);
        seg.length = 4 + dataLength;
        out.push_back(seg);
        at = data + dataLength;
        if (!r.has(data, dataLength)) break;
        if (code == 0xDA) {
            // The entropy-coded data: up to the next marker that is not FF00 or a restart.
            qint64 p = at;
            qint64 end = -1;
            for (int guard = 0; guard < 1 << 20; ++guard) {
                const qint64 ff = findAfter(r, "\xFF", p);
                if (ff < 0) break;
                const std::optional<quint64> next = r.u(ff + 1, 1);
                if (!next) break;
                if (*next == 0 || (*next >= 0xD0 && *next <= 0xD7) || *next == 0xFF) {
                    p = ff + 1;
                    continue;
                }
                end = ff;
                break;
            }
            Field scan = group(QStringLiteral("Scan data"), at, (end < 0 ? r.size() : end) - at);
            if (end < 0) scan.problem = true;
            out.push_back(scan);
            if (end < 0) break;
            at = end;
        }
    }
    return out;
}

// --- BMP -----------------------------------------------------------------------------------

std::vector<Field> parseBmp(const ByteBuffer& buffer) {
    Reader r(buffer, false);
    std::vector<Field> out;
    if (r.bytes(0, 2) != "BM") return out;
    Field file = group(QStringLiteral("File header"), 0, 14);
    Builder f{r, file};
    f.bytes(QStringLiteral("Signature"), 0, 2, QStringLiteral("BM"));
    f.number(QStringLiteral("File size"), 2, 4);
    f.number(QStringLiteral("Reserved"), 6, 4);
    const std::optional<quint64> pixels = f.number(QStringLiteral("Pixel data offset"), 10, 4, true);
    out.push_back(file);
    const std::optional<quint64> dibSize = r.u(14, 4);
    if (!dibSize) return out;
    static const Names compression{{0, "none"}, {1, "RLE8"}, {2, "RLE4"}, {3, "bit fields"}, {4, "JPEG"}, {5, "PNG"}, {6, "alpha bit fields"}};
    Field dib = group(QStringLiteral("DIB header"), 14, qint64(*dibSize));
    Builder d{r, dib};
    d.number(QStringLiteral("Header size"), 14, 4);
    std::optional<quint64> bpp;
    std::optional<quint64> colours;
    if (*dibSize >= 40) {
        const auto w = d.number(QStringLiteral("Width"), 18, 4);
        const auto h = r.u(22, 4);
        Field height = group(QStringLiteral("Height"), 22, 4);
        if (h) height.value = QString::number(qint32(quint32(*h))) + (qint32(quint32(*h)) < 0 ? QStringLiteral(" (top-down)") : QString());
        dib.children.push_back(height);
        d.number(QStringLiteral("Planes"), 26, 2);
        bpp = d.number(QStringLiteral("Bits per pixel"), 28, 2);
        d.number(QStringLiteral("Compression"), 30, 4, false, &compression);
        d.number(QStringLiteral("Image size"), 34, 4);
        d.number(QStringLiteral("Horizontal resolution"), 38, 4);
        d.number(QStringLiteral("Vertical resolution"), 42, 4);
        colours = d.number(QStringLiteral("Colours used"), 46, 4);
        d.number(QStringLiteral("Important colours"), 50, 4);
        // A height of -2^31 has no int opposite (found by fuzz_hex): taken as 64 bits.
        if (w && h && bpp) dib.value = QStringLiteral("%1×%2, %3 bits").arg(*w).arg(std::abs(qint64(qint32(quint32(*h))))).arg(*bpp);
    } else if (*dibSize == 12) {
        d.number(QStringLiteral("Width"), 18, 2);
        d.number(QStringLiteral("Height"), 20, 2);
        d.number(QStringLiteral("Planes"), 22, 2);
        bpp = d.number(QStringLiteral("Bits per pixel"), 24, 2);
    }
    out.push_back(dib);
    const qint64 table = 14 + qint64(*dibSize);
    if (bpp && *bpp <= 8 && pixels && qint64(*pixels) > table) {
        const qint64 n = colours && *colours ? qint64(*colours) : qint64(1) << *bpp;
        out.push_back(group(QStringLiteral("Colour table"), table, std::min<qint64>(n * 4, qint64(*pixels) - table), QStringLiteral("%1 colours").arg(n)));
    }
    if (pixels) {
        Field data = group(QStringLiteral("Pixel data"), qint64(*pixels), r.size() - qint64(*pixels));
        if (qint64(*pixels) > r.size()) {
            data.problem = true;
            data.value = note(QT_TRANSLATE_NOOP("HexTemplates", "(outside the file)"));
        }
        out.push_back(data);
    }
    return out;
}

// --- RIFF ----------------------------------------------------------------------------------

namespace {

void riffChunks(const Reader& r, qint64 from, qint64 end, Field& parent, int depth) {
    qint64 at = from;
    for (int n = 0; n < kMaxEntries && at + 8 <= end; ++n) {
        const QString id = fourCc(r.bytes(at, 4));
        const std::optional<quint64> size = r.u(at + 4, 4);
        if (!size) break;
        Field c = group(QStringLiteral("Chunk %1").arg(id), at, 8 + qint64(*size), id);
        Builder b{r, c};
        b.bytes(QStringLiteral("ID"), at, 4, id);
        b.number(QStringLiteral("Size"), at + 4, 4);
        const qint64 data = at + 8;
        if (data + qint64(*size) > end) c.problem = true;
        if ((id == QLatin1String("LIST") || id == QLatin1String("RIFF")) && *size >= 4 && depth < 6) {
            const QString type = fourCc(r.bytes(data, 4));
            b.bytes(QStringLiteral("Type"), data, 4, type);
            c.value = type;
            riffChunks(r, data + 4, std::min(end, data + qint64(*size)), c, depth + 1);
        } else if (id == QLatin1String("fmt ") && *size >= 16) {
            static const Names formats{{1, "PCM"}, {3, "IEEE float"}, {6, "A-law"}, {7, "µ-law"}, {0xFFFE, "extensible"}};
            b.number(QStringLiteral("Format"), data, 2, false, &formats);
            const auto channels = b.number(QStringLiteral("Channels"), data + 2, 2);
            const auto rate = b.number(QStringLiteral("Sample rate"), data + 4, 4);
            b.number(QStringLiteral("Byte rate"), data + 8, 4);
            b.number(QStringLiteral("Block align"), data + 12, 2);
            const auto bits = b.number(QStringLiteral("Bits per sample"), data + 14, 2);
            if (channels && rate && bits) c.value = QStringLiteral("%1 Hz, %2 bits, %3 channels").arg(*rate).arg(*bits).arg(*channels);
        } else {
            b.bytes(QStringLiteral("Data"), data, qint64(*size));
        }
        parent.children.push_back(c);
        at = data + qint64(*size) + qint64(*size & 1);  // padded to even
    }
}

}  // namespace

std::vector<Field> parseRiff(const ByteBuffer& buffer) {
    Reader r(buffer, false);
    std::vector<Field> out;
    if (r.bytes(0, 4) != "RIFF") return out;
    Field root;
    riffChunks(r, 0, r.size(), root, 0);
    return root.children;
}

// --- ISO BMFF ------------------------------------------------------------------------------

namespace {

void boxes(const Reader& r, qint64 from, qint64 end, Field& parent, int depth) {
    static const QStringList containers{QStringLiteral("moov"), QStringLiteral("trak"), QStringLiteral("mdia"), QStringLiteral("minf"),
                                        QStringLiteral("stbl"), QStringLiteral("udta"), QStringLiteral("edts"), QStringLiteral("dinf"),
                                        QStringLiteral("mvex"), QStringLiteral("moof"), QStringLiteral("traf"), QStringLiteral("ilst"),
                                        QStringLiteral("iprp"), QStringLiteral("ipco"), QStringLiteral("sinf"), QStringLiteral("schi")};
    qint64 at = from;
    for (int n = 0; n < kMaxEntries && at + 8 <= end; ++n) {
        std::optional<quint64> size = r.u(at, 4);
        const QString type = fourCc(r.bytes(at + 4, 4));
        if (!size) break;
        qint64 header = 8;
        Field box = group(QStringLiteral("Box %1").arg(type), at, 8, type);
        Builder b{r, box};
        b.number(QStringLiteral("Size"), at, 4);
        b.bytes(QStringLiteral("Type"), at + 4, 4, type);
        if (*size == 1) {
            size = b.number(QStringLiteral("Large size"), at + 8, 8);
            header = 16;
            if (!size) break;
        } else if (*size == 0) {
            size = quint64(end - at);  // to the end
        }
        if (*size < quint64(header)) {
            box.problem = true;
            parent.children.push_back(box);
            break;
        }
        const qint64 length = qint64(std::min<quint64>(*size, quint64(std::numeric_limits<qint64>::max() / 2)));
        box.length = length;
        if (at + length > end) box.problem = true;
        const qint64 data = at + header;
        const qint64 boxEnd = std::min(end, at + length);
        if (type == QLatin1String("ftyp")) {
            const QString major = fourCc(r.bytes(data, 4));
            b.bytes(QStringLiteral("Major brand"), data, 4, major);
            b.number(QStringLiteral("Minor version"), data + 4, 4);
            QStringList brands;
            for (qint64 p = data + 8; p + 4 <= boxEnd && brands.size() < 64; p += 4) brands << fourCc(r.bytes(p, 4));
            b.bytes(QStringLiteral("Compatible brands"), data + 8, std::max<qint64>(0, boxEnd - data - 8), brands.join(QStringLiteral(", ")));
            box.value = major;
        } else if (type == QLatin1String("mvhd") || type == QLatin1String("mdhd")) {
            const std::optional<quint64> version = b.number(QStringLiteral("Version"), data, 1);
            const bool wide = version == std::optional<quint64>(1);
            const qint64 p = data + 4 + (wide ? 16 : 8);
            const auto scale = b.number(QStringLiteral("Time scale"), p, 4);
            const auto duration = b.number(QStringLiteral("Duration"), p + 4, wide ? 8 : 4);
            if (scale && duration && *scale) box.value = QStringLiteral("%1 s").arg(double(*duration) / double(*scale), 0, 'f', 2);
        } else if (type == QLatin1String("tkhd")) {
            const std::optional<quint64> version = b.number(QStringLiteral("Version"), data, 1);
            const auto id = b.number(QStringLiteral("Track ID"), data + 4 + (version == std::optional<quint64>(1) ? 16 : 8), 4);
            if (id) box.value = QStringLiteral("track %1").arg(*id);
        } else if (type == QLatin1String("hdlr")) {
            const QString handler = fourCc(r.bytes(data + 8, 4));
            b.bytes(QStringLiteral("Handler"), data + 8, 4, handler);
            box.value = handler;
        } else if (type == QLatin1String("meta") && depth < 8) {
            b.number(QStringLiteral("Version and flags"), data, 4, true);
            boxes(r, data + 4, boxEnd, box, depth + 1);
        } else if (containers.contains(type) && depth < 8) {
            boxes(r, data, boxEnd, box, depth + 1);
        } else if (data < boxEnd) {
            b.bytes(QStringLiteral("Data"), data, boxEnd - data);
        }
        parent.children.push_back(box);
        at += length;
    }
}

}  // namespace

std::vector<Field> parseIsoBmff(const ByteBuffer& buffer) {
    Reader r(buffer, true);
    if (r.bytes(4, 4) != "ftyp") return {};
    Field root;
    boxes(r, 0, r.size(), root, 0);
    return root.children;
}

// --- PDF -----------------------------------------------------------------------------------

std::vector<Field> parsePdf(const ByteBuffer& buffer) {
    Reader r(buffer, true);
    std::vector<Field> out;
    if (!r.bytes(0, 5).startsWith("%PDF-")) return out;
    const qint64 eol = findAfter(r, "\n", 0, 64);
    out.push_back(group(QStringLiteral("Header"), 0, eol < 0 ? 8 : eol + 1, r.text(0, 8)));
    // The objects, from the cross-reference table that startxref points to; else found by
    // "N G obj" in the first 64 MB (a cross-reference stream, a damaged table).
    std::vector<std::pair<qint64, QString>> objects;
    const qint64 tailFrom = std::max<qint64>(0, r.size() - 1024);
    const QByteArray tail = r.bytes(tailFrom, r.size() - tailFrom);
    const qsizetype sx = tail.lastIndexOf("startxref");
    if (sx >= 0) {
        bool ok = false;
        const qint64 xref = tail.mid(sx + 9).trimmed().split('\n').value(0).trimmed().toLongLong(&ok);
        out.push_back(group(QStringLiteral("startxref"), tailFrom + sx, 9, ok ? hex(quint64(xref)) : QString()));
        if (ok && r.bytes(xref, 4) == "xref") {
            const QByteArray table = r.bytes(xref, std::min<qint64>(r.size() - xref, 1 << 20));
            const qsizetype trailer = table.indexOf("trailer");
            out.push_back(group(QStringLiteral("Cross-reference table"), xref, trailer < 0 ? table.size() : trailer));
            static const QRegularExpression entry(QStringLiteral("(\\d{10}) (\\d{5}) n"));
            static const QRegularExpression section(QStringLiteral("(?m)^(\\d+) (\\d+)\\s*$"));
            const QString text = QString::fromLatin1(table.left(trailer < 0 ? table.size() : trailer));
            int number = 0;
            for (const QString& line : text.split(u'\n')) {
                const QString l = line.trimmed();
                const auto s = section.match(l);
                if (s.hasMatch() && !l.contains(u'n') && !l.contains(u'f')) {
                    number = s.captured(1).toInt();
                    continue;
                }
                if (const auto m = entry.match(l); m.hasMatch()) {
                    objects.emplace_back(m.captured(1).toLongLong(), QString::number(number));
                    if (objects.size() >= size_t(kMaxEntries)) break;
                }
                if (l.size() >= 18) ++number;
            }
            if (trailer >= 0) {
                const qsizetype stop = table.indexOf("startxref", trailer);
                out.push_back(group(QStringLiteral("Trailer"), xref + trailer, (stop < 0 ? table.size() : stop) - trailer));
            }
        }
    }
    if (objects.empty()) {
        static const QRegularExpression obj(QStringLiteral("(?:^|[\\r\\n])(\\d+) (\\d+) obj\\b"));
        const QByteArray head = r.bytes(0, std::min<qint64>(r.size(), 64 << 20));
        const QString text = QString::fromLatin1(head);
        auto it = obj.globalMatch(text);
        while (it.hasNext() && objects.size() < size_t(kMaxEntries)) {
            const auto m = it.next();
            objects.emplace_back(m.capturedStart(1), m.captured(1));
        }
    }
    std::sort(objects.begin(), objects.end());
    for (size_t i = 0; i < objects.size(); ++i) {
        const auto& [offset, number] = objects[i];
        if (!r.has(offset, 1)) {
            out.push_back(problemField(QStringLiteral("Object %1").arg(number), std::min(offset, r.size())));
            continue;
        }
        const qint64 limit = i + 1 < objects.size() ? objects[i + 1].first : r.size();
        const qint64 end = findAfter(r, "endobj", offset, std::max<qint64>(0, limit - offset));
        Field f = group(QStringLiteral("Object %1").arg(number), offset, (end < 0 ? limit : end + 6) - offset);
        const QByteArray start = r.bytes(offset, std::min<qint64>(f.length, 200));
        static const QRegularExpression type(QStringLiteral("/Type\\s*/(\\w+)"));
        if (const auto m = type.match(QString::fromLatin1(start)); m.hasMatch()) f.value = m.captured(1);
        else if (start.contains("stream")) f.value = QStringLiteral("stream");
        out.push_back(f);
    }
    if (const qsizetype e = tail.lastIndexOf("%%EOF"); e >= 0) out.push_back(group(QStringLiteral("End of file"), tailFrom + e, 5, QStringLiteral("%%EOF")));
    return out;
}

// --- SQLite --------------------------------------------------------------------------------

std::vector<Field> parseSqlite(const ByteBuffer& buffer) {
    Reader r(buffer, true);
    std::vector<Field> out;
    if (r.bytes(0, 16) != QByteArray("SQLite format 3\0", 16)) return out;
    Field header = group(QStringLiteral("Database header"), 0, 100);
    Builder h{r, header};
    h.bytes(QStringLiteral("Magic"), 0, 16, QStringLiteral("SQLite format 3"));
    const std::optional<quint64> rawPage = h.number(QStringLiteral("Page size"), 16, 2);
    h.number(QStringLiteral("Write version"), 18, 1);
    h.number(QStringLiteral("Read version"), 19, 1);
    h.number(QStringLiteral("Reserved bytes"), 20, 1);
    h.number(QStringLiteral("File change counter"), 24, 4);
    const std::optional<quint64> pages = h.number(QStringLiteral("Pages"), 28, 4);
    h.number(QStringLiteral("First freelist page"), 32, 4);
    h.number(QStringLiteral("Freelist pages"), 36, 4);
    h.number(QStringLiteral("Schema cookie"), 40, 4);
    h.number(QStringLiteral("Schema format"), 44, 4);
    static const Names encodings{{1, "UTF-8"}, {2, "UTF-16le"}, {3, "UTF-16be"}};
    h.number(QStringLiteral("Text encoding"), 56, 4, false, &encodings);
    h.number(QStringLiteral("User version"), 60, 4);
    h.number(QStringLiteral("Application ID"), 68, 4, true);
    h.number(QStringLiteral("SQLite version"), 96, 4);
    out.push_back(header);
    if (!rawPage) return out;
    const qint64 pageSize = *rawPage == 1 ? 65536 : qint64(*rawPage);
    if (pageSize < 512 || (pageSize & (pageSize - 1))) {
        out.push_back(problemField(QStringLiteral("Page size %1").arg(pageSize), 16));
        return out;
    }
    static const Names kinds{{2, "interior index"}, {5, "interior table"}, {10, "leaf index"}, {13, "leaf table"}};
    const qint64 count = std::min<qint64>({r.size() / pageSize, pages ? qint64(*pages) : r.size() / pageSize, kMaxEntries});
    for (qint64 i = 0; i < count; ++i) {
        const qint64 at = i * pageSize;
        const qint64 tree = i == 0 ? 100 : at;  // the first page's b-tree header follows the file header
        Field page = group(QStringLiteral("Page %1").arg(i + 1), at, pageSize);
        const std::optional<quint64> kind = r.u(tree, 1);
        if (kind && kinds.count(*kind)) {
            Builder b{r, page};
            b.number(QStringLiteral("Page type"), tree, 1, false, &kinds);
            b.number(QStringLiteral("First freeblock"), tree + 1, 2);
            const auto cells = b.number(QStringLiteral("Cells"), tree + 3, 2);
            b.number(QStringLiteral("Cell content start"), tree + 5, 2);
            if (*kind == 2 || *kind == 5) b.number(QStringLiteral("Right-most pointer"), tree + 8, 4);
            page.value = QLatin1String(kinds.at(*kind)) + (cells ? QStringLiteral(", %1 cells").arg(*cells) : QString());
            page.offset = at;
            page.length = pageSize;
        } else {
            page.value = note(QT_TRANSLATE_NOOP("HexTemplates", "overflow, freelist or unused"));
        }
        out.push_back(page);
    }
    // The first page holds the header: drawn under it.
    if (out.size() > 1) out[1].offset = 0;
    return out;
}

// --- gzip ----------------------------------------------------------------------------------

std::vector<Field> parseGzip(const ByteBuffer& buffer) {
    Reader r(buffer, false);
    std::vector<Field> out;
    if (r.u(0, 2) != std::optional<quint64>(0x8B1F)) return out;
    Field header = group(QStringLiteral("Header"), 0, 10);
    Builder h{r, header};
    h.number(QStringLiteral("Magic"), 0, 2, true);
    static const Names methods{{8, "deflate"}};
    h.number(QStringLiteral("Method"), 2, 1, false, &methods);
    const std::optional<quint64> flags = h.number(QStringLiteral("Flags"), 3, 1, true);
    const std::optional<quint64> time = r.u(4, 4);
    Field mtime = group(QStringLiteral("Modified"), 4, 4, time && *time ? unixTime(*time) : QStringLiteral("0"));
    header.children.push_back(mtime);
    h.number(QStringLiteral("Extra flags"), 8, 1);
    static const Names systems{{0, "FAT"}, {3, "Unix"}, {7, "Macintosh"}, {11, "NTFS"}, {255, "unknown"}};
    h.number(QStringLiteral("System"), 9, 1, false, &systems);
    qint64 at = 10;
    if (flags && (*flags & 4)) {
        const auto extra = h.number(QStringLiteral("Extra length"), at, 2);
        h.bytes(QStringLiteral("Extra"), at + 2, extra ? qint64(*extra) : 0);
        at += 2 + (extra ? qint64(*extra) : 0);
    }
    for (const auto& [bit, name] : {std::pair{8, QStringLiteral("Name")}, std::pair{16, QStringLiteral("Comment")}}) {
        if (!(flags && (*flags & quint64(bit)))) continue;
        const qint64 nul = findAfter(r, QByteArrayView("\0", 1), at, 64 << 10);
        const qint64 end = nul < 0 ? r.size() : nul + 1;
        h.bytes(name, at, end - at, r.text(at, end - at));
        if (bit == 8) header.value = r.text(at, end - at);
        at = end;
    }
    if (flags && (*flags & 2)) {
        h.number(QStringLiteral("Header CRC-16"), at, 2, true);
        at += 2;
    }
    header.length = at;
    out.push_back(header);
    const qint64 trailer = r.size() - 8;
    out.push_back(group(QStringLiteral("Compressed data"), at, std::max<qint64>(0, trailer - at)));
    if (trailer >= at) {
        Field t = group(QStringLiteral("Trailer"), trailer, 8);
        Builder b{r, t};
        b.number(QStringLiteral("CRC-32"), trailer, 4, true);
        b.number(QStringLiteral("Size"), trailer + 4, 4);
        out.push_back(t);
    }
    return out;
}

// --- tar -----------------------------------------------------------------------------------

std::vector<Field> parseTar(const ByteBuffer& buffer) {
    Reader r(buffer, false);
    std::vector<Field> out;
    if (!r.bytes(257, 5).startsWith("ustar") && !r.bytes(257, 8).startsWith("ustar  ")) return out;
    auto octal = [&](qint64 offset, int length) -> std::optional<quint64> {
        const QByteArray b = r.bytes(offset, length);
        if (b.isEmpty()) return std::nullopt;
        if (uchar(b[0]) & 0x80) {  // GNU base-256 for large sizes
            quint64 v = 0;
            for (qsizetype i = 1; i < b.size(); ++i) v = v << 8 | uchar(b[i]);
            return v;
        }
        bool ok = false;
        const quint64 v = QByteArray(b).replace('\0', ' ').trimmed().toULongLong(&ok, 8);
        return ok || b.trimmed().isEmpty() ? std::optional<quint64>(ok ? v : 0) : std::nullopt;
    };
    static const std::map<char, const char*> types{{'0', "file"}, {'\0', "file"}, {'1', "hard link"}, {'2', "symbolic link"}, {'3', "character device"},
                                                   {'4', "block device"}, {'5', "folder"}, {'6', "FIFO"}, {'x', "extended header"},
                                                   {'g', "global extended header"}, {'L', "GNU long name"}};
    qint64 at = 0;
    for (int n = 0; n < kMaxEntries && r.has(at, 512); ++n) {
        const QByteArray block = r.bytes(at, 512);
        if (block.count('\0') == 512) {
            out.push_back(group(QStringLiteral("End of archive"), at, std::min<qint64>(1024, r.size() - at)));
            break;
        }
        QString name = r.text(at, 100);
        const QString prefix = r.text(at + 345, 155);
        if (!prefix.isEmpty() && r.bytes(at + 257, 6) == QByteArray("ustar\0", 6)) name = prefix + u'/' + name;
        const std::optional<quint64> size = octal(at + 124, 12);
        const char type = block[156];
        Field e = group(QStringLiteral("Entry %1").arg(name), at, 512, name);
        Builder b{r, e};
        b.bytes(QStringLiteral("Name"), at, 100, name);
        Field sz = group(QStringLiteral("Size"), at + 124, 12, size ? QString::number(*size) : QString());
        if (!size) sz.problem = true;
        e.children.push_back(sz);
        if (const auto mtime = octal(at + 136, 12)) e.children.push_back(group(QStringLiteral("Modified"), at + 136, 12, unixTime(*mtime)));
        // The checksum: the header's bytes summed with its own field as spaces.
        const std::optional<quint64> stored = octal(at + 148, 8);
        quint64 sum = 0;
        for (int i = 0; i < 512; ++i) sum += (i >= 148 && i < 156) ? quint64(' ') : uchar(block[i]);
        Field check = group(QStringLiteral("Checksum"), at + 148, 8, stored ? QString::number(*stored, 8) : QString());
        if (!stored || *stored != sum) {
            check.problem = true;
            check.value += QStringLiteral(" — ") + note(QT_TRANSLATE_NOOP("HexTemplates", "does not match (%1)")).arg(QString::number(sum, 8));
        }
        e.children.push_back(check);
        const auto it = types.find(type);
        e.children.push_back(group(QStringLiteral("Type"), at + 156, 1, it != types.end() ? QLatin1String(it->second) : QString(QChar::fromLatin1(type))));
        const qint64 data = qint64(size.value_or(0));
        if (data > 0) b.bytes(QStringLiteral("Data"), at + 512, data);
        e.length = 512 + data;
        out.push_back(e);
        if (!size) break;
        at += 512 + (data + 511) / 512 * 512;
    }
    return out;
}

// --- Java class ----------------------------------------------------------------------------

std::vector<Field> parseJavaClass(const ByteBuffer& buffer) {
    Reader r(buffer, true);
    std::vector<Field> out;
    if (r.u(0, 4) != std::optional<quint64>(0xCAFEBABE)) return out;
    Field header = group(QStringLiteral("Header"), 0, 10);
    Builder h{r, header};
    h.number(QStringLiteral("Magic"), 0, 4, true);
    h.number(QStringLiteral("Minor version"), 4, 2);
    const std::optional<quint64> major = h.number(QStringLiteral("Major version"), 6, 2);
    if (major && *major >= 45) header.value = *major >= 49 ? QStringLiteral("Java %1").arg(*major - 44) : QStringLiteral("Java 1.%1").arg(*major - 44);
    const std::optional<quint64> count = h.number(QStringLiteral("Constant pool count"), 8, 2);
    out.push_back(header);
    if (!count) return out;
    // The constant pool: its UTF-8 strings, for the names below.
    std::map<quint64, QString> utf8;
    std::map<quint64, quint64> classes;
    Field pool = group(QStringLiteral("Constant pool"), 10, 0);
    qint64 at = 10;
    static const std::map<quint64, std::pair<const char*, int>> tags{
        {3, {"Integer", 4}}, {4, {"Float", 4}}, {5, {"Long", 8}}, {6, {"Double", 8}}, {7, {"Class", 2}}, {8, {"String", 2}},
        {9, {"Field", 4}}, {10, {"Method", 4}}, {11, {"Interface method", 4}}, {12, {"Name and type", 4}}, {15, {"Method handle", 3}},
        {16, {"Method type", 2}}, {17, {"Dynamic", 4}}, {18, {"Invoke dynamic", 4}}, {19, {"Module", 2}}, {20, {"Package", 2}}};
    bool broken = false;
    for (quint64 i = 1; i < *count && i <= quint64(kMaxEntries) * 4; ++i) {
        const std::optional<quint64> tag = r.u(at, 1);
        if (!tag) {
            broken = true;
            break;
        }
        if (*tag == 1) {
            const std::optional<quint64> length = r.u(at + 1, 2);
            if (!length || !r.has(at + 3, qint64(*length))) {
                broken = true;
                break;
            }
            utf8[i] = QString::fromUtf8(r.bytes(at + 3, qint64(*length)));
            if (pool.children.size() < size_t(kMaxEntries))
                pool.children.push_back(group(QStringLiteral("#%1 UTF-8").arg(i), at, 3 + qint64(*length), utf8[i].left(120)));
            at += 3 + qint64(*length);
            continue;
        }
        const auto it = tags.find(*tag);
        if (it == tags.end()) {
            pool.children.push_back(problemField(QStringLiteral("#%1 unknown tag %2").arg(i).arg(*tag), at));
            broken = true;
            break;
        }
        if (*tag == 7) classes[i] = r.u(at + 1, 2).value_or(0);
        if (pool.children.size() < size_t(kMaxEntries))
            pool.children.push_back(group(QStringLiteral("#%1 %2").arg(i).arg(QLatin1String(it->second.first)), at, 1 + it->second.second));
        at += 1 + it->second.second;
        if (*tag == 5 || *tag == 6) ++i;  // they take two entries
    }
    fit(pool);
    pool.problem = broken;
    out.push_back(pool);
    if (broken) return out;
    auto className = [&](quint64 index) {
        const auto c = classes.find(index);
        return c != classes.end() && utf8.count(c->second) ? utf8.at(c->second) : QString();
    };
    Field cls = group(QStringLiteral("Class"), at, 6);
    Builder c{r, cls};
    c.number(QStringLiteral("Access flags"), at, 2, true);
    const auto self = c.number(QStringLiteral("This class"), at + 2, 2);
    const auto super = c.number(QStringLiteral("Super class"), at + 4, 2);
    if (self) cls.value = className(*self);
    if (self) cls.children[1].value += QStringLiteral(" (%1)").arg(className(*self));
    if (super) cls.children[2].value += QStringLiteral(" (%1)").arg(className(*super));
    out.push_back(cls);
    at += 6;
    const std::optional<quint64> interfaces = r.u(at, 2);
    if (!interfaces) return out;
    out.push_back(group(QStringLiteral("Interfaces"), at, 2 + 2 * qint64(*interfaces), QString::number(*interfaces)));
    at += 2 + 2 * qint64(*interfaces);
    // Fields, methods: access, name, descriptor and attributes each.
    auto members = [&](const QString& title) -> bool {
        const std::optional<quint64> n = r.u(at, 2);
        if (!n) return false;
        Field list = group(title, at, 2, QString::number(*n));
        qint64 p = at + 2;
        for (quint64 k = 0; k < *n && k < quint64(kMaxEntries); ++k) {
            const auto name = r.u(p + 2, 2);
            const auto descriptor = r.u(p + 4, 2);
            const auto attributes = r.u(p + 6, 2);
            if (!name || !descriptor || !attributes) return false;
            const QString text = utf8.count(*name) ? utf8.at(*name) : QString();
            Field m = group(text, p, 8, utf8.count(*descriptor) ? utf8.at(*descriptor) : QString());
            qint64 q = p + 8;
            for (quint64 a = 0; a < *attributes && a < quint64(kMaxEntries); ++a) {
                const auto aname = r.u(q, 2);
                const auto alength = r.u(q + 2, 4);
                if (!aname || !alength) return false;
                m.children.push_back(group(utf8.count(*aname) ? utf8.at(*aname) : QStringLiteral("Attribute"), q, 6 + qint64(*alength)));
                q += 6 + qint64(*alength);
                if (!r.has(q, 0)) return false;
            }
            m.length = q - p;
            list.children.push_back(m);
            p = q;
        }
        list.length = p - at;
        out.push_back(list);
        at = p;
        return true;
    };
    if (!members(QStringLiteral("Fields")) || !members(QStringLiteral("Methods"))) out.push_back(ends(QStringLiteral("Methods"), at));
    return out;
}

// --- DEX -----------------------------------------------------------------------------------

std::vector<Field> parseDex(const ByteBuffer& buffer) {
    Reader r(buffer, false);
    std::vector<Field> out;
    const QByteArray magic = r.bytes(0, 8);
    if (!magic.startsWith("dex\n") || magic.size() < 8 || magic[7] != '\0') return out;
    Field header = group(QStringLiteral("Header"), 0, 0x70, QStringLiteral("version %1").arg(QString::fromLatin1(magic.mid(4, 3))));
    Builder h{r, header};
    h.bytes(QStringLiteral("Magic"), 0, 8, QStringLiteral("dex %1").arg(QString::fromLatin1(magic.mid(4, 3))));
    const std::optional<quint64> checksum = h.number(QStringLiteral("Checksum (Adler-32)"), 8, 4, true);
    if (checksum && r.size() <= kMaxCrc) {
        // Adler-32 of everything after the checksum.
        const QByteArray rest = r.bytes(12, r.size() - 12);
        quint32 a = 1, b = 0;
        for (const char c : rest) {
            a = (a + uchar(c)) % 65521;
            b = (b + a) % 65521;
        }
        const quint32 computed = b << 16 | a;
        if (computed != *checksum) {
            header.children.back().problem = true;
            header.children.back().value += QStringLiteral(" — ") + note(QT_TRANSLATE_NOOP("HexTemplates", "does not match (%1)")).arg(hex(computed));
        }
    }
    h.bytes(QStringLiteral("Signature (SHA-1)"), 12, 20, QString::fromLatin1(r.bytes(12, 20).toHex().toUpper()));
    h.number(QStringLiteral("File size"), 32, 4);
    h.number(QStringLiteral("Header size"), 36, 4, true);
    h.number(QStringLiteral("Endian tag"), 40, 4, true);
    out.push_back(header);
    // The id tables: (size, offset) pairs, and how big each entry is.
    struct Table {
        const char* name;
        qint64 at;
        qint64 entry;
    };
    static const Table tables[] = {{"String IDs", 56, 4}, {"Type IDs", 64, 4}, {"Prototype IDs", 72, 12},
                                   {"Field IDs", 80, 8},  {"Method IDs", 88, 8}, {"Class definitions", 96, 32}};
    for (const Table& t : tables) {
        const auto size = r.u(t.at, 4);
        const auto offset = r.u(t.at + 4, 4);
        if (!size || !offset || *size == 0) continue;
        out.push_back(group(QLatin1String(t.name), qint64(*offset), qint64(*size) * t.entry, QString::number(*size)));
    }
    const auto dataSize = r.u(104, 4);
    const auto dataOff = r.u(108, 4);
    if (dataSize && dataOff && *dataSize) out.push_back(group(QStringLiteral("Data"), qint64(*dataOff), qint64(*dataSize)));
    if (const auto map = r.u(52, 4); map && *map) {
        const auto count = r.u(qint64(*map), 4);
        if (count) out.push_back(group(QStringLiteral("Map list"), qint64(*map), 4 + 12 * qint64(std::min<quint64>(*count, kMaxEntries)), QString::number(*count)));
    }
    return out;
}

// --- WebAssembly ---------------------------------------------------------------------------

// A LEB128 length can say up to 2^64: held to 2^52 (far past any file), offsets plus lengths
// stay inside qint64, and has() still finds them past the end (found by fuzz_hex).
qint64 wasmLength(quint64 n) { return qint64(std::min<quint64>(n, quint64(1) << 52)); }

std::vector<Field> parseWasm(const ByteBuffer& buffer) {
    Reader r(buffer, false);
    std::vector<Field> out;
    if (r.bytes(0, 4) != QByteArray("\0asm", 4)) return out;
    Field header = group(QStringLiteral("Header"), 0, 8);
    Builder h{r, header};
    h.bytes(QStringLiteral("Magic"), 0, 4, QStringLiteral("\\0asm"));
    const auto version = h.number(QStringLiteral("Version"), 4, 4);
    if (version) header.value = QStringLiteral("version %1").arg(*version);
    out.push_back(header);
    static const char* names[] = {"custom", "type", "import", "function", "table", "memory", "global",
                                  "export", "start", "element", "code", "data", "data count", "tag"};
    qint64 at = 8;
    for (int n = 0; n < kMaxEntries && r.has(at, 1); ++n) {
        const quint64 id = *r.u(at, 1);
        qint64 p = at + 1;
        const std::optional<quint64> size = uleb(r, p);
        if (!size) {
            out.push_back(ends(QStringLiteral("Section"), at));
            break;
        }
        const QString name = id < 14 ? QLatin1String(names[id]) : QStringLiteral("unknown %1").arg(id);
        const qint64 size64 = wasmLength(*size);
        Field s = group(QStringLiteral("Section %1").arg(name), at, p - at + size64);
        s.children.push_back(group(QStringLiteral("ID"), at, 1, QString::number(id)));
        s.children.push_back(group(QStringLiteral("Size"), at + 1, p - at - 1, QString::number(*size)));
        const qint64 data = p;
        const qint64 end = data + size64;
        if (!r.has(data, size64)) s.problem = true;
        if (id == 0) {
            qint64 q = data;
            const auto length = uleb(r, q);
            if (length) s.value = r.text(q, qint64(std::min<quint64>(*length, 200)));
        } else if (id == 7) {  // exports: their names
            qint64 q = data;
            const auto count = uleb(r, q);
            static const char* kinds[] = {"function", "table", "memory", "global", "tag"};
            for (quint64 k = 0; count && k < *count && k < quint64(kMaxEntries) && q < end; ++k) {
                const qint64 from = q;
                const auto length = uleb(r, q);
                if (!length || !r.has(q, wasmLength(*length) + 1)) break;
                const QString exported = QString::fromUtf8(r.bytes(q, wasmLength(*length)));
                q += wasmLength(*length);
                const quint64 kind = *r.u(q, 1);
                ++q;
                if (!uleb(r, q)) break;
                s.children.push_back(group(exported, from, q - from, kind < 5 ? QLatin1String(kinds[kind]) : QString::number(kind)));
            }
            if (count) s.value = QStringLiteral("%1 exports").arg(*count);
        } else if (id == 3 || id == 10 || id == 1 || id == 2 || id == 11) {
            qint64 q = data;
            if (const auto count = uleb(r, q)) s.value = QString::number(*count);
        }
        out.push_back(s);
        at = end;
    }
    return out;
}

}  // namespace plumacode::templates::detail

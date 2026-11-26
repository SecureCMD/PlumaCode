// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "core/HexTemplates.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QTimeZone>

#include <algorithm>
#include <functional>
#include <map>

#include "core/ByteBuffer.h"
#include "core/HexTools.h"

namespace plumacode::templates {

namespace {

// Counts and sizes taken from a file are capped: a crafted header cannot ask for millions of
// fields or for gigabytes to be read.
constexpr qint64 kMaxEntries = 4096;
constexpr qint64 kMaxCrc = 16 << 20;

QString note(const char* text) {
    return QCoreApplication::translate("HexTemplates", text);
}

QString hex(quint64 v) {
    return QStringLiteral("0x") + QString::number(v, 16).toUpper();
}

// Reads numbers from the buffer in one byte order, never past its end.
class Reader {
public:
    Reader(const ByteBuffer& buffer, bool bigEndian) : buffer_(buffer), big_(bigEndian) {}

    qint64 size() const { return buffer_.size(); }
    bool has(qint64 offset, qint64 length) const {
        return offset >= 0 && length >= 0 && offset <= size() && length <= size() - offset;
    }
    std::optional<quint64> u(qint64 offset, int bytes) const {
        if (!has(offset, bytes)) return std::nullopt;
        const QByteArray b = buffer_.read(offset, bytes);
        quint64 v = 0;
        for (int i = 0; i < bytes; ++i) v = (v << 8) | uchar(b[big_ ? i : bytes - 1 - i]);
        return v;
    }
    QByteArray bytes(qint64 offset, qint64 length) const {
        return has(offset, length) ? buffer_.read(offset, length) : QByteArray();
    }
    // A NUL-terminated (or `length`-long) name.
    QString text(qint64 offset, qint64 length) const {
        QByteArray b = bytes(offset, length);
        if (const qsizetype nul = b.indexOf('\0'); nul >= 0) b.truncate(nul);
        return QString::fromLatin1(b);
    }
    QString cString(qint64 offset, qint64 limit = 256) const {
        if (!has(offset, 1)) return {};
        return text(offset, std::min(limit, size() - offset));
    }
    bool bigEndian() const { return big_; }
    void setBigEndian(bool big) { big_ = big; }
    const ByteBuffer& buffer() const { return buffer_; }

private:
    const ByteBuffer& buffer_;
    bool big_;
};

Field group(const QString& name, qint64 offset, qint64 length, const QString& value = {}) {
    Field f;
    f.name = name;
    f.value = value;
    f.offset = offset;
    f.length = length;
    return f;
}

// A group's extent: from its first child to the end of its last.
void fit(Field& f) {
    if (f.children.empty()) return;
    qint64 start = f.children.front().offset;
    qint64 end = start;
    for (const Field& c : f.children) {
        start = std::min(start, c.offset);
        end = std::max(end, c.offset + c.length);
    }
    f.offset = start;
    f.length = end - start;
}

// Adds a number field; false (and a note) when the file ends before it.
using Names = std::map<quint64, const char*>;
struct Builder {
    const Reader& r;
    Field& parent;

    std::optional<quint64> number(const QString& name, qint64 offset, int bytes, bool asHex = false, const Names* names = nullptr) {
        const std::optional<quint64> v = r.u(offset, bytes);
        Field f = group(name, offset, bytes);
        if (!v) {
            f.length = std::max<qint64>(0, std::min<qint64>(bytes, r.size() - offset));
            f.value = note(QT_TRANSLATE_NOOP("HexTemplates", "(the file ends here)"));
            f.problem = true;
            parent.children.push_back(f);
            return std::nullopt;
        }
        f.value = asHex ? hex(*v) : QString::number(*v);
        if (names) {
            const auto it = names->find(*v);
            if (it != names->end()) f.value += QStringLiteral(" (%1)").arg(QLatin1String(it->second));
        }
        parent.children.push_back(f);
        return v;
    }
    void bytes(const QString& name, qint64 offset, qint64 length, const QString& value = {}) {
        Field f = group(name, offset, std::max<qint64>(0, length), value);
        if (!r.has(offset, length)) {
            f.length = std::max<qint64>(0, std::min<qint64>(length, r.size() - offset));
            f.value = note(QT_TRANSLATE_NOOP("HexTemplates", "(outside the file)"));
            f.problem = true;
        }
        parent.children.push_back(f);
    }
};

QString dosDateTime(quint64 time, quint64 date) {
    const int year = 1980 + int(date >> 9);
    const int month = int((date >> 5) & 15);
    const int day = int(date & 31);
    return QStringLiteral("%1-%2-%3 %4:%5:%6")
        .arg(year)
        .arg(month, 2, 10, QLatin1Char('0'))
        .arg(day, 2, 10, QLatin1Char('0'))
        .arg(int(time >> 11), 2, 10, QLatin1Char('0'))
        .arg(int((time >> 5) & 63), 2, 10, QLatin1Char('0'))
        .arg(int(time & 31) * 2, 2, 10, QLatin1Char('0'));
}

QString unixTime(quint64 seconds) {
    return QDateTime::fromSecsSinceEpoch(qint64(seconds), QTimeZone::UTC).toString(QStringLiteral("yyyy-MM-dd HH:mm:ss 'UTC'"));
}

Field problemField(const QString& what, qint64 offset) {
    Field f = group(what, offset, 0);
    f.problem = true;
    return f;
}

// --- PNG -----------------------------------------------------------------------------------

std::vector<Field> parsePng(const ByteBuffer& buffer) {
    Reader r(buffer, true);
    std::vector<Field> out;
    if (r.bytes(0, 8) != QByteArray("\x89PNG\r\n\x1a\n", 8)) return out;
    out.push_back(group(QStringLiteral("Signature"), 0, 8, QStringLiteral("PNG")));
    static const Names colourTypes{{0, "greyscale"}, {2, "RGB"}, {3, "indexed"}, {4, "greyscale and alpha"}, {6, "RGBA"}};
    qint64 at = 8;
    for (int n = 0; n < kMaxEntries && r.has(at, 8); ++n) {
        const quint64 length = *r.u(at, 4);
        const QString type = QString::fromLatin1(r.bytes(at + 4, 4));
        Field chunk = group(QStringLiteral("Chunk %1").arg(type), at, 12 + qint64(length), type);
        Builder b{r, chunk};
        b.number(QStringLiteral("Length"), at, 4);
        b.bytes(QStringLiteral("Type"), at + 4, 4, type);
        const qint64 data = at + 8;
        if (!r.has(data, qint64(length) + 4)) {
            b.bytes(QStringLiteral("Data"), data, qint64(length));
            chunk.problem = true;
            fit(chunk);
            out.push_back(chunk);
            break;
        }
        if (length > 0) {
            Field d = group(QStringLiteral("Data"), data, qint64(length), QStringLiteral("%1 bytes").arg(length));
            if (type == QLatin1String("IHDR") && length >= 13) {
                Builder h{r, d};
                h.number(QStringLiteral("Width"), data, 4);
                h.number(QStringLiteral("Height"), data + 4, 4);
                h.number(QStringLiteral("Bit depth"), data + 8, 1);
                h.number(QStringLiteral("Colour type"), data + 9, 1, false, &colourTypes);
                h.number(QStringLiteral("Compression"), data + 10, 1);
                h.number(QStringLiteral("Filter"), data + 11, 1);
                h.number(QStringLiteral("Interlace"), data + 12, 1);
            } else if (type == QLatin1String("tEXt")) {
                const QByteArray text = r.bytes(data, std::min<qint64>(qint64(length), 200));
                const qsizetype nul = text.indexOf('\0');
                d.value = nul >= 0 ? QString::fromLatin1(text.left(nul)) + QStringLiteral(": ") + QString::fromLatin1(text.mid(nul + 1))
                                   : QString::fromLatin1(text);
            }
            chunk.children.push_back(d);
        }
        const quint64 crc = *r.u(data + qint64(length), 4);
        Field c = group(QStringLiteral("CRC"), data + qint64(length), 4, hex(crc));
        if (length <= quint64(kMaxCrc)) {
            const quint32 computed = hextools::crc32(r.bytes(at + 4, 4 + qint64(length)));
            if (computed != crc) {
                c.value += QStringLiteral(" — ") + note(QT_TRANSLATE_NOOP("HexTemplates", "does not match (%1)")).arg(hex(computed));
                c.problem = chunk.problem = true;
            }
        }
        chunk.children.push_back(c);
        out.push_back(chunk);
        at = data + qint64(length) + 4;
        if (type == QLatin1String("IEND")) break;
    }
    return out;
}

// --- ZIP -----------------------------------------------------------------------------------

const Names kZipMethods{{0, "stored"}, {8, "deflate"}, {9, "deflate64"}, {12, "bzip2"}, {14, "LZMA"}, {93, "Zstandard"}, {95, "XZ"}, {99, "AES"}};

Field zipLocal(const Reader& r, qint64 at, std::optional<quint64> compressed) {
    Field f = group(QStringLiteral("Local file header"), at, 30);
    Builder b{r, f};
    b.number(QStringLiteral("Signature"), at, 4, true);
    b.number(QStringLiteral("Version needed"), at + 4, 2);
    b.number(QStringLiteral("Flags"), at + 6, 2, true);
    b.number(QStringLiteral("Method"), at + 8, 2, false, &kZipMethods);
    const auto time = r.u(at + 10, 2);
    const auto date = r.u(at + 12, 2);
    b.bytes(QStringLiteral("Modified"), at + 10, 4, time && date ? dosDateTime(*time, *date) : QString());
    b.number(QStringLiteral("CRC-32"), at + 14, 4, true);
    const auto packed = b.number(QStringLiteral("Compressed size"), at + 18, 4);
    b.number(QStringLiteral("Uncompressed size"), at + 22, 4);
    const auto nameLength = b.number(QStringLiteral("Name length"), at + 26, 2);
    const auto extraLength = b.number(QStringLiteral("Extra length"), at + 28, 2);
    if (!nameLength || !extraLength) {
        fit(f);
        return f;
    }
    const QString name = r.text(at + 30, qint64(*nameLength));
    b.bytes(QStringLiteral("Name"), at + 30, qint64(*nameLength), name);
    if (*extraLength) b.bytes(QStringLiteral("Extra"), at + 30 + qint64(*nameLength), qint64(*extraLength));
    // With a data descriptor the local sizes are 0: the central directory's are used.
    const quint64 size = compressed.value_or(packed.value_or(0));
    const qint64 data = at + 30 + qint64(*nameLength) + qint64(*extraLength);
    if (size) b.bytes(QStringLiteral("Data"), data, qint64(size), QStringLiteral("%1 bytes").arg(size));
    fit(f);
    f.name = QStringLiteral("File %1").arg(name);
    f.value = name;
    return f;
}

std::vector<Field> parseZip(const ByteBuffer& buffer) {
    Reader r(buffer, false);
    std::vector<Field> out;
    // The end record, in the last 64 KB (its comment can be that long).
    const qint64 tail = std::min<qint64>(r.size(), 22 + 65535);
    const QByteArray end = r.bytes(r.size() - tail, tail);
    const qsizetype eocd = end.lastIndexOf(QByteArray("PK\x05\x06", 4));
    if (eocd < 0) {
        // No end record (cut short, or being written): the local headers one after another.
        qint64 at = 0;
        for (int n = 0; n < kMaxEntries && r.u(at, 4) == 0x04034b50; ++n) {
            Field f = zipLocal(r, at, std::nullopt);
            out.push_back(f);
            if (f.offset + f.length <= at) break;
            at = f.offset + f.length;
        }
        if (!out.empty()) out.push_back(problemField(note(QT_TRANSLATE_NOOP("HexTemplates", "No end of central directory: the file may be cut short")), r.size()));
        return out;
    }
    const qint64 e = r.size() - tail + eocd;
    Field record = group(QStringLiteral("End of central directory"), e, 22);
    Builder b{r, record};
    b.number(QStringLiteral("Signature"), e, 4, true);
    b.number(QStringLiteral("Disk"), e + 4, 2);
    b.number(QStringLiteral("Disk with the directory"), e + 6, 2);
    b.number(QStringLiteral("Entries on this disk"), e + 8, 2);
    const auto entries = b.number(QStringLiteral("Entries"), e + 10, 2);
    const auto cdSize = b.number(QStringLiteral("Directory size"), e + 12, 4);
    const auto cdOffset = b.number(QStringLiteral("Directory offset"), e + 16, 4, true);
    const auto commentLength = b.number(QStringLiteral("Comment length"), e + 20, 2);
    if (commentLength && *commentLength) b.bytes(QStringLiteral("Comment"), e + 22, qint64(*commentLength), r.text(e + 22, qint64(*commentLength)));
    fit(record);
    if (!entries || !cdOffset || !cdSize) {
        out.push_back(record);
        return out;
    }
    Field directory = group(QStringLiteral("Central directory"), qint64(*cdOffset), qint64(*cdSize));
    qint64 at = qint64(*cdOffset);
    for (quint64 n = 0; n < std::min<quint64>(*entries, kMaxEntries); ++n) {
        if (r.u(at, 4) != 0x02014b50) {
            directory.children.push_back(problemField(note(QT_TRANSLATE_NOOP("HexTemplates", "Not a directory entry here")), at));
            directory.problem = true;
            break;
        }
        Field entry = group(QStringLiteral("Entry"), at, 46);
        Builder c{r, entry};
        c.number(QStringLiteral("Signature"), at, 4, true);
        c.number(QStringLiteral("Version made by"), at + 4, 2);
        c.number(QStringLiteral("Version needed"), at + 6, 2);
        c.number(QStringLiteral("Flags"), at + 8, 2, true);
        c.number(QStringLiteral("Method"), at + 10, 2, false, &kZipMethods);
        const auto time = r.u(at + 12, 2);
        const auto date = r.u(at + 14, 2);
        c.bytes(QStringLiteral("Modified"), at + 12, 4, time && date ? dosDateTime(*time, *date) : QString());
        c.number(QStringLiteral("CRC-32"), at + 16, 4, true);
        const auto compressed = c.number(QStringLiteral("Compressed size"), at + 20, 4);
        c.number(QStringLiteral("Uncompressed size"), at + 24, 4);
        const auto nameLength = c.number(QStringLiteral("Name length"), at + 28, 2);
        const auto extraLength = c.number(QStringLiteral("Extra length"), at + 30, 2);
        const auto entryCommentLength = c.number(QStringLiteral("Comment length"), at + 32, 2);
        c.number(QStringLiteral("Disk"), at + 34, 2);
        c.number(QStringLiteral("Internal attributes"), at + 36, 2, true);
        c.number(QStringLiteral("External attributes"), at + 38, 4, true);
        const auto local = c.number(QStringLiteral("Local header offset"), at + 42, 4, true);
        if (!nameLength || !extraLength || !entryCommentLength || !local) {
            fit(entry);
            directory.children.push_back(entry);
            break;
        }
        const QString name = r.text(at + 46, qint64(*nameLength));
        c.bytes(QStringLiteral("Name"), at + 46, qint64(*nameLength), name);
        if (*extraLength) c.bytes(QStringLiteral("Extra"), at + 46 + qint64(*nameLength), qint64(*extraLength));
        if (*entryCommentLength)
            c.bytes(QStringLiteral("Comment"), at + 46 + qint64(*nameLength + *extraLength), qint64(*entryCommentLength));
        fit(entry);
        entry.name = QStringLiteral("Entry %1").arg(name);
        entry.value = name;
        directory.children.push_back(entry);
        if (r.u(qint64(*local), 4) == 0x04034b50) out.push_back(zipLocal(r, qint64(*local), compressed));
        else out.push_back(problemField(note(QT_TRANSLATE_NOOP("HexTemplates", "No local header for %1")).arg(name), qint64(*local)));
        at = entry.offset + entry.length;
    }
    if (!directory.children.empty()) fit(directory);
    out.push_back(directory);
    out.push_back(record);
    return out;
}

// --- ELF -----------------------------------------------------------------------------------

std::vector<Field> parseElf(const ByteBuffer& buffer) {
    Reader r(buffer, false);
    std::vector<Field> out;
    if (r.bytes(0, 4) != QByteArray("\x7F" "ELF")) return out;
    const auto cls = r.u(4, 1);
    const auto data = r.u(5, 1);
    if (!cls || !data || (*cls != 1 && *cls != 2) || (*data != 1 && *data != 2)) return out;
    const bool is64 = *cls == 2;
    r.setBigEndian(*data == 2);
    const int word = is64 ? 8 : 4;
    static const Names classes{{1, "32-bit"}, {2, "64-bit"}};
    static const Names orders{{1, "little endian"}, {2, "big endian"}};
    static const Names abis{{0, "System V"}, {3, "Linux"}, {6, "Solaris"}, {9, "FreeBSD"}, {12, "OpenBSD"}};
    static const Names types{{0, "none"}, {1, "relocatable"}, {2, "executable"}, {3, "shared object"}, {4, "core"}};
    static const Names machines{{3, "x86"}, {8, "MIPS"}, {20, "PowerPC"}, {21, "PowerPC 64"}, {40, "ARM"},
                                {62, "x86-64"}, {183, "AArch64"}, {243, "RISC-V"}, {258, "LoongArch"}};
    Field header = group(QStringLiteral("ELF header"), 0, is64 ? 64 : 52);
    Builder b{r, header};
    Field ident = group(QStringLiteral("Identification"), 0, 16);
    {
        Builder i{r, ident};
        i.bytes(QStringLiteral("Magic"), 0, 4, QStringLiteral("ELF"));
        i.number(QStringLiteral("Class"), 4, 1, false, &classes);
        i.number(QStringLiteral("Data"), 5, 1, false, &orders);
        i.number(QStringLiteral("Version"), 6, 1);
        i.number(QStringLiteral("OS/ABI"), 7, 1, false, &abis);
        i.number(QStringLiteral("ABI version"), 8, 1);
        i.bytes(QStringLiteral("Padding"), 9, 7);
    }
    header.children.push_back(ident);
    b.number(QStringLiteral("Type"), 16, 2, false, &types);
    b.number(QStringLiteral("Machine"), 18, 2, false, &machines);
    b.number(QStringLiteral("Version"), 20, 4);
    qint64 at = 24;
    b.number(QStringLiteral("Entry point"), at, word, true);
    const auto phoff = b.number(QStringLiteral("Program headers offset"), at + word, word, true);
    const auto shoff = b.number(QStringLiteral("Section headers offset"), at + 2 * word, word, true);
    at += 3 * word;
    b.number(QStringLiteral("Flags"), at, 4, true);
    b.number(QStringLiteral("Header size"), at + 4, 2);
    const auto phentsize = b.number(QStringLiteral("Program header size"), at + 6, 2);
    const auto phnum = b.number(QStringLiteral("Program headers"), at + 8, 2);
    const auto shentsize = b.number(QStringLiteral("Section header size"), at + 10, 2);
    const auto shnum = b.number(QStringLiteral("Section headers"), at + 12, 2);
    const auto shstrndx = b.number(QStringLiteral("Section names index"), at + 14, 2);
    out.push_back(header);
    if (!phoff || !phnum || !phentsize || !shoff || !shnum || !shentsize || !shstrndx) return out;

    static const Names segmentTypes{{0, "NULL"}, {1, "LOAD"}, {2, "DYNAMIC"}, {3, "INTERP"}, {4, "NOTE"}, {5, "SHLIB"},
                                    {6, "PHDR"}, {7, "TLS"}, {0x6474e550, "GNU_EH_FRAME"}, {0x6474e551, "GNU_STACK"},
                                    {0x6474e552, "GNU_RELRO"}, {0x6474e553, "GNU_PROPERTY"}};
    if (*phnum && *phoff) {
        Field table = group(QStringLiteral("Program headers"), qint64(*phoff), qint64(*phnum * *phentsize));
        for (quint64 n = 0; n < std::min<quint64>(*phnum, kMaxEntries); ++n) {
            const qint64 p = qint64(*phoff + n * *phentsize);
            Field entry = group(QStringLiteral("Program header %1").arg(n), p, qint64(*phentsize));
            Builder e{r, entry};
            const auto type = e.number(QStringLiteral("Type"), p, 4, true, &segmentTypes);
            if (!type) {
                table.children.push_back(entry);
                table.problem = true;
                break;
            }
            if (is64) {
                e.number(QStringLiteral("Flags"), p + 4, 4, true);
                e.number(QStringLiteral("Offset"), p + 8, 8, true);
                e.number(QStringLiteral("Virtual address"), p + 16, 8, true);
                e.number(QStringLiteral("Physical address"), p + 24, 8, true);
                e.number(QStringLiteral("Size in the file"), p + 32, 8);
                e.number(QStringLiteral("Size in memory"), p + 40, 8);
                e.number(QStringLiteral("Alignment"), p + 48, 8, true);
            } else {
                e.number(QStringLiteral("Offset"), p + 4, 4, true);
                e.number(QStringLiteral("Virtual address"), p + 8, 4, true);
                e.number(QStringLiteral("Physical address"), p + 12, 4, true);
                e.number(QStringLiteral("Size in the file"), p + 16, 4);
                e.number(QStringLiteral("Size in memory"), p + 20, 4);
                e.number(QStringLiteral("Flags"), p + 24, 4, true);
                e.number(QStringLiteral("Alignment"), p + 28, 4, true);
            }
            const auto it = segmentTypes.find(*type);
            entry.value = it != segmentTypes.end() ? QLatin1String(it->second) : hex(*type);
            table.children.push_back(entry);
        }
        out.push_back(table);
    }

    static const Names sectionTypes{{0, "NULL"}, {1, "PROGBITS"}, {2, "SYMTAB"}, {3, "STRTAB"}, {4, "RELA"}, {5, "HASH"},
                                    {6, "DYNAMIC"}, {7, "NOTE"}, {8, "NOBITS"}, {9, "REL"}, {11, "DYNSYM"},
                                    {14, "INIT_ARRAY"}, {15, "FINI_ARRAY"}, {0x6ffffff6, "GNU_HASH"}};
    if (*shnum && *shoff) {
        const qint64 shsize = qint64(*shentsize);
        // Where the section names are.
        std::optional<quint64> names;
        if (*shstrndx < *shnum) names = r.u(qint64(*shoff) + qint64(*shstrndx) * shsize + (is64 ? 24 : 16), word);
        Field table = group(QStringLiteral("Section headers"), qint64(*shoff), qint64(*shnum) * shsize);
        std::vector<Field> contents;
        for (quint64 n = 0; n < std::min<quint64>(*shnum, kMaxEntries); ++n) {
            const qint64 s = qint64(*shoff) + qint64(n) * shsize;
            Field entry = group(QStringLiteral("Section header %1").arg(n), s, shsize);
            Builder e{r, entry};
            const auto nameOffset = e.number(QStringLiteral("Name"), s, 4, true);
            if (!nameOffset) {
                table.children.push_back(entry);
                table.problem = true;
                break;
            }
            const QString name = names ? r.cString(qint64(*names + *nameOffset)) : QString();
            if (!name.isEmpty()) entry.children.back().value = name;
            const auto type = e.number(QStringLiteral("Type"), s + 4, 4, true, &sectionTypes);
            std::optional<quint64> offset, size;
            if (is64) {
                e.number(QStringLiteral("Flags"), s + 8, 8, true);
                e.number(QStringLiteral("Address"), s + 16, 8, true);
                offset = e.number(QStringLiteral("Offset"), s + 24, 8, true);
                size = e.number(QStringLiteral("Size"), s + 32, 8);
                e.number(QStringLiteral("Link"), s + 40, 4);
                e.number(QStringLiteral("Info"), s + 44, 4);
                e.number(QStringLiteral("Alignment"), s + 48, 8);
                e.number(QStringLiteral("Entry size"), s + 56, 8);
            } else {
                e.number(QStringLiteral("Flags"), s + 8, 4, true);
                e.number(QStringLiteral("Address"), s + 12, 4, true);
                offset = e.number(QStringLiteral("Offset"), s + 16, 4, true);
                size = e.number(QStringLiteral("Size"), s + 20, 4);
                e.number(QStringLiteral("Link"), s + 24, 4);
                e.number(QStringLiteral("Info"), s + 28, 4);
                e.number(QStringLiteral("Alignment"), s + 32, 4);
                e.number(QStringLiteral("Entry size"), s + 36, 4);
            }
            entry.value = name;
            if (!name.isEmpty()) entry.name = QStringLiteral("Section header %1 (%2)").arg(n).arg(name);
            table.children.push_back(entry);
            // Its contents, in the file (not for NOBITS, as .bss).
            if (type && *type != 8 && *type != 0 && offset && size && *size) {
                Field content = group(QStringLiteral("Section %1").arg(name.isEmpty() ? QString::number(n) : name), qint64(*offset),
                                      qint64(*size), QStringLiteral("%1 bytes").arg(*size));
                if (!r.has(qint64(*offset), qint64(*size))) {
                    content.problem = true;
                    content.value = note(QT_TRANSLATE_NOOP("HexTemplates", "(outside the file)"));
                    content.length = std::max<qint64>(0, r.size() - qint64(*offset));
                }
                contents.push_back(content);
            }
        }
        out.push_back(table);
        out.insert(out.end(), contents.begin(), contents.end());
    }
    return out;
}

// --- PE ------------------------------------------------------------------------------------

std::vector<Field> parsePe(const ByteBuffer& buffer) {
    Reader r(buffer, false);
    std::vector<Field> out;
    if (r.bytes(0, 2) != QByteArray("MZ")) return out;
    Field dos = group(QStringLiteral("DOS header"), 0, 64);
    Builder d{r, dos};
    d.bytes(QStringLiteral("Magic"), 0, 2, QStringLiteral("MZ"));
    d.bytes(QStringLiteral("DOS fields"), 2, 58);
    const auto lfanew = d.number(QStringLiteral("PE header offset"), 60, 4, true);
    out.push_back(dos);
    if (!lfanew || r.bytes(qint64(*lfanew), 4) != QByteArray("PE\0\0", 4)) {
        if (lfanew) out.push_back(problemField(note(QT_TRANSLATE_NOOP("HexTemplates", "No PE header: a DOS program")), qint64(*lfanew)));
        return out;
    }
    const qint64 pe = qint64(*lfanew);
    if (pe > 64) out.push_back(group(QStringLiteral("DOS stub"), 64, pe - 64));
    out.push_back(group(QStringLiteral("PE signature"), pe, 4, QStringLiteral("PE")));
    static const Names machines{{0x14c, "x86"}, {0x8664, "x64"}, {0xAA64, "ARM64"}, {0x1c0, "ARM"}, {0x1c4, "ARM Thumb-2"}, {0x200, "Itanium"}};
    Field coff = group(QStringLiteral("COFF header"), pe + 4, 20);
    Builder c{r, coff};
    c.number(QStringLiteral("Machine"), pe + 4, 2, true, &machines);
    const auto sections = c.number(QStringLiteral("Sections"), pe + 6, 2);
    const auto stamp = c.number(QStringLiteral("Time stamp"), pe + 8, 4);
    if (stamp) coff.children.back().value = unixTime(*stamp);
    c.number(QStringLiteral("Symbol table"), pe + 12, 4, true);
    c.number(QStringLiteral("Symbols"), pe + 16, 4);
    const auto optionalSize = c.number(QStringLiteral("Optional header size"), pe + 20, 2);
    c.number(QStringLiteral("Characteristics"), pe + 22, 2, true);
    out.push_back(coff);
    if (!sections || !optionalSize) return out;

    const qint64 o = pe + 24;
    if (*optionalSize) {
        static const Names magics{{0x10b, "PE32"}, {0x20b, "PE32+"}};
        static const Names subsystems{{1, "native"}, {2, "Windows GUI"}, {3, "Windows console"}, {9, "Windows CE"},
                                      {10, "EFI application"}, {14, "Xbox"}, {16, "boot application"}};
        Field opt = group(QStringLiteral("Optional header"), o, qint64(*optionalSize));
        Builder p{r, opt};
        const auto magic = p.number(QStringLiteral("Magic"), o, 2, true, &magics);
        if (magic && (*magic == 0x10b || *magic == 0x20b)) {
            const bool plus = *magic == 0x20b;
            const int w = plus ? 8 : 4;
            p.number(QStringLiteral("Linker version"), o + 2, 1);
            p.number(QStringLiteral("Code size"), o + 4, 4);
            p.number(QStringLiteral("Initialized data size"), o + 8, 4);
            p.number(QStringLiteral("Uninitialized data size"), o + 12, 4);
            p.number(QStringLiteral("Entry point"), o + 16, 4, true);
            p.number(QStringLiteral("Code base"), o + 20, 4, true);
            qint64 at = o + 24;
            if (!plus) {
                p.number(QStringLiteral("Data base"), at, 4, true);
                at += 4;
            }
            p.number(QStringLiteral("Image base"), at, w, true);
            at += w;
            p.number(QStringLiteral("Section alignment"), at, 4, true);
            p.number(QStringLiteral("File alignment"), at + 4, 4, true);
            p.number(QStringLiteral("OS version"), at + 8, 2);
            p.number(QStringLiteral("Image version"), at + 12, 2);
            p.number(QStringLiteral("Subsystem version"), at + 16, 2);
            p.number(QStringLiteral("Image size"), at + 24, 4);
            p.number(QStringLiteral("Headers size"), at + 28, 4);
            p.number(QStringLiteral("Checksum"), at + 32, 4, true);
            p.number(QStringLiteral("Subsystem"), at + 36, 2, false, &subsystems);
            p.number(QStringLiteral("DLL characteristics"), at + 38, 2, true);
            at += 40;
            p.number(QStringLiteral("Stack reserve"), at, w);
            p.number(QStringLiteral("Stack commit"), at + w, w);
            p.number(QStringLiteral("Heap reserve"), at + 2 * w, w);
            p.number(QStringLiteral("Heap commit"), at + 3 * w, w);
            at += 4 * w;
            p.number(QStringLiteral("Loader flags"), at, 4, true);
            const auto count = p.number(QStringLiteral("Data directories"), at + 4, 4);
            at += 8;
            static const char* const directories[] = {"Export", "Import", "Resource", "Exception", "Certificate", "Base relocation",
                                                      "Debug", "Architecture", "Global pointer", "TLS", "Load config",
                                                      "Bound import", "Import address table", "Delay import", "CLR runtime", "Reserved"};
            if (count) {
                Field dirs = group(QStringLiteral("Data directories"), at, 0);
                for (quint64 i = 0; i < std::min<quint64>(*count, 16); ++i) {
                    const qint64 e = at + qint64(i) * 8;
                    const auto rva = r.u(e, 4);
                    const auto size = r.u(e + 4, 4);
                    Field dir = group(QLatin1String(directories[i]), e, 8,
                                      rva && size ? (*size ? QStringLiteral("%1, %2 bytes").arg(hex(*rva)).arg(*size) : note(QT_TRANSLATE_NOOP("HexTemplates", "none"))) : QString());
                    if (!rva || !size) dir.problem = true;
                    dirs.children.push_back(dir);
                }
                fit(dirs);
                opt.children.push_back(dirs);
            }
        }
        out.push_back(opt);
    }
    Field table = group(QStringLiteral("Section table"), o + qint64(*optionalSize), qint64(*sections) * 40);
    std::vector<Field> contents;
    for (quint64 n = 0; n < std::min<quint64>(*sections, kMaxEntries); ++n) {
        const qint64 s = o + qint64(*optionalSize) + qint64(n) * 40;
        if (!r.has(s, 40)) {
            table.children.push_back(problemField(note(QT_TRANSLATE_NOOP("HexTemplates", "(the file ends here)")), s));
            table.problem = true;
            break;
        }
        const QString name = r.text(s, 8);
        Field entry = group(QStringLiteral("Section %1").arg(name), s, 40, name);
        Builder e{r, entry};
        e.bytes(QStringLiteral("Name"), s, 8, name);
        e.number(QStringLiteral("Virtual size"), s + 8, 4);
        e.number(QStringLiteral("Virtual address"), s + 12, 4, true);
        const auto rawSize = e.number(QStringLiteral("Size in the file"), s + 16, 4);
        const auto rawOffset = e.number(QStringLiteral("Offset in the file"), s + 20, 4, true);
        e.number(QStringLiteral("Relocations"), s + 24, 4, true);
        e.number(QStringLiteral("Line numbers"), s + 28, 4, true);
        e.number(QStringLiteral("Relocation count"), s + 32, 2);
        e.number(QStringLiteral("Line number count"), s + 34, 2);
        e.number(QStringLiteral("Characteristics"), s + 36, 4, true);
        table.children.push_back(entry);
        if (rawSize && rawOffset && *rawSize) {
            Field content = group(QStringLiteral("Contents of %1").arg(name), qint64(*rawOffset), qint64(*rawSize),
                                  QStringLiteral("%1 bytes").arg(*rawSize));
            if (!r.has(qint64(*rawOffset), qint64(*rawSize))) {
                content.problem = true;
                content.value = note(QT_TRANSLATE_NOOP("HexTemplates", "(outside the file)"));
                content.length = std::max<qint64>(0, r.size() - qint64(*rawOffset));
            }
            contents.push_back(content);
        }
    }
    out.push_back(table);
    out.insert(out.end(), contents.begin(), contents.end());
    return out;
}

// --- Mach-O --------------------------------------------------------------------------------

const Names kCpus{{7, "x86"}, {0x01000007, "x86-64"}, {12, "ARM"}, {0x0100000C, "ARM64"}, {0x0200000C, "ARM64_32"}, {18, "PowerPC"}, {0x01000012, "PowerPC 64"}};

std::vector<Field> parseMachO(const ByteBuffer& buffer, qint64 base, int depth = 0);

std::vector<Field> parseFat(const ByteBuffer& buffer) {
    Reader r(buffer, true);
    std::vector<Field> out;
    const auto count = r.u(4, 4);
    if (r.u(0, 4) != 0xCAFEBABE || !count || *count == 0 || *count > 32) return out;
    Field header = group(QStringLiteral("Universal header"), 0, 8);
    Builder h{r, header};
    h.number(QStringLiteral("Magic"), 0, 4, true);
    h.number(QStringLiteral("Architectures"), 4, 4);
    out.push_back(header);
    for (quint64 n = 0; n < *count; ++n) {
        const qint64 a = 8 + qint64(n) * 20;
        Field arch = group(QStringLiteral("Architecture %1").arg(n), a, 20);
        Builder b{r, arch};
        const auto cpu = b.number(QStringLiteral("CPU"), a, 4, true, &kCpus);
        b.number(QStringLiteral("CPU subtype"), a + 4, 4, true);
        const auto offset = b.number(QStringLiteral("Offset"), a + 8, 4, true);
        const auto size = b.number(QStringLiteral("Size"), a + 12, 4);
        b.number(QStringLiteral("Alignment"), a + 16, 4);
        if (cpu) {
            const auto it = kCpus.find(*cpu);
            arch.value = it != kCpus.end() ? QLatin1String(it->second) : hex(*cpu);
        }
        out.push_back(arch);
        if (!offset || !size) break;
        Field image = group(QStringLiteral("Image %1").arg(arch.value), qint64(*offset), qint64(*size));
        image.children = parseMachO(buffer, qint64(*offset), 1);
        if (!r.has(qint64(*offset), qint64(*size))) image.problem = true;
        out.push_back(image);
    }
    return out;
}

std::vector<Field> parseMachO(const ByteBuffer& buffer, qint64 base, int depth) {
    Reader r(buffer, false);
    std::vector<Field> out;
    const auto magic = r.u(base, 4);
    if (!magic) return out;
    bool is64 = false;
    if (*magic == 0xFEEDFACE || *magic == 0xFEEDFACF) {
        is64 = *magic == 0xFEEDFACF;
    } else if (*magic == 0xCEFAEDFE || *magic == 0xCFFAEDFE) {
        is64 = *magic == 0xCFFAEDFE;
        r.setBigEndian(true);
    } else if (*magic == 0xBEBAFECA && depth == 0) {
        return parseFat(buffer);
    } else {
        return out;
    }
    static const Names fileTypes{{1, "object"}, {2, "executable"}, {3, "fixed VM library"}, {4, "core"}, {5, "preloaded"},
                                 {6, "dynamic library"}, {7, "dynamic linker"}, {8, "bundle"}, {9, "library stub"},
                                 {10, "debug symbols"}, {11, "kext"}, {12, "fileset"}};
    Field header = group(QStringLiteral("Mach-O header"), base, is64 ? 32 : 28);
    Builder h{r, header};
    h.number(QStringLiteral("Magic"), base, 4, true);
    h.number(QStringLiteral("CPU"), base + 4, 4, true, &kCpus);
    h.number(QStringLiteral("CPU subtype"), base + 8, 4, true);
    h.number(QStringLiteral("File type"), base + 12, 4, false, &fileTypes);
    const auto ncmds = h.number(QStringLiteral("Load commands"), base + 16, 4);
    const auto sizeofcmds = h.number(QStringLiteral("Load commands size"), base + 20, 4);
    h.number(QStringLiteral("Flags"), base + 24, 4, true);
    if (is64) h.number(QStringLiteral("Reserved"), base + 28, 4, true);
    out.push_back(header);
    if (!ncmds || !sizeofcmds) return out;

    static const Names commands{{0x1, "LC_SEGMENT"}, {0x2, "LC_SYMTAB"}, {0xB, "LC_DYSYMTAB"}, {0xC, "LC_LOAD_DYLIB"},
                                {0xD, "LC_ID_DYLIB"}, {0xE, "LC_LOAD_DYLINKER"}, {0x19, "LC_SEGMENT_64"}, {0x1B, "LC_UUID"},
                                {0x1D, "LC_CODE_SIGNATURE"}, {0x1E, "LC_SEGMENT_SPLIT_INFO"}, {0x26, "LC_FUNCTION_STARTS"},
                                {0x29, "LC_DATA_IN_CODE"}, {0x2A, "LC_SOURCE_VERSION"}, {0x32, "LC_BUILD_VERSION"},
                                {0x80000018, "LC_LOAD_WEAK_DYLIB"}, {0x8000001C, "LC_RPATH"}, {0x8000001F, "LC_REEXPORT_DYLIB"},
                                {0x80000022, "LC_DYLD_INFO_ONLY"}, {0x80000028, "LC_MAIN"}, {0x80000033, "LC_DYLD_EXPORTS_TRIE"},
                                {0x80000034, "LC_DYLD_CHAINED_FIXUPS"}};
    const qint64 first = base + (is64 ? 32 : 28);
    Field list = group(QStringLiteral("Load commands"), first, qint64(*sizeofcmds));
    std::vector<Field> segments;
    qint64 at = first;
    for (quint64 n = 0; n < std::min<quint64>(*ncmds, kMaxEntries); ++n) {
        const auto cmd = r.u(at, 4);
        const auto size = r.u(at + 4, 4);
        if (!cmd || !size || *size < 8 || !r.has(at, qint64(*size))) {
            list.children.push_back(problemField(note(QT_TRANSLATE_NOOP("HexTemplates", "A load command that does not fit")), at));
            list.problem = true;
            break;
        }
        const auto it = commands.find(*cmd);
        const QString name = it != commands.end() ? QLatin1String(it->second) : hex(*cmd);
        Field c = group(name, at, qint64(*size));
        Builder b{r, c};
        b.number(QStringLiteral("Command"), at, 4, true, &commands);
        b.number(QStringLiteral("Size"), at + 4, 4);
        if (*cmd == 0x1 || *cmd == 0x19) {
            const bool s64 = *cmd == 0x19;
            const int w = s64 ? 8 : 4;
            const QString segment = r.text(at + 8, 16);
            b.bytes(QStringLiteral("Segment"), at + 8, 16, segment);
            qint64 p = at + 24;
            b.number(QStringLiteral("VM address"), p, w, true);
            b.number(QStringLiteral("VM size"), p + w, w);
            const auto fileoff = b.number(QStringLiteral("File offset"), p + 2 * w, w, true);
            const auto filesize = b.number(QStringLiteral("File size"), p + 3 * w, w);
            p += 4 * w;
            b.number(QStringLiteral("Maximum protection"), p, 4, true);
            b.number(QStringLiteral("Initial protection"), p + 4, 4, true);
            const auto nsects = b.number(QStringLiteral("Sections"), p + 8, 4);
            b.number(QStringLiteral("Flags"), p + 12, 4, true);
            p += 16;
            const int sectSize = s64 ? 80 : 68;
            for (quint64 k = 0; nsects && k < std::min<quint64>(*nsects, 256) && r.has(p, sectSize) && p + sectSize <= at + qint64(*size); ++k) {
                const QString sect = r.text(p, 16);
                Field s = group(QStringLiteral("Section %1").arg(sect), p, sectSize, sect);
                Builder e{r, s};
                e.bytes(QStringLiteral("Section"), p, 16, sect);
                e.bytes(QStringLiteral("Segment"), p + 16, 16, r.text(p + 16, 16));
                e.number(QStringLiteral("Address"), p + 32, w, true);
                e.number(QStringLiteral("Size"), p + 32 + w, w);
                const qint64 q = p + 32 + 2 * w;
                e.number(QStringLiteral("Offset"), q, 4, true);
                e.number(QStringLiteral("Alignment"), q + 4, 4);
                e.number(QStringLiteral("Relocations offset"), q + 8, 4, true);
                e.number(QStringLiteral("Relocations"), q + 12, 4);
                e.number(QStringLiteral("Flags"), q + 16, 4, true);
                c.children.push_back(s);
                p += sectSize;
            }
            c.value = segment;
            c.name = QStringLiteral("%1 %2").arg(name, segment);
            if (fileoff && filesize && *filesize) {
                Field contents = group(QStringLiteral("Segment %1").arg(segment), base + qint64(*fileoff), qint64(*filesize),
                                       QStringLiteral("%1 bytes").arg(*filesize));
                if (!r.has(contents.offset, contents.length)) {
                    contents.problem = true;
                    contents.value = note(QT_TRANSLATE_NOOP("HexTemplates", "(outside the file)"));
                    contents.length = std::max<qint64>(0, r.size() - contents.offset);
                }
                segments.push_back(contents);
            }
        } else if (*cmd == 0x1B && *size >= 24) {
            b.bytes(QStringLiteral("UUID"), at + 8, 16, QString::fromLatin1(r.bytes(at + 8, 16).toHex().toUpper()));
            c.value = c.children.back().value;
        } else if ((*cmd == 0xC || *cmd == 0xD || *cmd == 0x80000018 || *cmd == 0x8000001F || *cmd == 0xE || *cmd == 0x8000001C) && *size >= 12) {
            const auto offset = r.u(at + 8, 4);
            if (offset && *offset < *size) {
                const QString path = r.text(at + qint64(*offset), qint64(*size - *offset));
                b.bytes(QStringLiteral("Name"), at + qint64(*offset), qint64(*size - *offset), path);
                c.value = path;
            }
        } else if (*cmd == 0x80000028 && *size >= 24) {
            b.number(QStringLiteral("Entry offset"), at + 8, 8, true);
            b.number(QStringLiteral("Stack size"), at + 16, 8);
        }
        list.children.push_back(c);
        at += qint64(*size);
    }
    out.push_back(list);
    // The segments' contents; __TEXT holds the header and the commands too, so they are drawn
    // over it (the tree is sorted with the larger first at the same offset).
    out.insert(out.end(), segments.begin(), segments.end());
    return out;
}

// What the file says may point anywhere (a 64-bit offset read as negative, a length past the
// end): every field is kept within the file, and marked when it was not.
void clampToFile(Field& f, qint64 size) {
    if (f.offset < 0 || f.offset > size) {
        f.offset = std::clamp<qint64>(f.offset, 0, size);
        f.length = 0;
        f.problem = true;
    }
    if (f.length < 0 || f.length > size - f.offset) {
        f.length = f.length < 0 ? 0 : size - f.offset;
        f.problem = true;
    }
    for (Field& c : f.children) clampToFile(c, size);
}

// A group with a problem inside is marked too, so the way to it shows.
bool propagate(Field& f) {
    for (Field& c : f.children) f.problem = propagate(c) || f.problem;
    return f.problem;
}

}  // namespace

const std::vector<Format>& allFormats() {
    static const std::vector<Format> all{Format::Png, Format::Zip, Format::Elf, Format::Pe, Format::MachO};
    return all;
}

QString formatName(Format format) {
    switch (format) {
    case Format::Png: return QStringLiteral("PNG");
    case Format::Zip: return QStringLiteral("ZIP");
    case Format::Elf: return QStringLiteral("ELF");
    case Format::Pe: return QStringLiteral("PE (Windows)");
    case Format::MachO: return QStringLiteral("Mach-O");
    }
    return {};
}

std::optional<Format> detect(const ByteBuffer& buffer) {
    const QByteArray head = buffer.read(0, 8);
    if (head.startsWith(QByteArray("\x89PNG\r\n\x1a\n", 8))) return Format::Png;
    if (head.startsWith("PK\x03\x04") || head.startsWith("PK\x05\x06")) return Format::Zip;
    if (head.startsWith("\x7F" "ELF")) return Format::Elf;
    if (head.startsWith("MZ")) return Format::Pe;
    if (head.size() >= 4) {
        const quint32 le = quint32(uchar(head[0])) | quint32(uchar(head[1])) << 8 | quint32(uchar(head[2])) << 16 | quint32(uchar(head[3])) << 24;
        if (le == 0xFEEDFACE || le == 0xFEEDFACF || le == 0xCEFAEDFE || le == 0xCFFAEDFE) return Format::MachO;
        // CAFEBABE is also a Java class; a universal binary has few architectures.
        if (le == 0xBEBAFECA && head.size() >= 8 && uchar(head[4]) == 0 && uchar(head[5]) == 0 && uchar(head[6]) == 0 &&
            uchar(head[7]) > 0 && uchar(head[7]) <= 32)
            return Format::MachO;
    }
    return std::nullopt;
}

std::vector<Field> parse(const ByteBuffer& buffer, Format format) {
    std::vector<Field> fields;
    switch (format) {
    case Format::Png: fields = parsePng(buffer); break;
    case Format::Zip: fields = parseZip(buffer); break;
    case Format::Elf: fields = parseElf(buffer); break;
    case Format::Pe: fields = parsePe(buffer); break;
    case Format::MachO: fields = parseMachO(buffer, 0); break;
    }
    for (Field& f : fields) {
        clampToFile(f, buffer.size());
        propagate(f);
    }
    std::stable_sort(fields.begin(), fields.end(), [](const Field& a, const Field& b) {
        return a.offset != b.offset ? a.offset < b.offset : a.length > b.length;
    });
    return fields;
}

}  // namespace plumacode::templates

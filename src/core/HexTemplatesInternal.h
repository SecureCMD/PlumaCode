// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// HX-16, HX-30: what the structure templates share: a bounds-checked reader and a builder of
// fields. Only for HexTemplates*.cpp.

#pragma once

#include <QCoreApplication>
#include <QDateTime>
#include <QTimeZone>

#include <algorithm>
#include <map>
#include <optional>

#include "core/ByteBuffer.h"
#include "core/HexTemplates.h"

namespace plumacode::templates::detail {

// Counts and sizes taken from a file are capped: a crafted header cannot ask for millions of
// fields or for gigabytes to be read.
constexpr qint64 kMaxEntries = 4096;
constexpr qint64 kMaxCrc = 16 << 20;

inline QString note(const char* text) {
    return QCoreApplication::translate("HexTemplates", text);
}

inline QString hex(quint64 v) {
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

inline Field group(const QString& name, qint64 offset, qint64 length, const QString& value = {}) {
    Field f;
    f.name = name;
    f.value = value;
    f.offset = offset;
    f.length = length;
    return f;
}

// A group's extent: from its first child to the end of its last.
inline void fit(Field& f) {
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

inline QString dosDateTime(quint64 time, quint64 date) {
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

inline QString unixTime(quint64 seconds) {
    return QDateTime::fromSecsSinceEpoch(qint64(seconds), QTimeZone::UTC).toString(QStringLiteral("yyyy-MM-dd HH:mm:ss 'UTC'"));
}

inline Field problemField(const QString& what, qint64 offset) {
    Field f = group(what, offset, 0);
    f.problem = true;
    return f;
}


// HX-30: the formats in HexTemplatesMore.cpp.
std::vector<Field> parseGif(const ByteBuffer& buffer);
std::vector<Field> parseJpeg(const ByteBuffer& buffer);
std::vector<Field> parseBmp(const ByteBuffer& buffer);
std::vector<Field> parseRiff(const ByteBuffer& buffer);
std::vector<Field> parseIsoBmff(const ByteBuffer& buffer);
std::vector<Field> parsePdf(const ByteBuffer& buffer);
std::vector<Field> parseSqlite(const ByteBuffer& buffer);
std::vector<Field> parseGzip(const ByteBuffer& buffer);
std::vector<Field> parseTar(const ByteBuffer& buffer);
std::vector<Field> parseJavaClass(const ByteBuffer& buffer);
std::vector<Field> parseDex(const ByteBuffer& buffer);
std::vector<Field> parseWasm(const ByteBuffer& buffer);

}  // namespace plumacode::templates::detail

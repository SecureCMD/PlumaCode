// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// T-17: zip archives for the tests (a .vsix is one): each file stored or deflated.

#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QtEndian>

#include "core/HexCodecs.h"

namespace zipsample {

struct Entry {
    QString name;
    QByteArray data;
    bool deflate = true;
};

inline quint32 crc32(const QByteArray& data) {
    quint32 crc = 0xFFFFFFFF;
    for (char c : data) {
        crc ^= quint8(c);
        for (int k = 0; k < 8; ++k) crc = (crc >> 1) ^ (0xEDB88320 & (0 - (crc & 1)));
    }
    return ~crc;
}

inline void put16(QByteArray& out, quint16 v) {
    char b[2];
    qToLittleEndian(v, b);
    out.append(b, 2);
}

inline void put32(QByteArray& out, quint32 v) {
    char b[4];
    qToLittleEndian(v, b);
    out.append(b, 4);
}

inline QByteArray make(const QList<Entry>& entries, const QByteArray& comment = {}) {
    QByteArray out;
    QByteArray central;
    for (const Entry& e : entries) {
        const QByteArray name = e.name.toUtf8();
        const QByteArray packed = e.deflate ? plumacode::codecs::encode(plumacode::codecs::Codec::Deflate, e.data).bytes : e.data;
        const quint32 crc = crc32(e.data);
        const quint32 offset = quint32(out.size());
        put32(out, 0x04034b50);
        put16(out, 20);
        put16(out, 0);
        put16(out, e.deflate ? 8 : 0);
        put32(out, 0);  // time and date
        put32(out, crc);
        put32(out, quint32(packed.size()));
        put32(out, quint32(e.data.size()));
        put16(out, quint16(name.size()));
        put16(out, 0);
        out += name + packed;
        put32(central, 0x02014b50);
        put16(central, 20);
        put16(central, 20);
        put16(central, 0);
        put16(central, e.deflate ? 8 : 0);
        put32(central, 0);
        put32(central, crc);
        put32(central, quint32(packed.size()));
        put32(central, quint32(e.data.size()));
        put16(central, quint16(name.size()));
        put16(central, 0);
        put16(central, 0);
        put16(central, 0);
        put16(central, 0);
        put32(central, 0);
        put32(central, offset);
        central += name;
    }
    const quint32 start = quint32(out.size());
    out += central;
    put32(out, 0x06054b50);
    put16(out, 0);
    put16(out, 0);
    put16(out, quint16(entries.size()));
    put16(out, quint16(entries.size()));
    put32(out, quint32(central.size()));
    put32(out, start);
    put16(out, quint16(comment.size()));
    out += comment;
    return out;
}

}  // namespace zipsample

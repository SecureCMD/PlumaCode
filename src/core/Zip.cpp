// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "core/Zip.h"

#include <QCoreApplication>
#include <QtEndian>

#include <algorithm>

#include "core/HexCodecs.h"

namespace plumacode::zip {

namespace {

quint16 u16(QByteArrayView d, qsizetype at) {
    return qFromLittleEndian<quint16>(d.data() + at);
}

quint32 u32(QByteArrayView d, qsizetype at) {
    return qFromLittleEndian<quint32>(d.data() + at);
}

QString tr(const char* text) {
    return QCoreApplication::translate("Zip", text);
}

}  // namespace

std::optional<QHash<QString, QByteArray>> read(QByteArrayView data, const std::function<bool(const QString&)>& want, QString* error) {
    auto fail = [error](const QString& message) -> std::optional<QHash<QString, QByteArray>> {
        if (error) *error = message;
        return std::nullopt;
    };
    // The end of central directory record: 22 bytes and a comment of up to 64 KiB, at the end.
    constexpr qsizetype kEnd = 22;
    qsizetype end = -1;
    for (qsizetype at = data.size() - kEnd; at >= 0 && at >= data.size() - kEnd - 0xFFFF; --at)
        if (u32(data, at) == 0x06054b50) {
            end = at;
            break;
        }
    if (end < 0) return fail(tr("not a zip archive"));
    const int count = u16(data, end + 10);
    qsizetype at = u32(data, end + 16);
    QHash<QString, QByteArray> files;
    for (int i = 0; i < count; ++i) {
        if (at < 0 || at + 46 > data.size() || u32(data, at) != 0x02014b50) return fail(tr("the archive is damaged"));
        const int flags = u16(data, at + 8);
        const int method = u16(data, at + 10);
        const qsizetype packed = u32(data, at + 20);
        const qsizetype size = u32(data, at + 24);
        const int nameLength = u16(data, at + 28);
        const int extra = u16(data, at + 30);
        const int comment = u16(data, at + 32);
        const qsizetype local = u32(data, at + 42);
        if (at + 46 + nameLength > data.size()) return fail(tr("the archive is damaged"));
        const QString name = QString::fromUtf8(data.sliced(at + 46, nameLength));
        at += 46 + nameLength + extra + comment;
        if (name.endsWith(u'/') || (want && !want(name))) continue;
        if (flags & 1) return fail(tr("%1 is encrypted").arg(name));
        if (local + 30 > data.size() || u32(data, local) != 0x04034b50) return fail(tr("the archive is damaged"));
        const qsizetype start = local + 30 + u16(data, local + 26) + u16(data, local + 28);
        if (start + packed > data.size()) return fail(tr("the archive is damaged"));
        const QByteArrayView bytes = data.sliced(start, packed);
        if (method == 0) {
            files.insert(name, bytes.toByteArray());
        } else if (method == 8) {
            const codecs::Result r = codecs::decode(codecs::Codec::Deflate, bytes, std::max<qint64>(size, 1));
            if (!r.ok() || r.bytes.size() != size) return fail(tr("%1 cannot be read: %2").arg(name, r.error));
            files.insert(name, r.bytes);
        } else {
            return fail(tr("%1 is compressed in a way PlumaCode does not read").arg(name));
        }
    }
    return files;
}

}  // namespace plumacode::zip

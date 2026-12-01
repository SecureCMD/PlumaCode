// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "remote/RemotePath.h"

namespace plumacode::remote {

bool isRemote(QStringView path) {
    return path.startsWith(kScheme);
}

std::optional<RemotePath> parse(const QString& path) {
    if (!isRemote(path)) return std::nullopt;
    const qsizetype start = kScheme.size();
    // An IPv6 destination has "/" nowhere, but ":" everywhere: the path starts at the first "/".
    const qsizetype slash = path.indexOf(u'/', start);
    if (slash < 0) return std::nullopt;
    RemotePath out{path.mid(start, slash - start), path.mid(slash)};
    if (!sshArguments(out.destination)) return std::nullopt;
    return out;
}

QString join(const QString& destination, const QString& serverPath) {
    return kScheme.toString() + destination + (serverPath.startsWith(u'/') ? serverPath : u'/' + serverPath);
}

std::optional<QStringList> sshArguments(const QString& destination) {
    if (destination.isEmpty() || destination.startsWith(u'-')) return std::nullopt;
    for (const QChar c : destination)
        if (c.isSpace() || c == u'/' || c.unicode() < 0x20) return std::nullopt;
    const qsizetype at = destination.lastIndexOf(u'@');
    const QString user = at < 0 ? QString() : destination.left(at + 1);
    QString host = destination.mid(at + 1);
    QString port;
    if (host.startsWith(u'[')) {  // [address] or [address]:port
        const qsizetype close = host.indexOf(u']');
        if (close < 0) return std::nullopt;
        const QString rest = host.mid(close + 1);
        if (!rest.isEmpty() && !rest.startsWith(u':')) return std::nullopt;
        port = rest.mid(1);
        host = host.mid(1, close - 1);
        if (rest.isEmpty()) port.clear();
        else if (port.isEmpty()) return std::nullopt;
    } else if (host.count(u':') == 1) {  // host:port (a bare IPv6 address has several)
        const qsizetype colon = host.indexOf(u':');
        port = host.mid(colon + 1);
        host = host.left(colon);
        if (port.isEmpty()) return std::nullopt;
    }
    if (host.isEmpty()) return std::nullopt;
    if (port.isEmpty()) return QStringList{user + host};
    bool ok = false;
    const int number = port.toInt(&ok);
    if (!ok || number <= 0 || number > 65535) return std::nullopt;
    return QStringList{QStringLiteral("-p"), port, user + host};
}

}  // namespace plumacode::remote

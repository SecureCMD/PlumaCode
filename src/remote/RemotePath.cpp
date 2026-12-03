// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "remote/RemotePath.h"

namespace plumacode::remote {

bool isRemote(QStringView path) {
    return path.startsWith(kScheme) || path.startsWith(kWslScheme);
}

bool isWslDistributionName(QStringView name) {
    if (name.isEmpty() || name.size() > 64) return false;
    for (const QChar c : name)
        if (!(c.isLetterOrNumber() && c.unicode() < 0x80) && c != u'.' && c != u'-' && c != u'_') return false;
    return true;
}

std::optional<QString> wslDistribution(const QString& destination) {
    if (!destination.startsWith(kWslPrefix)) return std::nullopt;
    const QString name = destination.mid(kWslPrefix.size());
    if (!isWslDistributionName(name)) return std::nullopt;
    return name;
}

std::optional<QString> fromWslShare(const QString& path) {
    QString p = path;
    p.replace(u'\\', u'/');
    for (const QLatin1StringView share : {QLatin1StringView("//wsl.localhost/"), QLatin1StringView("//wsl$/")}) {
        if (!p.startsWith(share, Qt::CaseInsensitive)) continue;
        const QString rest = p.mid(share.size());
        const qsizetype slash = rest.indexOf(u'/');
        const QString name = slash < 0 ? rest : rest.left(slash);
        if (!isWslDistributionName(name)) return std::nullopt;
        return kWslScheme.toString() + name + (slash < 0 ? QStringLiteral("/") : rest.mid(slash));
    }
    return std::nullopt;
}

QString displayName(const QString& destination) {
    if (const auto name = wslDistribution(destination)) return *name + QStringLiteral(" (WSL)");
    return destination;
}

std::optional<RemotePath> parse(const QString& path) {
    if (path.startsWith(kWslScheme)) {
        const qsizetype start = kWslScheme.size();
        const qsizetype slash = path.indexOf(u'/', start);
        if (slash < 0) return std::nullopt;
        const QString name = path.mid(start, slash - start);
        if (!isWslDistributionName(name)) return std::nullopt;
        return RemotePath{kWslPrefix.toString() + name, path.mid(slash)};
    }
    if (!path.startsWith(kScheme)) return std::nullopt;
    const qsizetype start = kScheme.size();
    // An IPv6 destination has "/" nowhere, but ":" everywhere: the path starts at the first "/".
    const qsizetype slash = path.indexOf(u'/', start);
    if (slash < 0) return std::nullopt;
    RemotePath out{path.mid(start, slash - start), path.mid(slash)};
    if (!sshArguments(out.destination)) return std::nullopt;
    return out;
}

QString join(const QString& destination, const QString& serverPath) {
    const QString path = serverPath.startsWith(u'/') ? serverPath : u'/' + serverPath;
    if (const auto name = wslDistribution(destination)) return kWslScheme.toString() + *name + path;
    return kScheme.toString() + destination + path;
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

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "fs/Paths.h"

#include <QDir>
#include <QFileInfo>

#include "remote/RemotePath.h"

namespace plumacode::paths {

bool isRemote(const QString& path) {
    return remote::isRemote(path);
}

QString absolute(const QString& path) {
    // R-30: Windows' share of a WSL distribution's files: in the distribution, with its agent.
    if (const auto wsl = remote::fromWslShare(path)) return absolute(*wsl);
    if (const auto r = remote::parse(path)) return remote::join(r->destination, QDir::cleanPath(r->path));
    if (path.isEmpty()) return path;
    return QDir::cleanPath(QFileInfo(path).absoluteFilePath());
}

QString parent(const QString& path) {
    if (const auto r = remote::parse(path)) {
        const QString clean = QDir::cleanPath(r->path);
        if (clean == QLatin1String("/")) return {};
        const qsizetype slash = clean.lastIndexOf(u'/');
        return remote::join(r->destination, slash <= 0 ? QStringLiteral("/") : clean.left(slash));
    }
    const QFileInfo info(path);
    const QString dir = info.absolutePath();
    return dir == QDir::cleanPath(info.absoluteFilePath()) ? QString() : dir;
}

QString fileName(const QString& path) {
    if (const auto r = remote::parse(path)) return QDir::cleanPath(r->path).section(u'/', -1);
    return QFileInfo(path).fileName();
}

QString display(const QString& path) {
    if (const auto r = remote::parse(path)) return remote::displayName(r->destination) + u':' + r->path;
    return QDir::toNativeSeparators(path);
}

}  // namespace plumacode::paths

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QString>
#include <QStringList>
#include <QStringView>

#include <optional>

namespace plumacode::remote {

// Files on a server are named "ssh://DESTINATION/absolute/path" (phase 7). DESTINATION is what
// one would pass to ssh: a host of ~/.ssh/config, or [user@]host[:port] (an IPv6 address goes
// in brackets when it has a port: [::1]:2222). The path is the server's, always absolute.
struct RemotePath {
    QString destination;
    QString path;  // on the server: "/home/me/project"

    bool operator==(const RemotePath&) const = default;
};

inline constexpr QStringView kScheme = u"ssh://";

bool isRemote(QStringView path);
// nullopt if `path` is not a well-formed remote path.
std::optional<RemotePath> parse(const QString& path);
QString join(const QString& destination, const QString& serverPath);

// What to give ssh for `destination`: "-p PORT HOST" when it has a port, else just it.
// nullopt if it is not a valid destination (empty, spaces, or starting with "-").
std::optional<QStringList> sshArguments(const QString& destination);

}  // namespace plumacode::remote

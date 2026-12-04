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
//
// R-30: files in a WSL distribution of Windows are "wsl://DISTRIBUTION/absolute/path", whose
// destination is "wsl+DISTRIBUTION" (as VS Code names them): the same agent, started with
// wsl.exe instead of ssh.
struct RemotePath {
    QString destination;
    QString path;  // on the server: "/home/me/project"

    bool operator==(const RemotePath&) const = default;
};

inline constexpr QStringView kScheme = u"ssh://";
inline constexpr QStringView kWslScheme = u"wsl://";
inline constexpr QStringView kWslPrefix = u"wsl+";  // of a WSL destination

bool isRemote(QStringView path);
// nullopt if `path` is not a well-formed remote path.
std::optional<RemotePath> parse(const QString& path);
QString join(const QString& destination, const QString& serverPath);

// R-30: the distribution of a WSL destination ("wsl+Ubuntu": "Ubuntu"); nullopt for a server's.
std::optional<QString> wslDistribution(const QString& destination);
// Whether `name` can be a WSL distribution's: letters, digits, ".", "-" and "_".
bool isWslDistributionName(QStringView name);
// A path of Windows' share of a distribution's files ("\\wsl.localhost\Ubuntu\home\me",
// "//wsl$/Ubuntu/home/me") as "wsl://Ubuntu/home/me"; nullopt for any other path.
std::optional<QString> fromWslShare(const QString& path);
// What `destination` is called for people: "Ubuntu (WSL)" for a distribution, else itself.
QString displayName(const QString& destination);

// What to give ssh for `destination`: "-p PORT HOST" when it has a port, else just it.
// nullopt if it is not a valid destination (empty, spaces, or starting with "-").
std::optional<QStringList> sshArguments(const QString& destination);

}  // namespace plumacode::remote

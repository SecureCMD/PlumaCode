// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QString>

namespace plumacode::paths {

// Paths of documents and folders, local ("/home/me/a.txt", "C:/a.txt") or on a server
// ("ssh://dev/home/me/a.txt", remote/RemotePath.h). QFileInfo only knows local paths: it
// would take a remote one for a relative path.

bool isRemote(const QString& path);
// The absolute, clean form of `path` (a local relative path is taken from the current folder).
QString absolute(const QString& path);
// The folder that contains `path` ("" for a root).
QString parent(const QString& path);
QString fileName(const QString& path);
// `path` as shown to people: native separators for local paths, "host:/path" for remote ones
// ("Ubuntu (WSL):/path" in WSL). absolute() takes Windows' share of a WSL distribution
// ("\\wsl.localhost\Ubuntu\…") to "wsl://Ubuntu/…".
QString display(const QString& path);

}  // namespace plumacode::paths

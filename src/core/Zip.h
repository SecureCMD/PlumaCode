// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// T-17: the files of a zip archive (a VS Code extension, .vsix, is one), stored or deflated.
// Enough for extensions: no ZIP64, no encryption.

#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QHash>
#include <QString>

#include <functional>
#include <optional>

namespace plumacode::zip {

// The files whose names `want` accepts (all if it is empty), by name ('/' separated, as in the
// archive). Nullopt, with `error`, if `data` is not a zip archive or a wanted file cannot be read.
std::optional<QHash<QString, QByteArray>> read(QByteArrayView data, const std::function<bool(const QString&)>& want = {},
                                               QString* error = nullptr);

}  // namespace plumacode::zip

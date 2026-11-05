// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD
//
// JSON with comments (JSONC), the format of PlumaCode's settings and themes: // and /* */
// comments and trailing commas are allowed. They are removed and the rest is parsed by Qt.

#pragma once

#include <QByteArray>
#include <QJsonDocument>

namespace plumacode {

// Removes comments and trailing commas (outside strings). Line breaks inside comments are kept
// so that error offsets keep pointing at the right line.
QByteArray stripJsonc(const QByteArray& jsonc);

// Parses JSONC; `error` receives a message with the line number when it fails.
QJsonDocument parseJsonc(const QByteArray& jsonc, QString* error = nullptr);

}  // namespace plumacode

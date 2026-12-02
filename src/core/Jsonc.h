// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// JSON with comments (JSONC), the format of PlumaCode's settings and themes: // and /* */
// comments and trailing commas are allowed. They are removed and the rest is parsed by Qt.

#pragma once

#include <QByteArray>
#include <QJsonDocument>
#include <QJsonValue>
#include <QStringList>

#include <optional>

namespace plumacode {

// Removes comments and trailing commas (outside strings). Line breaks inside comments are kept
// so that error offsets keep pointing at the right line.
QByteArray stripJsonc(const QByteArray& jsonc);

// Parses JSONC; `error` receives a message with the line number when it fails.
QJsonDocument parseJsonc(const QByteArray& jsonc, QString* error = nullptr);

// Sets the member at `path` (keys of nested objects, e.g. {"markdown", "remoteImages"}) to
// `value`, keeping the rest of the text, comments included, as it is. A member that is there
// gets its value replaced; otherwise it is added at the start of the deepest object of the path
// that exists, with the objects it needs. Returns nothing if the text is not a JSONC object.
std::optional<QByteArray> setJsoncValue(const QByteArray& jsonc, const QStringList& path, const QJsonValue& value);

}  // namespace plumacode

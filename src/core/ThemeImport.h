// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD
//
// T-13: themes of other editors as PlumaCode themes: a VS Code colour theme (.json, its
// "colors" and "tokenColors") or a TextMate / Sublime Text theme (.tmTheme, an XML property
// list). Their colours are mapped to PlumaCode's keys (the editor's, the syntax categories by
// their TextMate scopes, and, from VS Code, the window's); the rest comes from the built-in
// light or dark theme, as the imported one is light or dark.

#pragma once

#include <QByteArray>
#include <QString>

#include <optional>

namespace plumacode::themeimport {

// The theme as a PlumaCode theme file (JSONC), or nullopt with `error`.
std::optional<QByteArray> fromVsCode(const QByteArray& json, const QString& name, QString* error = nullptr);
std::optional<QByteArray> fromTmTheme(const QByteArray& xml, const QString& name, QString* error = nullptr);
// Whichever the file is, by its contents ("" `error` and nullopt if it is a PlumaCode theme).
std::optional<QByteArray> convert(const QByteArray& data, const QString& name, QString* error = nullptr);

}  // namespace plumacode::themeimport

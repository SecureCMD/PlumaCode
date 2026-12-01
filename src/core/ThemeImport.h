// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// T-13: themes of other editors as PlumaCode themes: a VS Code colour theme (.json, its
// "colors" and "tokenColors") or a TextMate / Sublime Text theme (.tmTheme, an XML property
// list). Their colours are mapped to PlumaCode's keys (the editor's, the syntax categories by
// their TextMate scopes, and, from VS Code, the window's); the rest comes from the built-in
// light or dark theme, as the imported one is light or dark.

#pragma once

#include <QByteArray>
#include <QList>
#include <QString>

#include <functional>
#include <optional>

namespace plumacode::themeimport {

// T-17: the files a VS Code theme takes from others: "include" (a theme it goes on top of) and
// "tokenColors" naming a file (.json or .tmTheme), relative to the theme. `path` is the file's
// path, as the loader knows it (on disk, or in a .vsix); nullopt if there is no such file.
using Loader = std::function<std::optional<QByteArray>(const QString& path)>;

// The theme as a PlumaCode theme file (JSONC), or nullopt with `error`. `path`: where the
// theme is, for `load` to find what it includes.
std::optional<QByteArray> fromVsCode(const QByteArray& json, const QString& name, QString* error = nullptr,
                                     const QString& path = {}, const Loader& load = {});
std::optional<QByteArray> fromTmTheme(const QByteArray& xml, const QString& name, QString* error = nullptr);
// Whichever the file is, by its contents ("" `error` and nullopt if it is a PlumaCode theme).
std::optional<QByteArray> convert(const QByteArray& data, const QString& name, QString* error = nullptr,
                                  const QString& path = {}, const Loader& load = {});

// T-17: the colour themes a VS Code extension brings ("contributes" → "themes" in its
// package.json): their names and paths (`folder`, the package's, joined to theirs).
struct ExtensionTheme {
    QString label;
    QString path;
};
QList<ExtensionTheme> extensionThemes(const QByteArray& packageJson, const QString& folder);
// `relative` from the folder of the file `from`, without "." and "..".
QString resolvePath(const QString& from, const QString& relative);

}  // namespace plumacode::themeimport

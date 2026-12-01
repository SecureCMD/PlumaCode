// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QString>
#include <QStringList>

#include "core/Settings.h"

// NF-09: the interface in English (the source texts) or Spanish.
namespace language {

// "en" or "es": the one chosen in the settings, or for System the first of the system's
// languages (QLocale::uiLanguages(), most preferred first) that PlumaCode has.
QString choose(plumacode::Settings::Language setting, const QStringList& systemLanguages);

// Loads PlumaCode's and Qt's translations for `code` into the application. Nothing for "en".
// Call it before any window exists: texts are translated when the widgets are built.
void install(const QString& code);

// The language chosen in the user's settings file, read on its own (main() needs it before
// the first window, which reads the settings itself).
plumacode::Settings::Language fromSettingsFile(const QString& path);

}  // namespace language

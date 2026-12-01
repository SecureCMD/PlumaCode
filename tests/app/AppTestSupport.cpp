// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Linked into every application test: windows read their settings from a folder of their own
// under the system's temporary directory, never from the user's settings file.

#include <QCoreApplication>
#include <QDir>

#include "app/SettingsStore.h"

namespace {

const bool isolated = [] {
    SettingsStore::setUserPathForTesting(QDir::tempPath() +
                                         QStringLiteral("/plumacode-test-%1/settings.jsonc").arg(QCoreApplication::applicationPid()));
    return true;
}();

}  // namespace

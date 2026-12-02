// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QString>
#include <QStringList>

// The Finder extension (MAC-02, MAC-03): macOS turns extensions off until the user turns them
// on. PlumaCode asks pluginkit whether it is on, and can turn it on.
namespace finder {

inline constexpr const char* extensionId = "com.plumacode.app.FinderExtension";

enum class State {
    Missing,        // not in this build of the app
    NotRegistered,  // macOS does not know it yet
    Disabled,
    Enabled,
};

// The state of `id` in the output of `pluginkit -m -i <id>`: a line "+    id(1.0)" when it is
// on, "-" when it is off, no mark when the user has not chosen yet (off).
State parsePluginKit(const QString& output, const QString& id = QString::fromLatin1(extensionId));

// Contents/PlugIns/PlumaCodeFinder.appex of the running app ("" if there is none).
QString extensionPath();
State state();
// The paths of the copies of the extension macOS has registered, from `pluginkit -m -v`.
QStringList registeredPaths(const QString& output, const QString& id = QString::fromLatin1(extensionId));
// Registers the extension of this app with macOS (forgetting other copies, such as development
// builds: Finder may pick one whose signature no longer matches) and turns it on. False if
// pluginkit failed.
bool enable(QString* error = nullptr);
// Opens the place in System Settings where extensions are turned on and off.
void openSystemSettings();

}  // namespace finder

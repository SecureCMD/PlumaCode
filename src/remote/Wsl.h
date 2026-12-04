// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

#include <optional>

// R-30: the WSL distributions of Windows, whose folders open as "wsl://NAME/path" (RemotePath.h).
namespace plumacode::remote::wsl {

// Whether this system has WSL: Windows, with wsl.exe.
bool available();
// Tests: makes available() say `on` (the WSL menus on any system); null goes back to the system.
void setAvailableForTesting(std::optional<bool> on);
// The distributions installed, the default one first (`wsl.exe -l -q`); empty without WSL.
// Docker Desktop's own ones are left out.
QStringList distributions(int timeoutMs = 10000);
// What `wsl -l -q` prints (UTF-16, or UTF-8 with WSL_UTF8=1): one name per line.
QStringList parseDistributions(const QByteArray& output);

}  // namespace plumacode::remote::wsl

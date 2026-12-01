// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QString>

class QMenu;
class QWidget;

// MAC-06: macOS window tabs and the Window menu. Qt turns tabs off for each window; PlumaCode's
// windows take part in them, so "Merge All Windows", "Show Tab Bar" and the system setting
// "Prefer tabs when opening documents" work as in other Mac apps. Outside macOS, nothing.
namespace mac {

// Lets `window` (a top-level widget with its native window created) be a tab of the others.
void allowWindowTabs(QWidget* window);
// The menu where macOS lists the windows and adds its tab commands.
void setWindowsMenu(QMenu* menu);
// For tests: the window's tabbing identifier, and whether it may become a tab.
QString windowTabbingIdentifier(QWidget* window);
bool windowTabsAllowed(QWidget* window);

}  // namespace mac

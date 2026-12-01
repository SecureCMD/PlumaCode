// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// MAC-06 outside macOS: there are no window tabs.

#include "macos/MacWindows.h"

namespace mac {

void allowWindowTabs(QWidget*) {}
void setWindowsMenu(QMenu*) {}
QString windowTabbingIdentifier(QWidget*) {
    return {};
}
bool windowTabsAllowed(QWidget*) {
    return false;
}

}  // namespace mac

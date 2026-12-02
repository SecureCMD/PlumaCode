// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// The look of the window around the editors, from the theme's "ui" section (U-03): a Qt style
// sheet for the tabs, side bar, panels, menus and status bar. A theme without that section
// leaves the window to the system's style.

#pragma once

#include <QString>

#include "core/Theme.h"

namespace chrome {

// The style sheet for `ui`, or an empty one when the theme does not style the window.
QString styleSheet(const plumacode::Theme::Ui& ui);

// SYS-01: for a list whose items have ticks (System Integration; Git's changes draw their own,
// GT-10). macOS's style draws none in a list (in the dark, nor under a style sheet), so they
// could only be ticked blind: a square framed in the list's text colour, filled when ticked, half
// filled when partly.
QString ticks();

}  // namespace chrome

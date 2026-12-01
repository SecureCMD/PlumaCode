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

}  // namespace chrome

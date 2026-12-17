// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QProcessEnvironment>

namespace plumacode {

// The program's environment, as it is now, for a process it starts. QA-03: Qt's own reads it on
// macOS through Foundation (NSProcessInfo), a dictionary and a string object per variable for
// every git command, freed only when an autorelease pool drains; this reads the C library's.
QProcessEnvironment systemEnvironment();

}  // namespace plumacode

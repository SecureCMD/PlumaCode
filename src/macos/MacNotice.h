// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QString>

// DP-03: a notice in macOS's Notification Centre (permission asked the first time). Only from
// the application bundle: a bare executable (the tests) has none to show it with.
namespace mac {

void postNotice(const QString& title, const QString& body);

}  // namespace mac

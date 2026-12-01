// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// WS-14: on Windows, the Jump List (the menu of PlumaCode's taskbar button): a "New Window"
// task and the recent folders, each opening PlumaCode with that folder. Elsewhere it does
// nothing (macOS has the Dock menu, made in main.cpp; Linux the .desktop file's action).

#pragma once

#include <QStringList>

namespace jumplist {

// Replaces the list: `newWindow` is the task's title, `category` the folders' heading.
void update(const QStringList& folders, const QString& newWindow, const QString& category);

}  // namespace jumplist

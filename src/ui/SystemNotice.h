// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// DP-03: a notice from the system (macOS's Notification Centre, the desktop's notifications on
// Linux, a balloon from the notification area on Windows), and the Dock icon or the taskbar
// button asking for attention, for something that finished while the window was not in front.

#pragma once

#include <QString>

#include <functional>

class QWidget;

namespace notice {

// Shows `title` and `body`; `window` asks for attention too. Nothing happens where the system
// has no way (Linux without notify-send).
void show(QWidget* window, const QString& title, const QString& body);

// Tests: notices go here instead of to the system (none: to the system again).
void setHandlerForTesting(std::function<void(const QString& title, const QString& body)> handler);

}  // namespace notice

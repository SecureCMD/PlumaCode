// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "macos/MacWindows.h"

#include <QGuiApplication>
#include <QMenu>
#include <QWidget>

#import <AppKit/AppKit.h>

namespace mac {

namespace {

NSWindow* nativeWindow(QWidget* window) {
    // Only Cocoa windows are NSViews (not with -platform offscreen, as some tests run).
    if (QGuiApplication::platformName() != QLatin1String("cocoa")) return nil;
    if (!window || !window->windowHandle()) return nil;
    NSView* view = (__bridge NSView*)reinterpret_cast<void*>(window->winId());
    return view.window;
}

}  // namespace

void allowWindowTabs(QWidget* window) {
    NSWindow* ns = nativeWindow(window);
    if (!ns) return;
    ns.tabbingIdentifier = @"PlumaCode";
    ns.tabbingMode = NSWindowTabbingModeAutomatic;  // as the user's system setting says
}

void setWindowsMenu(QMenu* menu) {
    if (!menu || QGuiApplication::platformName() != QLatin1String("cocoa")) return;
    if (NSMenu* ns = menu->toNSMenu()) NSApp.windowsMenu = ns;
}

QString windowTabbingIdentifier(QWidget* window) {
    NSWindow* ns = nativeWindow(window);
    return ns ? QString::fromNSString(ns.tabbingIdentifier) : QString();
}

bool windowTabsAllowed(QWidget* window) {
    NSWindow* ns = nativeWindow(window);
    return ns && ns.tabbingMode != NSWindowTabbingModeDisallowed;
}

}  // namespace mac

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/SystemNotice.h"

#include <QApplication>
#include <QProcess>
#include <QStandardPaths>
#include <QSystemTrayIcon>
#include <QTimer>
#include <QWidget>

#ifdef Q_OS_MACOS
#include "macos/MacNotice.h"
#endif

namespace notice {

namespace {

std::function<void(const QString&, const QString&)>& handler() {
    static std::function<void(const QString&, const QString&)> h;
    return h;
}

}  // namespace

void setHandlerForTesting(std::function<void(const QString& title, const QString& body)> h) { handler() = std::move(h); }

void show(QWidget* window, const QString& title, const QString& body) {
    if (handler()) {
        handler()(title, body);
        return;
    }
    if (window) QApplication::alert(window->window());
#if defined(Q_OS_MACOS)
    mac::postNotice(title, body);
#elif defined(Q_OS_WIN)
    // A balloon (a toast on Windows 10 and 11) from an icon shown only for it.
    if (!QSystemTrayIcon::isSystemTrayAvailable()) return;
    auto* icon = new QSystemTrayIcon(QApplication::windowIcon(), qApp);
    icon->show();
    icon->showMessage(title, body, QSystemTrayIcon::Information, 8000);
    QTimer::singleShot(10000, icon, &QObject::deleteLater);
#else
    // The freedesktop notifications, through the program every desktop has for them.
    const QString program = QStandardPaths::findExecutable(QStringLiteral("notify-send"));
    if (program.isEmpty()) return;
    QProcess::startDetached(program, {QStringLiteral("--app-name=PlumaCode"), QStringLiteral("--icon=plumacode"), title, body});
#endif
}

}  // namespace notice

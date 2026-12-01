// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "app/FinderIntegration.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QUrl>

namespace finder {

namespace {

// Runs pluginkit; its output, or nothing if it failed.
bool pluginkit(const QStringList& arguments, QString* output, QString* error = nullptr) {
    QProcess process;
    process.start(QStringLiteral("/usr/bin/pluginkit"), arguments);
    if (!process.waitForFinished(5000) || process.exitStatus() != QProcess::NormalExit ||
        process.exitCode() != 0) {
        if (error) {
            *error = QString::fromUtf8(process.readAllStandardError()).trimmed();
            if (error->isEmpty()) *error = process.errorString();
        }
        process.kill();
        return false;
    }
    if (output) *output = QString::fromUtf8(process.readAllStandardOutput());
    return true;
}

}  // namespace

State parsePluginKit(const QString& output, const QString& id) {
    const QStringList lines = output.split(QLatin1Char('\n'));
    for (const QString& line : lines) {
        const QString trimmed = line.trimmed();
        // "+    com.plumacode.app.FinderExtension(0.1.0)" (with -v, more columns follow).
        const qsizetype at = trimmed.indexOf(id);
        if (at < 0) continue;
        const QStringView after = QStringView(trimmed).mid(at + id.size());
        if (!after.isEmpty() && after.front() != QLatin1Char('(') && !after.front().isSpace()) continue;
        const QStringView mark = QStringView(trimmed).left(at).trimmed();
        if (mark == QLatin1String("+")) return State::Enabled;
        return State::Disabled;  // "-", "!", "=" or no choice yet
    }
    return State::NotRegistered;
}

QStringList registeredPaths(const QString& output, const QString& id) {
    QStringList paths;
    for (const QString& line : output.split(QLatin1Char('\n'))) {
        if (!line.contains(id + QLatin1Char('('))) continue;
        // "+    id(0.1.0)\tUUID\tdate\t/path/to/PlumaCodeFinder.appex"
        const QString path = line.section(QLatin1Char('\t'), -1).trimmed();
        if (path.startsWith(QLatin1Char('/')) && !paths.contains(path)) paths.append(path);
    }
    return paths;
}

QString extensionPath() {
    const QString path = QDir::cleanPath(QCoreApplication::applicationDirPath() +
                                         QStringLiteral("/../PlugIns/PlumaCodeFinder.appex"));
    return QFileInfo(path).isDir() ? path : QString();
}

State state() {
#ifdef Q_OS_MACOS
    if (extensionPath().isEmpty()) return State::Missing;
    QString output;
    if (!pluginkit({QStringLiteral("-m"), QStringLiteral("-i"), QString::fromLatin1(extensionId)}, &output))
        return State::NotRegistered;
    return parsePluginKit(output);
#else
    return State::Missing;
#endif
}

bool enable(QString* error) {
    const QString path = extensionPath();
    if (path.isEmpty()) {
        if (error) *error = QCoreApplication::translate("Finder", "This copy of PlumaCode has no Finder extension.");
        return false;
    }
    // Other copies first: macOS would keep using one of them.
    QString output;
    if (pluginkit({QStringLiteral("-m"), QStringLiteral("-v"), QStringLiteral("-i"), QString::fromLatin1(extensionId)}, &output)) {
        for (const QString& other : registeredPaths(output))
            if (QFileInfo(other).canonicalFilePath() != QFileInfo(path).canonicalFilePath())
                pluginkit({QStringLiteral("-r"), other}, nullptr);
    }
    // Registered from this copy of the app, then turned on.
    return pluginkit({QStringLiteral("-a"), path}, nullptr, error) &&
           pluginkit({QStringLiteral("-e"), QStringLiteral("use"), QStringLiteral("-i"),
                      QString::fromLatin1(extensionId)},
                     nullptr, error);
}

void openSystemSettings() {
    // System Settings → General → Login Items & Extensions (macOS 13 and later).
    QDesktopServices::openUrl(
        QUrl(QStringLiteral("x-apple.systempreferences:com.apple.LoginItems-Settings.extension")));
}

}  // namespace finder

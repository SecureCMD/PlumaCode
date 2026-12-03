// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "app/CommandLine.h"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QThread>

#include <cstdio>

#include "fs/Paths.h"
#include "remote/RemotePath.h"

namespace cli {

namespace {

// For a shell: 'it''s' → 'it'\''s'.
QString shellQuote(const QString& text) {
    QString quoted = text;
    quoted.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
    return QLatin1Char('\'') + quoted + QLatin1Char('\'');
}

// For an AppleScript string literal.
QString appleScriptQuote(const QString& text) {
    QString quoted = text;
    quoted.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
    quoted.replace(QLatin1Char('"'), QStringLiteral("\\\""));
    return QLatin1Char('"') + quoted + QLatin1Char('"');
}

// The app bundle (macOS) or the executable to start when PlumaCode is not running.
bool startPlumaCode() {
#ifdef Q_OS_MACOS
    const QString bundle = QDir::cleanPath(QCoreApplication::applicationDirPath() + QStringLiteral("/../.."));
    if (bundle.endsWith(QLatin1String(".app")))
        return QProcess::startDetached(QStringLiteral("/usr/bin/open"), {QStringLiteral("-a"), bundle});
#endif
    return QProcess::startDetached(QCoreApplication::applicationFilePath(), {});
}

void print(FILE* to, const QString& text) {
    std::fputs(text.toLocal8Bit().constData(), to);
}

}  // namespace

QString usage() {
    return QStringLiteral(
        "Usage: plumacode [options] [file or folder...]\n"
        "\n"
        "Opens files and folders in PlumaCode, in the window that is open. Files that do not\n"
        "exist open as new documents, saved there.\n"
        "\n"
        "  -w, --wait        Wait until the files are closed (for EDITOR=\"plumacode -w\")\n"
        "  -n, --new-window  Open a new window\n"
        "  -v, --version     Show the version\n"
        "  -h, --help        Show this help\n");
}

Options parse(const QStringList& arguments, const QString& cwd) {
    Options options;
    bool onlyPaths = false;
    for (const QString& argument : arguments) {
        if (!onlyPaths && argument.startsWith(QLatin1Char('-')) && argument.size() > 1) {
            if (argument == QLatin1String("--")) onlyPaths = true;
            else if (argument == QLatin1String("-w") || argument == QLatin1String("--wait")) options.request.wait = true;
            else if (argument == QLatin1String("-n") || argument == QLatin1String("--new-window")) options.request.newWindow = true;
            else if (argument == QLatin1String("-h") || argument == QLatin1String("--help")) options.help = true;
            else if (argument == QLatin1String("-v") || argument == QLatin1String("--version")) options.version = true;
            else {
                options.error = QStringLiteral("Unknown option: %1").arg(argument);
                return options;
            }
            continue;
        }
        // R-22: "ssh://host/path" opens a folder or file on a server; R-30: "wsl://Ubuntu/path" or
        // Windows' share of its files ("\\wsl.localhost\Ubuntu\…"), one in a WSL distribution.
        const QString path = plumacode::paths::isRemote(argument) || plumacode::remote::fromWslShare(argument)
                                 ? argument
                                 : QDir::cleanPath(QDir(cwd).absoluteFilePath(argument));
        options.request.paths.append(plumacode::paths::absolute(path));
    }
    return options;
}

int run(int argc, char* argv[]) {
    QCoreApplication app(argc, argv);
    QStringList arguments = QCoreApplication::arguments().mid(1);
    arguments.removeOne(QStringLiteral("--cli"));
    const Options options = parse(arguments, QDir::currentPath());
    if (!options.error.isEmpty()) {
        print(stderr, options.error + QStringLiteral("\n\n") + usage());
        return 2;
    }
    if (options.help) {
        print(stdout, usage());
        return 0;
    }
    if (options.version) {
        print(stdout, QStringLiteral("PlumaCode %1\n").arg(QStringLiteral(PLUMACODE_VERSION)));
        return 0;
    }
    instance::Result result = instance::send(options.request);
    if (result == instance::Result::NotRunning) {
        if (!startPlumaCode()) {
            print(stderr, QStringLiteral("plumacode: cannot start PlumaCode\n"));
            return 1;
        }
        // Until it listens (it may be restoring a session).
        const QDeadlineTimer deadline(30000);
        while (result == instance::Result::NotRunning && !deadline.hasExpired()) {
            QThread::msleep(100);
            result = instance::send(options.request, InstanceServer::defaultName(), 200);
        }
    }
    switch (result) {
    case instance::Result::Opened:
        return 0;
    case instance::Result::NotRunning:
        print(stderr, QStringLiteral("plumacode: PlumaCode did not start\n"));
        return 1;
    case instance::Result::Failed:
        break;
    }
    print(stderr, QStringLiteral("plumacode: PlumaCode did not answer\n"));
    return 1;
}

QString scriptPath() {
    const QString path = QDir::cleanPath(QCoreApplication::applicationDirPath() +
                                         QStringLiteral("/../Resources/bin/plumacode"));
    return QFileInfo(path).isFile() ? path : QString();
}

Install install(const QString& script, const QString& link, QString* error) {
    auto fail = [error](const QString& text, Install result = Install::Failed) {
        if (error) *error = text;
        return result;
    };
    const QFileInfo existing(link);
    if (existing.isSymLink()) {
        if (existing.symLinkTarget() == QFileInfo(script).absoluteFilePath()) return Install::Installed;
        if (!QFile::remove(link))
            return fail(QCoreApplication::translate("CommandLine", "Cannot replace %1.").arg(link), Install::NeedsAdmin);
    } else if (existing.exists()) {
        return fail(QCoreApplication::translate("CommandLine", "%1 exists and is not a link to PlumaCode. Remove it first.").arg(link));
    }
    const QString folder = existing.absolutePath();
    if (!QDir().mkpath(folder) || !QFileInfo(folder).isWritable())
        return fail(QCoreApplication::translate("CommandLine", "Cannot write in %1.").arg(folder), Install::NeedsAdmin);
    if (!QFile::link(script, link))
        return fail(QCoreApplication::translate("CommandLine", "Cannot create %1.").arg(link), Install::NeedsAdmin);
    return Install::Installed;
}

bool installAsAdmin(const QString& script, const QString& link, QString* error) {
    const QString folder = QFileInfo(link).absolutePath();
    const QString command = QStringLiteral("mkdir -p %1 && ln -sfn %2 %3")
                                .arg(shellQuote(folder), shellQuote(script), shellQuote(link));
    const QString appleScript = QStringLiteral("do shell script %1 with administrator privileges")
                                    .arg(appleScriptQuote(command));
    QProcess process;
    process.start(QStringLiteral("/usr/bin/osascript"), {QStringLiteral("-e"), appleScript});
    // The password dialog waits for the user.
    if (!process.waitForFinished(-1) || process.exitCode() != 0) {
        if (error) *error = QString::fromUtf8(process.readAllStandardError()).trimmed();
        return false;
    }
    return true;
}

}  // namespace cli

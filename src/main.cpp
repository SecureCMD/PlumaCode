// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include <QApplication>
#include <QLocale>
#include <QCommandLineParser>
#include <QDir>
#include <QFontDatabase>
#include <QFontInfo>
#include <QFile>
#include <QFileInfo>
#include <QMenu>
#include <QIcon>
#include <QSettings>
#include <QTimer>

#include <algorithm>
#include <cstdio>

#include <memory>
#include <thread>

#if defined(Q_OS_UNIX)
#include <sys/resource.h>
#endif

#ifdef Q_OS_MACOS
#include <CoreFoundation/CoreFoundation.h>
#endif

#include "app/CommandLine.h"
#include "app/Language.h"
#include "app/SettingsStore.h"
#include "app/FileOpenHandler.h"
#include "app/FinderIntegration.h"
#include "app/JumpList.h"
#include "app/RecoveryStore.h"
#include "app/SessionStore.h"
#include "app/SingleInstance.h"
#include "app/StartupBench.h"
#include "app/WindowManager.h"
#include "core/Settings.h"
#include "fs/Paths.h"
#include "remote/Connection.h"
#include "ui/DocumentTab.h"
#include "ui/MainWindow.h"
#include "ui/RemoteDialogs.h"

namespace {

bool hasArgument(int argc, char* argv[], const char* name) {
    for (int i = 1; i < argc; ++i) {
        if (qstrcmp(argv[i], name) == 0) return true;
    }
    return false;
}

// RM-05: a program started from the Dock or Finder may have only 256 files open at once (the
// fonts alone take about 70), and a folder of repositories runs many git commands at the same
// time, each with its pipes: "Too many open files". Up to what the system allows, as other
// editors do (the commands it starts inherit it).
void raiseOpenFileLimit() {
#if defined(Q_OS_UNIX)
    rlimit limit{};
    if (getrlimit(RLIMIT_NOFILE, &limit) != 0) return;
    constexpr rlim_t kWanted = 10240;  // macOS refuses more than OPEN_MAX
    const rlim_t wanted = limit.rlim_max == RLIM_INFINITY ? kWanted : std::min<rlim_t>(kWanted, limit.rlim_max);
    if (limit.rlim_cur != RLIM_INFINITY && limit.rlim_cur < wanted) {
        limit.rlim_cur = wanted;
        setrlimit(RLIMIT_NOFILE, &limit);
    }
#endif
}

}  // namespace

#ifdef Q_OS_MACOS
// F-10: Qt draws text with macOS's font smoothing, whose stem darkening makes letters look
// bolder than in VS Code or a browser. CoreGraphics leaves it out when the application's own
// "AppleFontSmoothing" preference is 0, read when it draws its first text: set before
// QApplication. With "fontSmoothing": true the preference goes, and the user's (or the
// system's) applies again.
static void applyFontSmoothing() {
    QFile file(SettingsStore::userPath());
    bool smoothing = plumacode::Settings::defaults().fontSmoothing;
    if (file.open(QIODevice::ReadOnly))
        if (const auto settings = plumacode::Settings::fromJsonc(file.readAll(), plumacode::Settings::defaults(), nullptr))
            smoothing = settings->fontSmoothing;
    const CFStringRef key = CFSTR("AppleFontSmoothing");
    if (smoothing) {
        CFPreferencesSetAppValue(key, nullptr, kCFPreferencesCurrentApplication);
    } else {
        const int zero = 0;
        const CFNumberRef value = CFNumberCreate(nullptr, kCFNumberIntType, &zero);
        CFPreferencesSetAppValue(key, value, kCFPreferencesCurrentApplication);
        CFRelease(value);
    }
}
#endif

int main(int argc, char* argv[]) {
    // Created before QApplication so its clock covers Qt's own initialization.
    // MAC-05: `plumacode file` (the terminal command) runs this first, without a window.
    if (hasArgument(argc, argv, "--cli")) return cli::run(argc, argv);
    // ssh runs this program to ask for a password or to confirm a host key (phase 7, R-03).
    if (const std::optional<int> askpass = plumacode::remote::askpassMain(argc, argv)) return *askpass;

    raiseOpenFileLimit();
    std::unique_ptr<StartupBench> bench;
    if (hasArgument(argc, argv, "--bench-startup")) bench = std::make_unique<StartupBench>();

#ifdef Q_OS_MACOS
    applyFontSmoothing();
#endif
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("PlumaCode"));
    QApplication::setOrganizationName(QStringLiteral("PlumaCode"));
    QApplication::setOrganizationDomain(QStringLiteral("plumacode.app"));
    QApplication::setApplicationVersion(QStringLiteral(PLUMACODE_VERSION));
#if !defined(Q_OS_MACOS) && !defined(Q_OS_WIN)
    // Wayland matches windows to plumacode.desktop (and its icon) by this name.
    QGuiApplication::setDesktopFileName(QStringLiteral("plumacode"));
    QIcon icon;
    icon.addFile(QStringLiteral(":/icons/64x64/apps/plumacode.png"));
    icon.addFile(QStringLiteral(":/icons/256x256/apps/plumacode.png"));
    QApplication::setWindowIcon(icon);
#endif
    if (bench) bench->mark("qapplication");
    // macOS hands files from Finder and the Dock over as events, from launch on.
    FileOpenHandler fileOpen;
    app.installEventFilter(&fileOpen);

    // The first font lookup populates Qt's font database (~40 ms on macOS). QFontDatabase is
    // thread-safe, so warm it up in the background while the main thread builds the window
    // and the native menu bar. The editor then finds its font already resolved.
    // std::thread + RAII join instead of std::jthread: older Apple libc++ (Xcode 15) lacks it.
    std::thread fontWarmup([] {
        QFontInfo(QFontDatabase::systemFont(QFontDatabase::FixedFont)).family();
    });
    struct JoinOnExit {
        std::thread& thread;
        ~JoinOnExit() {
            if (thread.joinable()) thread.join();
        }
    } joinFontWarmup{fontWarmup};

    // R-03: ssh's questions (passwords, new host keys) in PlumaCode's dialogs.
    plumacode::remote::Connection::setAskHandler(askSshQuestion);
    plumacode::remote::setGitAskHandler(askGitQuestion);  // GT-14

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("PlumaCode code editor"));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addOption({QStringLiteral("bench-startup"),
                      QStringLiteral("Print startup timings and memory usage, then exit.")});
    parser.addOption({QStringLiteral("screenshot"),
                      QStringLiteral("Save a picture of the window once it is shown, then exit (development)."),
                      QStringLiteral("png")});
    const QCommandLineOption newWindow({QStringLiteral("n"), QStringLiteral("new-window")},
                                       QStringLiteral("Open in a new window."));
    parser.addOption(newWindow);
    parser.addPositionalArgument(QStringLiteral("files"), QStringLiteral("Files or a folder to open."), QStringLiteral("[files...]"));
    parser.process(app);

    const bool clean = parser.isSet(QStringLiteral("bench-startup")) || parser.isSet(QStringLiteral("screenshot"));
    // MAC-05: one PlumaCode at a time. Started again (from a terminal, with files), it hands
    // them to the one that is running.
    if (!clean) {
        OpenRequest forward;
        forward.newWindow = parser.isSet(newWindow);
        for (const QString& path : parser.positionalArguments())
            forward.paths.append(plumacode::paths::isRemote(path) ? plumacode::paths::absolute(path)  // R-22
                                                                  : QDir::cleanPath(QDir::current().absoluteFilePath(path)));
        if (instance::send(forward, InstanceServer::defaultName(), 300) == instance::Result::Opened) return 0;
    }

    // NF-09: before the first window, whose texts are translated as it is built.
    language::install(language::choose(language::fromSettingsFile(SettingsStore::userPath()), QLocale::system().uiLanguages()));

    // Declared before the windows so that they outlive them: closing documents removes their
    // copies.
    RecoveryStore recovery(RecoveryStore::defaultRoot());
    SessionStore session(SessionStore::defaultRoot());
    WindowManager windows;
    app.installEventFilter(&windows);  // quitting from the Dock or when logging out
    if (!clean) windows.setSession(&session);
    MainWindow& window = *windows.newWindow();
    if (bench) bench->mark("window");

    // F-06, F-07, U-06: each window of the session where it was, with its folder; their tabs
    // come back after the first paint. Benchmarks and screenshots start clean.
    QList<SessionStore::Session> saved = clean ? QList<SessionStore::Session>() : session.loadAll();
    QList<MainWindow*> opened{&window};
    for (qsizetype i = 1; i < saved.size(); ++i) opened.append(windows.newWindow());
    for (qsizetype i = 0; i < saved.size(); ++i)
        if (!saved[i].geometry.isEmpty()) opened[i]->restoreWindowGeometry(saved[i].geometry);

    // Files and folders given on the command line go to the first window; the session's folder
    // opens unless one was given (before the window shows, so that the side bar does not pop
    // in afterwards).
    window.openFiles(parser.positionalArguments());
    for (qsizetype i = 0; i < saved.size(); ++i) opened[i]->restoreWorkspace(saved[i].workspace);
    fileOpen.setManager(&windows);
    if (bench) bench->mark("file_loaded");

    // Requests from the plumacode command and from PlumaCode started again.
    InstanceServer server([&fileOpen](const OpenRequest& request) { return fileOpen.openRequest(request); });
    if (!clean) server.listen();

    if (bench) bench->watchFirstPaint(window.editorViewport());
    for (qsizetype i = opened.size() - 1; i >= 0; --i) opened[i]->show();  // the first ends up in front
    window.raise();
    window.activateWindow();
    if (bench) bench->mark("shown");

    // WS-14: New Window and the recent folders outside the windows: the Dock menu on macOS, the
    // Jump List on Windows. Kept up to date with the recent folders, after the first paint.
#ifdef Q_OS_MACOS
    QMenu dockMenu;
    dockMenu.setAsDockMenu();
#endif
    auto updateSystemMenus = [&windows
#ifdef Q_OS_MACOS
                              , &dockMenu
#endif
    ] {
        QStringList folders;
        if (MainWindow* active = windows.activeWindow())
            for (const QString& path : active->recentFiles())
                if (!plumacode::paths::isRemote(path) && QFileInfo(path).isDir() && folders.size() < 10) folders.append(path);
        const QString newWindow = QCoreApplication::translate("main", "New Window");
#ifdef Q_OS_MACOS
        dockMenu.clear();
        dockMenu.addAction(newWindow, &windows, [&windows] {
            MainWindow* window = windows.newWindow();
            window->show();
            window->raise();
            window->activateWindow();
        });
        if (!folders.isEmpty()) dockMenu.addSeparator();
        for (const QString& folder : std::as_const(folders)) {
            dockMenu.addAction(QFileInfo(folder).fileName(), &windows, [&windows, folder] {
                MainWindow* window = windows.windowWithFolder(folder);
                if (!window) {
                    window = windows.newWindow();
                    window->openFolder(folder);
                }
                window->show();
                window->raise();
                window->activateWindow();
            });
        }
#else
        jumplist::update(folders, newWindow, QCoreApplication::translate("main", "Recent Folders"));
#endif
    };
    auto watchRecent = [&updateSystemMenus](MainWindow* window) {
        QObject::connect(window, &MainWindow::recentChanged, window, updateSystemMenus);
    };
    for (MainWindow* w : windows.windows()) watchRecent(w);
    QObject::connect(&windows, &WindowManager::windowAdded, &windows, watchRecent);

    // NF-05: after the first paint, back up unsaved work from now on and bring back what a
    // previous instance left when it ended unexpectedly.
    if (!clean) {
        QTimer::singleShot(0, &window, [&recovery, &windows, &saved, opened, &updateSystemMenus] {
            for (qsizetype i = 0; i < saved.size() && i < opened.size(); ++i)
                opened[i]->restoreSession(saved[i].tabs, saved[i].current);
            saved.clear();
            // WS-10: a window with nothing open starts with the list of what to open.
            for (MainWindow* w : windows.windows()) {
                const QList<DocumentTab*> docs = w->documents();
                if (w->folder().isEmpty() && docs.size() == 1 && docs.first()->isPristine()) w->showStartScreen();
            }
            updateSystemMenus();
            if (!recovery.open()) return;
            windows.setRecovery(&recovery);
            // WS-08: each document to the window of its folder (opened again if it is not).
            recovery.recoverInto([&windows](const QString& folder) -> MainWindow* {
                if (folder.isEmpty()) return windows.activeWindow();
                if (MainWindow* window = windows.windowWithFolder(folder)) return window;
                MainWindow* window = windows.newWindow();
                window->openFolder(folder);
                window->show();
                return window;
            });
        });
    }

#ifdef Q_OS_MACOS
    // MAC-02, MAC-03: macOS keeps the Finder extension off until the user turns it on. Offered
    // once, a moment after the first start, in the window (MAC-08: a dialog could stay behind
    // it), with the file types PlumaCode can open (SYS-01).
    if (!clean && !QSettings().value(QStringLiteral("finder/offered")).toBool()) {
        QTimer::singleShot(1500, &window, [&windows] {
            const finder::State state = finder::state();
            if (state == finder::State::Missing) return;
            QSettings().setValue(QStringLiteral("finder/offered"), true);
            if (state == finder::State::Enabled) return;
            if (MainWindow* active = windows.activeWindow()) active->offerSystemIntegration();
        });
    }
#endif

    if (parser.isSet(QStringLiteral("screenshot"))) {
        const QString out = parser.value(QStringLiteral("screenshot"));
        QTimer::singleShot(300, &window, [&window, out] {
            const bool ok = window.grab().save(out);
            std::fprintf(ok ? stdout : stderr, ok ? "Saved %s\n" : "Cannot save %s\n", qPrintable(out));
            QApplication::exit(ok ? 0 : 1);
        });
    }

    return QApplication::exec();
}

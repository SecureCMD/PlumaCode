// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include <QApplication>
#include <QCommandLineParser>
#include <QFontDatabase>
#include <QFontInfo>

#include <memory>
#include <thread>

#include "app/StartupBench.h"
#include "ui/MainWindow.h"

namespace {

bool hasArgument(int argc, char* argv[], const char* name) {
    for (int i = 1; i < argc; ++i) {
        if (qstrcmp(argv[i], name) == 0) return true;
    }
    return false;
}

}  // namespace

int main(int argc, char* argv[]) {
    // Created before QApplication so its clock covers Qt's own initialization.
    std::unique_ptr<StartupBench> bench;
    if (hasArgument(argc, argv, "--bench-startup")) bench = std::make_unique<StartupBench>();

    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("PlumaCode"));
    QApplication::setOrganizationName(QStringLiteral("PlumaCode"));
    QApplication::setOrganizationDomain(QStringLiteral("plumacode.app"));
    QApplication::setApplicationVersion(QStringLiteral(PLUMACODE_VERSION));
    if (bench) bench->mark("qapplication");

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

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("PlumaCode code editor"));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addOption({QStringLiteral("bench-startup"),
                      QStringLiteral("Print startup timings and memory usage, then exit.")});
    parser.addPositionalArgument(QStringLiteral("file"), QStringLiteral("File to open."));
    parser.process(app);

    MainWindow window;
    if (bench) bench->mark("window");

    const QStringList files = parser.positionalArguments();
    if (!files.isEmpty()) window.openFile(files.first());
    if (bench) bench->mark("file_loaded");

    if (bench) bench->watchFirstPaint(window.editorViewport());
    window.show();
    if (bench) bench->mark("shown");

    return QApplication::exec();
}

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include <QApplication>
#include <QCommandLineParser>
#include <QElapsedTimer>
#include <QEvent>
#include <QTimer>

#include <cstdio>

#if defined(Q_OS_UNIX)
#include <sys/resource.h>
#endif

#include "ui/MainWindow.h"

namespace {

// Peak resident set size in MiB, or -1 where not implemented.
double peakRssMiB() {
#if defined(Q_OS_MACOS)
    rusage usage{};
    getrusage(RUSAGE_SELF, &usage);
    return static_cast<double>(usage.ru_maxrss) / (1024.0 * 1024.0);  // bytes on macOS
#elif defined(Q_OS_UNIX)
    rusage usage{};
    getrusage(RUSAGE_SELF, &usage);
    return static_cast<double>(usage.ru_maxrss) / 1024.0;  // KiB on Linux
#else
    return -1.0;
#endif
}

// Reports the time from main() to the first paint of the editor, then quits.
class FirstPaintProbe : public QObject {
public:
    explicit FirstPaintProbe(const QElapsedTimer& clock, QObject* parent = nullptr)
        : QObject(parent), clock_(clock) {}

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (!reported_ && event->type() == QEvent::Paint) {
            reported_ = true;
            // Let the paint finish before reporting and quitting.
            QTimer::singleShot(0, qApp, [this] {
                std::printf("first_paint_ms=%lld peak_rss_mib=%.1f\n",
                            static_cast<long long>(clock_.elapsed()), peakRssMiB());
                std::fflush(stdout);
                QApplication::quit();
            });
        }
        return QObject::eventFilter(watched, event);
    }

private:
    const QElapsedTimer& clock_;
    bool reported_ = false;
};

}  // namespace

int main(int argc, char* argv[]) {
    QElapsedTimer clock;
    clock.start();

    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("PlumaCode"));
    QApplication::setOrganizationName(QStringLiteral("PlumaCode"));
    QApplication::setOrganizationDomain(QStringLiteral("plumacode.app"));
    QApplication::setApplicationVersion(QStringLiteral(PLUMACODE_VERSION));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("PlumaCode code editor"));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption benchStartup(
        QStringLiteral("bench-startup"),
        QStringLiteral("Print time to first paint and peak memory, then exit."));
    parser.addOption(benchStartup);
    parser.addPositionalArgument(QStringLiteral("file"), QStringLiteral("File to open."));
    parser.process(app);

    MainWindow window;
    const QStringList files = parser.positionalArguments();
    if (!files.isEmpty()) {
        window.openFile(files.first());
    }

    if (parser.isSet(benchStartup)) {
        window.editorViewport()->installEventFilter(new FirstPaintProbe(clock, &app));
    }

    window.show();
    return QApplication::exec();
}

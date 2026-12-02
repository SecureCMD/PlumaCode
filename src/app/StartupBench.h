// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QElapsedTimer>
#include <QList>
#include <QObject>

class QWidget;

// Startup benchmark (--bench-startup): records named milestones from main(), waits for the
// first paint of a widget, prints one line of key=value pairs and quits the application.
//
// Output fields:
//   exec_to_main_ms  time from process creation to main() (dynamic loading), where available
//   <mark>_ms        time from main() to each milestone
//   first_paint_ms   time from main() to the end of the first paint of the watched widget
//   footprint_mib    current physical footprint (macOS: phys_footprint, Linux: RSS)
//   peak_rss_mib     peak resident set size
class StartupBench : public QObject {
public:
    StartupBench();

    void mark(const char* name);
    void watchFirstPaint(QWidget* widget);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void report();

    QElapsedTimer clock_;
    QList<std::pair<const char*, qint64>> marks_;
    bool reported_ = false;
};

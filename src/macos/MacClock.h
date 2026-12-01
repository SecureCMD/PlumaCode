// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QDateTime>
#include <QString>

// MB-05: on macOS, the menu bar clock written as the system's own clock writes it: its options
// in System Settings → Control Centre → Clock (date, day of the week, 24-hour time, AM/PM,
// seconds), the system's language and region, and the time zone the system is in now.
namespace mac {

struct ClockOptions {
    bool date = true;       // "Show date": always or when space allows (macOS's default)
    bool dayOfWeek = true;  // "Show the day of the week"
    int hours24 = -1;       // "Use a 24-hour clock": 1 yes, 0 no, -1 as the region does
    bool amPm = true;       // "Show AM/PM", with a 12-hour clock
    bool seconds = false;   // "Display the time with seconds"
};

// The options of the system's clock, read again on every call.
ClockOptions clockOptions();
// The clock's text at `when`. `locale` ("es_ES") and `timeZone` ("Europe/Madrid") are the
// system's when empty.
QString clockText(const QDateTime& when, const ClockOptions& options, const QString& locale = {}, const QString& timeZone = {});

}  // namespace mac

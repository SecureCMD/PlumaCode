// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "macos/MacClock.h"

#import <Foundation/Foundation.h>

#include <QRegularExpression>

namespace mac {

namespace {

// A value of the system clock's preferences, or `fallback` when it has none.
int clockPreference(CFStringRef key, int fallback) {
    Boolean valid = false;
    const CFIndex value = CFPreferencesGetAppIntegerValue(key, CFSTR("com.apple.menuextra.clock"), &valid);
    return valid ? int(value) : fallback;
}

// The system's region and options with the system's first language, as the system's clock
// uses: the app's own locale has the language PlumaCode's interface is in.
NSLocale* systemLocale() {
    NSLocale* current = NSLocale.autoupdatingCurrentLocale;
    NSString* first = NSLocale.preferredLanguages.firstObject;
    if (!first) return current;
    NSMutableDictionary* parts = [[NSLocale componentsFromLocaleIdentifier:current.localeIdentifier] mutableCopy];
    NSDictionary* language = [NSLocale componentsFromLocaleIdentifier:first];
    parts[NSLocaleLanguageCode] = language[NSLocaleLanguageCode];
    if (language[NSLocaleScriptCode]) parts[NSLocaleScriptCode] = language[NSLocaleScriptCode];
    return [NSLocale localeWithLocaleIdentifier:[NSLocale localeIdentifierFromComponents:parts]];
}

}  // namespace

ClockOptions clockOptions() {
    CFPreferencesAppSynchronize(CFSTR("com.apple.menuextra.clock"));
    ClockOptions options;
    options.date = clockPreference(CFSTR("ShowDate"), 0) != 2;  // 0 when space allows, 1 always, 2 never
    options.dayOfWeek = clockPreference(CFSTR("ShowDayOfWeek"), 1) != 0;
    options.hours24 = clockPreference(CFSTR("Show24Hour"), -1);
    options.amPm = clockPreference(CFSTR("ShowAMPM"), 1) != 0;
    options.seconds = clockPreference(CFSTR("ShowSeconds"), 0) != 0;
    return options;
}

QString clockText(const QDateTime& when, const ClockOptions& options, const QString& locale, const QString& timeZone) {
    @autoreleasepool {
        NSLocale* nsLocale = locale.isEmpty() ? systemLocale() : [NSLocale localeWithLocaleIdentifier:locale.toNSString()];
        NSTimeZone* zone = nil;
        if (timeZone.isEmpty()) {
            // The zone the system is in now, also after travelling or changing it in Settings.
            [NSTimeZone resetSystemTimeZone];
            zone = NSTimeZone.systemTimeZone;
        } else {
            zone = [NSTimeZone timeZoneWithName:timeZone.toNSString()];
        }
        NSDate* date = when.toNSDate();
        // A template lists the fields and the locale puts them in its order ("mié 25 nov",
        // "Wed 25 Nov", "Wed Nov 25"). The date and the time go apart, joined by a space, as
        // the system's clock writes them (a template with both adds "at" or a comma).
        auto write = [&](const QString& fields, bool noAmPm) {
            NSString* pattern = [NSDateFormatter dateFormatFromTemplate:fields.toNSString() options:0 locale:nsLocale];
            QString format;  // without commas: "mar, 24 nov" is "mar 24 nov" in the menu bar
            bool quoted = false;
            for (QChar c : QString::fromNSString(pattern)) {
                if (c == u'\'') quoted = !quoted;
                if (quoted || c != u',') format += c;
            }
            if (noAmPm) {
                // Without the AM/PM mark and the space beside it (often a narrow one).
                static const QRegularExpression amPm(QStringLiteral("\\s*a+\\s*"));
                format.replace(amPm, QStringLiteral(" "));
            }
            NSDateFormatter* formatter = [[NSDateFormatter alloc] init];
            formatter.locale = nsLocale;
            formatter.timeZone = zone;
            formatter.dateFormat = format.simplified().toNSString();
            return QString::fromNSString([formatter stringFromDate:date]).simplified();
        };
        QString dateFields;
        if (options.dayOfWeek) dateFields += QStringLiteral("EEE");
        if (options.date) dateFields += QStringLiteral("dMMM");
        QString timeFields = options.hours24 == 1 ? QStringLiteral("HH") : options.hours24 == 0 ? QStringLiteral("ha") : QStringLiteral("j");
        timeFields += QStringLiteral("mm");
        if (options.seconds) timeFields += QStringLiteral("ss");
        const QString time = write(timeFields, !options.amPm);
        return dateFields.isEmpty() ? time : write(dateFields, false) + u' ' + time;
    }
}

}  // namespace mac

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/MenuBarExtras.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QMenuBar>
#include <QStyle>
#include <QStyleOptionMenuItem>
#include <QTimer>

#include <algorithm>

#ifdef Q_OS_MACOS
#include "macos/MacClock.h"
#endif
#ifdef Q_OS_UNIX
#include <ctime>
#endif

namespace {

// Whether `format` shows seconds: an unquoted "s".
bool showsSeconds(const QString& format) {
    bool quoted = false;
    for (QChar c : format) {
        if (c == u'\'') quoted = !quoted;
        else if (!quoted && c == u's') return true;
    }
    return false;
}

}  // namespace

MenuBarExtras::MenuBarExtras(QWidget* parent) : QWidget(parent) {
    layout_ = new QHBoxLayout(this);
    layout_->setContentsMargins(0, 0, 0, 0);
    layout_->setSpacing(0);
    timer_ = new QTimer(this);
    timer_->setSingleShot(true);
    timer_->setTimerType(Qt::PreciseTimer);
    connect(timer_, &QTimer::timeout, this, &MenuBarExtras::tick);
    hide();
}

QStringList MenuBarExtras::knownItems() {
    return {QStringLiteral("clock")};
}

void MenuBarExtras::setItems(const QStringList& items, const QString& clockFormat) {
    if (items == items_ && clockFormat == clockFormat_) return;
    items_ = items;
    clockFormat_ = clockFormat;
    const bool clock = items.contains(QLatin1String("clock"));
    if (clock && !clock_) {
        clock_ = new QLabel(this);
        clock_->setObjectName(QStringLiteral("menuBarClock"));
        clock_->setAccessibleName(tr("Clock"));
        clock_->setAlignment(Qt::AlignVCenter | Qt::AlignRight);
        clock_->setContentsMargins(8, 0, 8, 0);
        layout_->addWidget(clock_);
    } else if (!clock && clock_) {
        delete clock_;
        clock_ = nullptr;
    }
    if (clock_) {
        tick();
    } else {
        timer_->stop();
    }
    setVisible(!items_.isEmpty());
}

QString MenuBarExtras::clockText(const QDateTime& when, const QString& format, const QLocale& locale) {
    if (!format.isEmpty()) return locale.toString(when, format);
    // "lun 24 nov 14:05": the day and month short, the time as the system writes it.
    QString date = locale.toString(when.date(), QStringLiteral("ddd d MMM"));
    date.remove(u'.');  // "lun." and "nov." in Spanish
    return date + u' ' + locale.toString(when.time(), locale.timeFormat(QLocale::ShortFormat));
}

int MenuBarExtras::msUntilChange(const QDateTime& when, const QString& format) {
    const int ms = when.time().msec();
    if (showsSeconds(format)) return 1000 - ms;
    return (60 - when.time().second()) * 1000 - ms;
}

QSize MenuBarExtras::sizeHint() const {
    QSize size = QWidget::sizeHint();
    // Measured as the bar measures an item (asking the bar for an item's place would ask this
    // again).
    if (auto* bar = qobject_cast<QMenuBar*>(parentWidget())) {
        QStyleOptionMenuItem option;
        option.initFrom(bar);
        option.menuItemType = QStyleOptionMenuItem::Normal;
        option.text = QStringLiteral("M");
        const QSize text = bar->fontMetrics().size(Qt::TextShowMnemonic, option.text);
        size.setHeight(std::max(size.height(), bar->style()->sizeFromContents(QStyle::CT_MenuBarItem, &option, text, bar).height()));
    }
    return size;
}

void MenuBarExtras::tick() {
    if (!clock_) return;
#ifdef Q_OS_UNIX
    ::tzset();  // MB-05: the system's time zone now, if it changed
#endif
    const QDateTime now = QDateTime::currentDateTime();
    QString changes = clockFormat_;  // what decides whether it changes every second
#ifdef Q_OS_MACOS
    // MB-05: as the system's own clock, with its options.
    if (clockFormat_.isEmpty()) {
        const mac::ClockOptions options = mac::clockOptions();
        clock_->setText(mac::clockText(now, options));
        if (options.seconds) changes = QStringLiteral("ss");
    } else
#endif
        clock_->setText(clockText(now, clockFormat_));
    const QString full = QLocale::system().toString(now, QLocale::LongFormat);
    clock_->setToolTip(full);
    clock_->setAccessibleDescription(full);
    // Just after the change, so the minute shown is never late.
    timer_->start(msUntilChange(now, changes) + 15);
}

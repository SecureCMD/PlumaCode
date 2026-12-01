// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// MB-01: what the window shows at the right of its menu bar, as the "menuBarItems" setting
// lists it. For now a clock (MB-02), so the time stays where it always is in full screen too,
// where macOS hides its own menu bar.

#pragma once

#include <QDateTime>
#include <QLocale>
#include <QString>
#include <QStringList>
#include <QWidget>

class QHBoxLayout;
class QLabel;
class QTimer;

class MenuBarExtras : public QWidget {
    Q_OBJECT

public:
    explicit MenuBarExtras(QWidget* parent = nullptr);

    // The names the setting accepts.
    static QStringList knownItems();
    // `items` in order; `clockFormat` as QDateTime takes it, empty for the system's (MB-02).
    void setItems(const QStringList& items, const QString& clockFormat);
    QStringList items() const { return items_; }

    // The clock's text at `when`, and how long until it changes.
    static QString clockText(const QDateTime& when, const QString& format, const QLocale& locale = QLocale::system());
    static int msUntilChange(const QDateTime& when, const QString& format);
    QLabel* clock() const { return clock_; }  // tests
    // As tall as the menu bar's items, so the text lines up with theirs.
    QSize sizeHint() const override;

private:
    void tick();

    QHBoxLayout* layout_ = nullptr;
    QStringList items_;
    QLabel* clock_ = nullptr;
    QTimer* timer_ = nullptr;
    QString clockFormat_;
};

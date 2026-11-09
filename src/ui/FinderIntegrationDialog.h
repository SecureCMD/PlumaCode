// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#pragma once

#include <QDialog>

#include <functional>

#include "app/FinderIntegration.h"

class QLabel;
class QPushButton;

// "Finder Integration…" (MAC-02, MAC-03): says whether the Finder extension is on, turns it on
// and explains how to add its toolbar button. Shown once on the first start on macOS.
class FinderIntegrationDialog : public QDialog {
    Q_OBJECT

public:
    using StateFn = std::function<finder::State()>;
    using EnableFn = std::function<bool(QString*)>;

    explicit FinderIntegrationDialog(QWidget* parent = nullptr, StateFn state = finder::state,
                                     EnableFn enable = finder::enable);

    QString status() const;
    QPushButton* turnOnButton() const { return turnOn_; }
    QPushButton* settingsButton() const { return settings_; }

    void refresh();

private:
    StateFn state_;
    EnableFn enable_;
    QLabel* status_ = nullptr;
    QPushButton* turnOn_ = nullptr;
    QPushButton* settings_ = nullptr;
};

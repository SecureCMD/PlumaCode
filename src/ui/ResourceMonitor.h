// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// RM-02: View → Resource Monitor: what PlumaCode uses (CPU, memory, disk, open files) and the
// processes it runs (git, ssh), the last five minutes, a sample a second while it is shown.

#pragma once

#include <QWidget>

#include <functional>

class QCheckBox;
class QLabel;
class QTreeWidget;

namespace plumacode {

// A chart of one or two series over the sampler's history.
class UsageChart : public QWidget {
    Q_OBJECT

public:
    using Value = std::function<double(int index)>;  // the value of the history's point `index`
    struct Series {
        QString name;
        Value value;
    };
    UsageChart(const QString& title, QList<Series> series, std::function<QString(double)> format, QWidget* parent = nullptr);
    // The smallest top of the scale (100 for a percentage).
    void setMinimumTop(double top) { minimumTop_ = top; }
    // The scale's top is a round number of these (1024 * 1024: of MB).
    void setScaleUnit(double unit) { unit_ = unit; }
    QSize sizeHint() const override { return {420, 120}; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QString title_;
    QList<Series> series_;
    std::function<QString(double)> format_;
    double minimumTop_ = 1;
    double unit_ = 1;
};

class ResourceMonitor : public QWidget {
    Q_OBJECT

public:
    // The one window, made on first use (it belongs to no main window).
    static ResourceMonitor* instance();
    static void showMonitor();

    // RM-03: the "Show in the status bar" box, and what it does (the main window writes the
    // setting).
    void setStatusBarShown(bool shown);
    void setStatusBarToggler(std::function<void(bool)> toggle) { toggle_ = std::move(toggle); }

    // Tests.
    QString summaryText() const;
    QTreeWidget* processes() const { return processes_; }

    static QString formatBytes(double bytes);

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    explicit ResourceMonitor(QWidget* parent = nullptr);
    void refresh();

    QLabel* cpu_ = nullptr;
    QLabel* memory_ = nullptr;
    QLabel* disk_ = nullptr;
    QLabel* other_ = nullptr;
    QList<UsageChart*> charts_;
    QTreeWidget* processes_ = nullptr;
    QCheckBox* statusBar_ = nullptr;
    std::function<void(bool)> toggle_;
    bool sampling_ = false;
};

}  // namespace plumacode

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// SYS-01: File → System Integration… (on macOS in the application menu), a panel in the window:
// the file types PlumaCode opens by default, ticked and unticked in a list by group, and on
// macOS the Finder extension (MAC-02, MAC-03).

#pragma once

#include <QHash>
#include <QWidget>

class FinderIntegrationView;
class QLabel;
class QTreeWidget;
class QTreeWidgetItem;

class SystemIntegrationPanel : public QWidget {
    Q_OBJECT

public:
    explicit SystemIntegrationPanel(QWidget* parent = nullptr);

    // Reads again what the system has (it may have changed outside PlumaCode).
    void refresh();

    QTreeWidget* types() const { return types_; }
    // The item of an extension ("md"), for tests.
    QTreeWidgetItem* item(const QString& extension) const;
    // What went wrong last, or what the system says (empty when all is well).
    QString message() const;
    FinderIntegrationView* finder() const { return finder_; }

private:
    void changed(QTreeWidgetItem* item);
    void apply(const QStringList& extensions, bool on);

    FinderIntegrationView* finder_ = nullptr;
    QLabel* unavailable_ = nullptr;
    QTreeWidget* types_ = nullptr;
    QLabel* message_ = nullptr;
    QHash<QString, QTreeWidgetItem*> items_;
    bool updating_ = false;
};

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// K-06: a line of keys at the bottom of the window, as in Norton Commander: each key and what
// it does where the focus is ("F2 Save", "F6 Zone"…). Clicking one does it too.

#pragma once

#include <QList>
#include <QPointer>
#include <QString>
#include <QWidget>

class QAction;
class QHBoxLayout;

class FunctionKeyBar : public QWidget {
    Q_OBJECT

public:
    struct Key {
        QString key;    // as shown: "F2", "Enter"
        QString label;  // what it does: "Save"
        QPointer<QAction> action;  // what a click runs; none: the key only tells
    };

    explicit FunctionKeyBar(QWidget* parent = nullptr);

    void setKeys(const QList<Key>& keys);
    const QList<Key>& keys() const { return keys_; }
    // The button of each key, in order (tests).
    QList<QWidget*> buttons() const { return buttons_; }

private:
    QHBoxLayout* layout_ = nullptr;
    QList<Key> keys_;
    QList<QWidget*> buttons_;
};

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// HX-11: the data inspector, at the right of the hex view: the bytes at the caret (or at the
// start of the selection) as integers of 8 to 64 bits with and without sign, floats, a UTF-8
// character, Unix dates and bits, in little or big endian. A value typed over one of them (double-click, or Enter) writes its
// bytes there, as one step to undo.

#pragma once

#include <QWidget>

#include "core/HexTools.h"

class HexView;
class QCheckBox;
class QLabel;
class QTreeWidget;
class QTreeWidgetItem;

class HexInspector : public QWidget {
    Q_OBJECT

public:
    explicit HexInspector(HexView* view, QWidget* parent = nullptr);

    // Where the values are read: the caret, or the selection's start.
    qint64 offset() const;
    bool bigEndian() const;
    void setBigEndian(bool big);
    // The value as shown ("" when the bytes at the caret are not one).
    QString valueText(plumacode::hextools::Value value) const;
    // Writes `text` as `value` at offset(); false (and says why) when it is not one.
    bool setValue(plumacode::hextools::Value value, const QString& text);

    QTreeWidget* table() const { return table_; }
    QLabel* message() const { return message_; }

    static QString valueName(plumacode::hextools::Value value);

public slots:
    void refresh();

protected:
    void changeEvent(QEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    void fitWidth();
    QTreeWidgetItem* item(plumacode::hextools::Value value) const;

    HexView* view_ = nullptr;
    QCheckBox* bigEndian_ = nullptr;
    QTreeWidget* table_ = nullptr;
    QLabel* message_ = nullptr;
    bool updating_ = false;
};

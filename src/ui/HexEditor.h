// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD
//
// HX-07, HX-08: the hex view with its bar below, which finds bytes (as hex digits or as text)
// and goes to an offset (hexadecimal with 0x, decimal, or +/- from the caret).

#pragma once

#include <QWidget>

class HexView;
class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;

class HexEditor : public QWidget {
    Q_OBJECT

public:
    explicit HexEditor(QWidget* parent = nullptr);

    HexView* view() const { return view_; }

    // Find (HX-07): the bar with the selected bytes, if any, as the pattern.
    void openFind();
    // Finds the bar's pattern again; false when there is none or nothing matches.
    bool findNext(bool forward = true);
    // HX-08.
    void openGoTo();
    void closeBar();
    bool isBarOpen() const;

    // "0x1F", "1f h", "31", "+16", "-0x10": the offset, from `caret` for + and -.
    static std::optional<qint64> parseOffset(const QString& text, qint64 caret);
    // The pattern of the find field: hex digits, or the text's UTF-8 bytes.
    std::optional<QByteArray> pattern() const;

    QLineEdit* findField() const { return findField_; }
    QLineEdit* goToField() const { return goToField_; }
    QCheckBox* hexBox() const { return hex_; }
    QLabel* message() const { return message_; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void goTo();

    HexView* view_ = nullptr;
    QWidget* findBar_ = nullptr;
    QWidget* goToBar_ = nullptr;
    QLineEdit* findField_ = nullptr;
    QLineEdit* goToField_ = nullptr;
    QCheckBox* hex_ = nullptr;
    QCheckBox* matchCase_ = nullptr;
    QLabel* message_ = nullptr;
};

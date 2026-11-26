// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD
//
// HX-07, HX-08: the hex view with its bar below, which finds bytes (as hex digits or as text)
// and goes to an offset (hexadecimal with 0x, decimal, or +/- from the caret).
// HX-11: the data inspector at its right. HX-13..HX-15: the tools on the selected bytes:
// checksums, fill, insert, XOR/AND/OR/add/subtract, reverse and swap, copy as code.

#pragma once

#include <QDialog>
#include <QPointer>
#include <QWidget>

#include "core/HexTools.h"

class HexInspector;
class HexView;
class QComboBox;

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

    // HX-11.
    HexInspector* inspector() const { return inspector_; }
    void setInspectorVisible(bool visible);
    bool isInspectorVisible() const;

    // HX-14: the bar that asks for the pattern (and, to insert, how many bytes).
    enum class BytesTool { Fill, Insert, Xor, And, Or, Add, Subtract };
    void openBytesBar(BytesTool tool);
    // Apply what the bar says; false (and the bar says why) when it cannot.
    bool applyBytesBar();
    // The tools themselves, on the selection (insert: at the caret). False, with a message,
    // when there is no selection or nothing to do.
    bool fillSelection(const QByteArray& pattern);
    bool insertBytes(qint64 count, const QByteArray& pattern);
    bool applyOperation(plumacode::hextools::Operation operation, const QByteArray& operand);
    bool reverseSelection();
    bool swapSelection(int width);
    // HX-15: the selection to the clipboard as code.
    bool copyAs(plumacode::hextools::CodeFormat format);
    // HX-13: the checksums of the selection, else of the whole file, in a window; with a
    // progress dialog for large ranges. Nullopt when cancelled.
    std::optional<std::vector<QString>> checksums(qint64 start, qint64 end);
    void showChecksums();
    QDialog* checksumsDialog() const { return checksumsDialog_; }

    // "0x1F", "1f h", "31", "+16", "-0x10": the offset, from `caret` for + and -.
    static std::optional<qint64> parseOffset(const QString& text, qint64 caret);
    // The pattern of the find field: hex digits, or the text's UTF-8 bytes.
    std::optional<QByteArray> pattern() const;

    QLineEdit* findField() const { return findField_; }
    QLineEdit* goToField() const { return goToField_; }
    QCheckBox* hexBox() const { return hex_; }
    QLabel* message() const { return message_; }
    QComboBox* bytesToolBox() const { return bytesTool_; }
    QLineEdit* bytesPatternField() const { return bytesPattern_; }
    QLineEdit* bytesCountField() const { return bytesCount_; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void goTo();
    void say(const QString& text);
    // The selection, or a message saying to select bytes first.
    std::optional<std::pair<qint64, qint64>> selectedRange();

    HexView* view_ = nullptr;
    QWidget* findBar_ = nullptr;
    QWidget* goToBar_ = nullptr;
    QLineEdit* findField_ = nullptr;
    QLineEdit* goToField_ = nullptr;
    QCheckBox* hex_ = nullptr;
    QCheckBox* matchCase_ = nullptr;
    QLabel* message_ = nullptr;
    HexInspector* inspector_ = nullptr;
    QWidget* bytesBar_ = nullptr;
    QComboBox* bytesTool_ = nullptr;
    QLabel* bytesCountLabel_ = nullptr;
    QLineEdit* bytesCount_ = nullptr;
    QLineEdit* bytesPattern_ = nullptr;
    QPointer<QDialog> checksumsDialog_;
};

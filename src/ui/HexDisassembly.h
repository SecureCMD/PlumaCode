// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// HX-24: the Disassembly tab of the hex editor's side panel: the bytes from an offset (the caret,
// the selection, or an executable's entry point) as instructions of the architecture chosen, or
// the one the executable says. Choosing an instruction selects its bytes; Go to Target follows a
// jump or a call. Addresses are those of the executable's segments, else offset plus the base
// address.

#pragma once

#include <QWidget>

#include <optional>

#include "core/HexDisasm.h"

class HexView;
class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QTreeWidget;

class HexDisassembly : public QWidget {
    Q_OBJECT

public:
    explicit HexDisassembly(HexView* view, QWidget* parent = nullptr);

    // Disassembles from `offset` (and reads the executable again, if the bytes changed).
    void disassembleFrom(qint64 offset);
    // From the executable's entry point; false when the bytes are not one that says it.
    bool fromEntryPoint();
    // Follows the jump or call chosen; false when it has no target in the file.
    bool goToTarget();

    void setArch(std::optional<plumacode::disasm::Arch> arch);  // nullopt: the executable's
    std::optional<plumacode::disasm::Arch> arch() const;
    const std::vector<plumacode::disasm::Instruction>& instructions() const { return instructions_; }
    QTreeWidget* list() const { return list_; }
    QLabel* message() const { return message_; }
    std::optional<plumacode::disasm::Executable> executable() const { return executable_; }

private:
    void refresh();
    void readExecutable();
    quint64 addressOf(qint64 offset) const;
    std::optional<qint64> offsetOf(quint64 address) const;

    HexView* view_ = nullptr;
    QComboBox* archBox_ = nullptr;
    QCheckBox* att_ = nullptr;
    QPushButton* entry_ = nullptr;
    QPushButton* target_ = nullptr;
    QTreeWidget* list_ = nullptr;
    QLabel* message_ = nullptr;
    qint64 start_ = 0;
    std::vector<plumacode::disasm::Instruction> instructions_;
    std::optional<plumacode::disasm::Executable> executable_;
    quint64 executableVersion_ = ~quint64(0);
};

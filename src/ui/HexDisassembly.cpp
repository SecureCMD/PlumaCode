// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/HexDisassembly.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "core/ByteBuffer.h"
#include "ui/HexView.h"

using namespace plumacode;

namespace {

constexpr int kMaxInstructions = 2000;
constexpr qint64 kMaxBytes = 32 << 10;

}  // namespace

HexDisassembly::HexDisassembly(HexView* view, QWidget* parent) : QWidget(parent), view_(view) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 4, 4, 4);
    auto* row = new QHBoxLayout;
    archBox_ = new QComboBox(this);
    archBox_->setObjectName(QStringLiteral("hexDisasmArch"));
    archBox_->setAccessibleName(tr("Architecture"));
    archBox_->addItem(tr("The executable's"), -1);
    for (const disasm::Arch a : disasm::allArchs()) archBox_->addItem(disasm::archName(a), int(a));
    row->addWidget(archBox_, 1);
    att_ = new QCheckBox(tr("AT&&T"), this);
    att_->setToolTip(tr("x86 in AT&&T syntax instead of Intel's."));
    row->addWidget(att_);
    layout->addLayout(row);
    auto* buttons = new QHBoxLayout;
    auto* fromCaret = new QPushButton(tr("From the Caret"), this);
    entry_ = new QPushButton(tr("Entry Point"), this);
    target_ = new QPushButton(tr("Go to Target"), this);
    target_->setEnabled(false);
    buttons->addWidget(fromCaret);
    buttons->addWidget(entry_);
    buttons->addWidget(target_);
    buttons->addStretch(1);
    layout->addLayout(buttons);
    list_ = new QTreeWidget(this);
    list_->setObjectName(QStringLiteral("hexDisasmList"));
    list_->setAccessibleName(tr("Disassembly"));
    list_->setRootIsDecorated(false);
    list_->setUniformRowHeights(true);
    list_->setHeaderLabels({tr("Address"), tr("Bytes"), tr("Instruction")});
    list_->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    list_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    list_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    layout->addWidget(list_, 1);
    message_ = new QLabel(this);
    message_->setWordWrap(true);
    layout->addWidget(message_);

    connect(archBox_, &QComboBox::currentIndexChanged, this, &HexDisassembly::refresh);
    connect(att_, &QCheckBox::toggled, this, &HexDisassembly::refresh);
    connect(fromCaret, &QPushButton::clicked, this, [this] {
        const auto [s, e] = view_->selection();
        disassembleFrom(e > s ? s : view_->caret());
    });
    connect(entry_, &QPushButton::clicked, this, &HexDisassembly::fromEntryPoint);
    connect(target_, &QPushButton::clicked, this, &HexDisassembly::goToTarget);
    connect(list_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item) {
        const int i = item ? item->data(0, Qt::UserRole).toInt() : -1;
        target_->setEnabled(i >= 0 && size_t(i) < instructions_.size() && instructions_[size_t(i)].target);
        if (i < 0 || size_t(i) >= instructions_.size()) return;
        const disasm::Instruction& ins = instructions_[size_t(i)];
        view_->select(ins.offset, ins.offset + ins.size);
    });
    connect(list_, &QTreeWidget::itemActivated, this, [this] { goToTarget(); });
    // Other bytes altogether: the executable is read again.
    connect(view_, &HexView::bufferReset, this, [this] {
        executableVersion_ = ~quint64(0);
        start_ = 0;
    });
}

void HexDisassembly::readExecutable() {
    if (executableVersion_ == view_->buffer().version()) return;
    executableVersion_ = view_->buffer().version();
    executable_ = view_->buffer().isComplete() ? disasm::readExecutable(view_->buffer()) : std::nullopt;
    entry_->setEnabled(executable_ && executable_->entryOffset);
}

void HexDisassembly::setArch(std::optional<disasm::Arch> arch) {
    archBox_->setCurrentIndex(archBox_->findData(arch ? int(*arch) : -1));
}

std::optional<disasm::Arch> HexDisassembly::arch() const {
    const int a = archBox_->currentData().toInt();
    if (a >= 0) return disasm::Arch(a);
    return executable_ ? executable_->arch : std::nullopt;
}

quint64 HexDisassembly::addressOf(qint64 offset) const {
    if (executable_)
        if (const auto a = executable_->addressOf(offset)) return *a;
    return view_->baseAddress() + quint64(offset);
}

std::optional<qint64> HexDisassembly::offsetOf(quint64 address) const {
    if (executable_)
        if (const auto o = executable_->offsetOf(address)) return *o;
    const quint64 base = view_->baseAddress();
    if (address < base || address - base >= quint64(view_->buffer().size())) return std::nullopt;
    return qint64(address - base);
}

void HexDisassembly::disassembleFrom(qint64 offset) {
    start_ = std::clamp<qint64>(offset, 0, view_->buffer().size());
    refresh();
}

bool HexDisassembly::fromEntryPoint() {
    readExecutable();
    if (!executable_ || !executable_->entryOffset) {
        message_->setText(tr("These bytes are not an ELF, PE or Mach-O executable with an entry point."));
        return false;
    }
    disassembleFrom(*executable_->entryOffset);
    return true;
}

bool HexDisassembly::goToTarget() {
    QTreeWidgetItem* item = list_->currentItem();
    const int i = item ? item->data(0, Qt::UserRole).toInt() : -1;
    if (i < 0 || size_t(i) >= instructions_.size() || !instructions_[size_t(i)].target) return false;
    const quint64 target = *instructions_[size_t(i)].target;
    const std::optional<qint64> offset = offsetOf(target);
    if (!offset) {
        message_->setText(tr("0x%1 is not in this file.").arg(QString::number(target, 16).toUpper()));
        return false;
    }
    view_->jumpTo(*offset);
    disassembleFrom(*offset);
    return true;
}

void HexDisassembly::refresh() {
    readExecutable();
    list_->clear();
    instructions_.clear();
    const std::optional<disasm::Arch> a = arch();
    att_->setEnabled(a == disasm::Arch::X86_16 || a == disasm::Arch::X86_32 || a == disasm::Arch::X86_64);
    if (!a) {
        message_->setText(tr("Choose the architecture: these bytes do not say it."));
        return;
    }
    if (!view_->buffer().isComplete() && !view_->buffer().isAvailable(start_)) {
        message_->setText(tr("Not read from the server yet."));
        return;
    }
    const QByteArray bytes = view_->buffer().read(start_, kMaxBytes);
    instructions_ = disasm::disassemble(*a, bytes, start_, addressOf(start_), kMaxInstructions, att_->isChecked());
    QList<QTreeWidgetItem*> items;
    const int digits = int(QString::number(addressOf(start_) + quint64(bytes.size()), 16).size());
    for (size_t i = 0; i < instructions_.size(); ++i) {
        const disasm::Instruction& ins = instructions_[i];
        const QString address = QStringLiteral("%1").arg(ins.address, std::max(8, digits), 16, QLatin1Char('0')).toUpper();
        QString text = ins.mnemonic + (ins.operands.isEmpty() ? QString() : QLatin1Char(' ') + ins.operands);
        auto* item = new QTreeWidgetItem({address, HexView::hexText(bytes.mid(ins.offset - start_, ins.size)), text});
        item->setData(0, Qt::UserRole, int(i));
        if (ins.data) item->setForeground(2, palette().color(QPalette::PlaceholderText));
        if (ins.branch) {
            QFont f = list_->font();
            f.setBold(true);
            item->setFont(2, f);
        }
        items.append(item);
    }
    list_->addTopLevelItems(items);
    message_->setText(tr("%1: %2 instructions from 0x%3.")
                          .arg(disasm::archName(*a))
                          .arg(instructions_.size())
                          .arg(QString::number(addressOf(start_), 16).toUpper()) +
                      (executable_ ? QLatin1Char(' ') + tr("Addresses as the %1 file loads them.").arg(executable_->format) : QString()));
}

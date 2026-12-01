// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/HexInspector.h"

#include <QCheckBox>
#include <QEvent>
#include <QHeaderView>
#include <QLabel>
#include <QScrollBar>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "ui/HexView.h"

using plumacode::hextools::Value;
namespace hextools = plumacode::hextools;

HexInspector::HexInspector(HexView* view, QWidget* parent) : QWidget(parent), view_(view) {
    setObjectName(QStringLiteral("hexInspector"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 4, 6, 4);
    bigEndian_ = new QCheckBox(tr("&Big Endian"), this);
    bigEndian_->setToolTip(tr("The most significant byte first (else the least, as on x86 and ARM)"));
    layout->addWidget(bigEndian_);

    table_ = new QTreeWidget(this);
    table_->setAccessibleName(tr("Data Inspector"));
    table_->setColumnCount(2);
    table_->setHeaderLabels({tr("Type"), tr("Value")});
    table_->setRootIsDecorated(false);
    table_->setUniformRowHeights(true);
    table_->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed | QAbstractItemView::AnyKeyPressed);
    table_->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    table_->header()->setStretchLastSection(true);
    for (const Value value : hextools::allValues()) {
        auto* row = new QTreeWidgetItem(table_, {valueName(value), QString()});
        row->setData(0, Qt::UserRole, int(value));
    }
    layout->addWidget(table_, 1);

    message_ = new QLabel(this);
    message_->setWordWrap(true);
    message_->hide();
    layout->addWidget(message_);

    connect(bigEndian_, &QCheckBox::toggled, this, &HexInspector::refresh);
    connect(view_, &HexView::caretMoved, this, &HexInspector::refresh);
    connect(view_, &HexView::contentChanged, this, &HexInspector::refresh);
    connect(view_, &HexView::bytesReceived, this, &HexInspector::refresh);  // HX-21
    connect(table_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* row, int column) {
        if (updating_ || column != 1) return;
        setValue(Value(row->data(0, Qt::UserRole).toInt()), row->text(1));
    });
    refresh();
}

void HexInspector::fitWidth() {
    // Wide enough for the longest name and the longest value (a double, a date), in the font
    // the table has now (a theme's style sheet changes it).
    const QFontMetrics metrics = table_->fontMetrics();
    int names = metrics.horizontalAdvance(table_->headerItem()->text(0));
    for (const Value value : hextools::allValues()) names = std::max(names, metrics.horizontalAdvance(valueName(value)));
    const int values = metrics.horizontalAdvance(QStringLiteral("-1.7976931348623157e+308"));
    const QMargins margins = contentsMargins() + layout()->contentsMargins();
    setMinimumWidth(names + values + 6 * metrics.averageCharWidth() + margins.left() + margins.right() +
                    table_->frameWidth() * 2 + table_->verticalScrollBar()->sizeHint().width());
}

void HexInspector::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange) fitWidth();
}

void HexInspector::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    fitWidth();
}

QString HexInspector::valueName(Value value) {
    switch (value) {
    case Value::Binary: return tr("Binary");
    case Value::Int8: return QStringLiteral("int8");
    case Value::UInt8: return QStringLiteral("uint8");
    case Value::Int16: return QStringLiteral("int16");
    case Value::UInt16: return QStringLiteral("uint16");
    case Value::Int32: return QStringLiteral("int32");
    case Value::UInt32: return QStringLiteral("uint32");
    case Value::Int64: return QStringLiteral("int64");
    case Value::UInt64: return QStringLiteral("uint64");
    case Value::Float32: return QStringLiteral("float");
    case Value::Float64: return QStringLiteral("double");
    case Value::Utf8: return tr("UTF-8 character");
    case Value::UnixTime32: return tr("Unix time (32-bit)");
    case Value::UnixTime64: return tr("Unix time (64-bit)");
    }
    return {};
}

qint64 HexInspector::offset() const {
    return view_->hasSelection() ? view_->selection().first : view_->caret();
}

bool HexInspector::bigEndian() const {
    return bigEndian_->isChecked();
}

void HexInspector::setBigEndian(bool big) {
    bigEndian_->setChecked(big);
}

QTreeWidgetItem* HexInspector::item(Value value) const {
    for (int i = 0; i < table_->topLevelItemCount(); ++i)
        if (table_->topLevelItem(i)->data(0, Qt::UserRole).toInt() == int(value)) return table_->topLevelItem(i);
    return nullptr;
}

QString HexInspector::valueText(Value value) const {
    const QTreeWidgetItem* row = item(value);
    return row ? row->text(1) : QString();
}

void HexInspector::refresh() {
    const QByteArray bytes = view_->buffer().read(offset(), 8);
    const bool big = bigEndian();
    const bool editable = !view_->isReadOnly();
    updating_ = true;
    for (int i = 0; i < table_->topLevelItemCount(); ++i) {
        QTreeWidgetItem* row = table_->topLevelItem(i);
        const auto value = Value(row->data(0, Qt::UserRole).toInt());
        // HX-21: nothing for bytes still on their way from the server.
        const bool here = view_->buffer().isAvailable(offset(), hextools::valueSize(value));
        const std::optional<QString> text = here ? hextools::formatValue(value, bytes, big) : std::nullopt;
        row->setText(1, text.value_or(QString()));
        row->setForeground(1, text ? palette().text() : palette().placeholderText());
        Qt::ItemFlags flags = Qt::ItemIsEnabled | Qt::ItemIsSelectable;
        if (editable) flags |= Qt::ItemIsEditable;
        row->setFlags(flags);
    }
    updating_ = false;
}

bool HexInspector::setValue(Value value, const QString& text) {
    const std::optional<QByteArray> bytes = hextools::parseValue(value, text, bigEndian());
    if (!bytes) {
        message_->setText(tr("Not a %1 value.").arg(valueName(value)));
        message_->show();
        refresh();
        return false;
    }
    message_->hide();
    const qint64 at = offset();
    const qint64 remove = hextools::valueLength(value, view_->buffer().read(at, 8));
    if (!view_->replaceRange(at, remove, *bytes, false)) {
        refresh();
        return false;
    }
    return true;
}

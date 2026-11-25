// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "ui/HexEditor.h"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include "ui/HexView.h"

HexEditor::HexEditor(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    view_ = new HexView(this);
    layout->addWidget(view_);
    setFocusProxy(view_);

    message_ = new QLabel(this);
    message_->hide();

    // Find.
    findBar_ = new QWidget(this);
    findBar_->setObjectName(QStringLiteral("hexFindBar"));
    auto* find = new QHBoxLayout(findBar_);
    find->setContentsMargins(6, 4, 6, 4);
    findField_ = new QLineEdit(findBar_);
    findField_->setAccessibleName(tr("Find"));
    findField_->setPlaceholderText(tr("Find bytes"));
    hex_ = new QCheckBox(tr("He&x"), findBar_);
    hex_->setToolTip(tr("Hex digits (4D 5A) rather than text"));
    matchCase_ = new QCheckBox(tr("Match &Case"), findBar_);
    auto* previous = new QPushButton(tr("&Previous"), findBar_);
    auto* next = new QPushButton(tr("&Next"), findBar_);
    find->addWidget(findField_, 1);
    find->addWidget(hex_);
    find->addWidget(matchCase_);
    find->addWidget(previous);
    find->addWidget(next);
    layout->addWidget(findBar_);
    findBar_->hide();
    connect(next, &QPushButton::clicked, this, [this] { findNext(true); });
    connect(previous, &QPushButton::clicked, this, [this] { findNext(false); });
    connect(hex_, &QCheckBox::toggled, this, [this](bool hex) { matchCase_->setEnabled(!hex); });
    connect(findField_, &QLineEdit::textEdited, this, [this] { message_->hide(); });
    findField_->installEventFilter(this);

    // Go to offset.
    goToBar_ = new QWidget(this);
    goToBar_->setObjectName(QStringLiteral("hexGoToBar"));
    auto* go = new QHBoxLayout(goToBar_);
    go->setContentsMargins(6, 4, 6, 4);
    goToField_ = new QLineEdit(goToBar_);
    goToField_->setAccessibleName(tr("Go to offset"));
    go->addWidget(new QLabel(tr("Offset:"), goToBar_));
    go->addWidget(goToField_, 1);
    layout->addWidget(goToBar_);
    goToBar_->hide();
    goToField_->installEventFilter(this);
    connect(goToField_, &QLineEdit::returnPressed, this, &HexEditor::goTo);

    layout->addWidget(message_);
}

bool HexEditor::isBarOpen() const {
    return !findBar_->isHidden() || !goToBar_->isHidden();
}

void HexEditor::closeBar() {
    const bool had = isBarOpen();
    findBar_->hide();
    goToBar_->hide();
    message_->hide();
    if (had) view_->setFocus();
}

void HexEditor::openFind() {
    goToBar_->hide();
    message_->hide();
    // The selection, if short, as the pattern: in the form of the column it is in.
    const auto [start, end] = view_->selection();
    if (end > start && end - start <= 256) {
        const QByteArray bytes = view_->buffer().read(start, end - start);
        const bool hex = view_->pane() == HexView::Pane::Hex;
        hex_->setChecked(hex);
        findField_->setText(hex ? HexView::hexText(bytes) : QString::fromUtf8(bytes));
    } else if (findField_->text().isEmpty()) {
        hex_->setChecked(view_->pane() == HexView::Pane::Hex);
    }
    findBar_->show();
    findField_->setFocus();
    findField_->selectAll();
}

std::optional<QByteArray> HexEditor::pattern() const {
    const QString text = findField_->text();
    if (text.isEmpty()) return std::nullopt;
    if (hex_->isChecked()) return HexView::parseHex(text);
    return text.toUtf8();
}

bool HexEditor::findNext(bool forward) {
    const std::optional<QByteArray> bytes = pattern();
    if (!bytes) {
        if (!findField_->text().isEmpty()) {
            message_->setText(tr("Write whole bytes as pairs of hex digits: 4D 5A 90."));
            message_->show();
        }
        return false;
    }
    const bool found = view_->find(*bytes, forward, !hex_->isChecked() && !matchCase_->isChecked());
    message_->setText(found ? QString() : tr("Not found"));
    message_->setVisible(!found);
    return found;
}

void HexEditor::openGoTo() {
    findBar_->hide();
    message_->hide();
    goToField_->setPlaceholderText(
        tr("0 – 0x%1: 0x1F or 1Fh in hex, 31 in decimal, +16 or -16 from here").arg(QString::number(std::max<qint64>(0, view_->buffer().size() - 1), 16).toUpper()));
    goToBar_->show();
    goToField_->setFocus();
    goToField_->selectAll();
}

std::optional<qint64> HexEditor::parseOffset(const QString& text, qint64 caret) {
    QString t = text.trimmed();
    if (t.isEmpty()) return std::nullopt;
    int sign = 0;
    if (t.startsWith(u'+') || t.startsWith(u'-')) {
        sign = t.startsWith(u'-') ? -1 : 1;
        t = t.mid(1).trimmed();
    }
    bool ok = false;
    qint64 value = 0;
    if (t.startsWith(QLatin1String("0x"), Qt::CaseInsensitive)) {
        value = t.mid(2).toLongLong(&ok, 16);
    } else if (t.endsWith(u'h', Qt::CaseInsensitive)) {
        value = t.chopped(1).trimmed().toLongLong(&ok, 16);
    } else if (t.startsWith(u'$')) {
        value = t.mid(1).toLongLong(&ok, 16);
    } else {
        value = t.toLongLong(&ok, 10);
    }
    if (!ok || value < 0) return std::nullopt;
    return sign == 0 ? value : caret + sign * value;
}

void HexEditor::goTo() {
    const std::optional<qint64> offset = parseOffset(goToField_->text(), view_->caret());
    if (!offset || *offset < 0 || *offset > view_->buffer().size()) {
        message_->setText(tr("Not an offset of this file."));
        message_->show();
        return;
    }
    closeBar();
    view_->setCaret(*offset);
}

bool HexEditor::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::KeyPress && (watched == findField_ || watched == goToField_)) {
        auto* key = static_cast<QKeyEvent*>(event);
        if (key->key() == Qt::Key_Escape) {
            closeBar();
            return true;
        }
        if (watched == findField_ && (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter)) {
            findNext(!(key->modifiers() & Qt::ShiftModifier));
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

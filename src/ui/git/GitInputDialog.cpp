// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/git/GitInputDialog.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

GitInputDialog::GitInputDialog(const QString& title, const QString& sentence, const QString& accept, const QString& objectName,
                               QWidget* parent)
    : QDialog(parent) {
    setObjectName(objectName);
    setWindowTitle(title);
    setAttribute(Qt::WA_DeleteOnClose);
    auto* layout = new QVBoxLayout(this);
    if (!sentence.isEmpty()) {
        auto* label = new QLabel(sentence, this);
        label->setWordWrap(true);
        layout->addWidget(label);
    }
    form_ = new QFormLayout;
    layout->addLayout(form_);
    note_ = new QLabel(this);
    note_->setObjectName(QStringLiteral("gitInputNote"));
    note_->setWordWrap(true);
    note_->hide();
    layout->addWidget(note_);
    buttons_ = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons_->button(QDialogButtonBox::Ok)->setText(accept);
    layout->addWidget(buttons_);
    connect(buttons_, &QDialogButtonBox::accepted, this, [this] {
        if (acceptable()) QDialog::accept();
    });
    connect(buttons_, &QDialogButtonBox::rejected, this, &QDialog::reject);
}

QLineEdit* GitInputDialog::addField(const QString& label, const QString& value, const QString& objectName) {
    auto* edit = new QLineEdit(value, this);
    edit->setObjectName(objectName);
    edit->setMinimumWidth(280);
    form_->addRow(label, edit);
    fields_.append(edit);
    connect(edit, &QLineEdit::textChanged, this, &GitInputDialog::update);
    if (fields_.size() == 1) {
        edit->setFocus();
        edit->selectAll();
    }
    update();
    return edit;
}

QCheckBox* GitInputDialog::addCheck(const QString& text, bool checked, const QString& objectName) {
    auto* box = new QCheckBox(text, this);
    box->setObjectName(objectName);
    box->setChecked(checked);
    form_->addRow(box);
    checks_.append(box);
    connect(box, &QCheckBox::toggled, this, &GitInputDialog::update);
    return box;
}

void GitInputDialog::setCheck(std::function<QString()> check) {
    check_ = std::move(check);
    update();
}

QLineEdit* GitInputDialog::field(int i) const { return fields_.value(i); }

QCheckBox* GitInputDialog::check(int i) const { return checks_.value(i); }

bool GitInputDialog::acceptable() const { return !check_ || check_().isEmpty(); }

void GitInputDialog::update() {
    const QString problem = check_ ? check_() : QString();
    // An empty first field is not worth a sentence: the button says it.
    const bool empty = !fields_.isEmpty() && fields_.first()->text().trimmed().isEmpty();
    note_->setText(empty ? QString() : problem);
    note_->setVisible(!empty && !problem.isEmpty());
    buttons_->button(QDialogButtonBox::Ok)->setEnabled(problem.isEmpty());
}

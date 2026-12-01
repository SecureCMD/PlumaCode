// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/NewFileDialog.h"

#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include "app/NewFile.h"

NewFileDialog::NewFileDialog(const QString& dir, QWidget* parent) : QDialog(parent), dir_(dir) {
    QString folder = QFileInfo(dir).fileName();
    if (folder.isEmpty()) folder = QDir::toNativeSeparators(dir);  // "/"
    setWindowTitle(tr("New File in “%1”").arg(folder));
    // In front of other applications' windows: it comes from a click in Finder.
    setWindowFlag(Qt::WindowStaysOnTopHint);

    name_ = new QLineEdit(newfile::uniqueName(dir, tr("new file") + QStringLiteral(".txt")), this);
    name_->setMinimumWidth(320);
    name_->setAccessibleName(tr("File name"));
    // The name without its extension is selected, so typing replaces it.
    const qsizetype dot = name_->text().lastIndexOf(QLatin1Char('.'));
    name_->setSelection(0, dot > 0 ? dot : name_->text().size());

    error_ = new QLabel(this);
    error_->setWordWrap(true);
    QPalette palette = error_->palette();
    palette.setColor(QPalette::WindowText, QColor(0xc0, 0x39, 0x2b));
    error_->setPalette(palette);
    error_->hide();

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    create_ = buttons->addButton(tr("Create"), QDialogButtonBox::AcceptRole);
    create_->setDefault(true);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(create_, &QPushButton::clicked, this, &NewFileDialog::createFile);
    connect(name_, &QLineEdit::textChanged, this, &NewFileDialog::validate);

    auto* form = new QFormLayout;
    form->addRow(tr("Name:"), name_);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(error_);
    layout->addWidget(buttons);
    layout->setSizeConstraint(QLayout::SetFixedSize);
}

QString NewFileDialog::error() const {
    return error_->isHidden() ? QString() : error_->text();
}

void NewFileDialog::validate() {
    const QString problem = newfile::nameError(name_->text());
    error_->setText(problem);
    error_->setVisible(!problem.isEmpty());
    create_->setEnabled(problem.isEmpty());
}

void NewFileDialog::createFile() {
    const QString name = newfile::withDefaultExtension(name_->text().trimmed());
    QString problem;
    const QString path = newfile::create(dir_, name, &problem);
    if (path.isEmpty()) {
        // Taken in the meantime: offer the next free name.
        if (QFileInfo::exists(QDir(dir_).filePath(name))) {
            const QString next = newfile::uniqueName(dir_, name);
            problem = tr("“%1” already exists. Create “%2”?").arg(name, next);
            name_->blockSignals(true);
            name_->setText(next);
            name_->blockSignals(false);
        }
        error_->setText(problem);
        error_->show();
        return;
    }
    path_ = path;
    accept();
}

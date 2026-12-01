// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/DosFileDialog.h"

#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

namespace {

constexpr int kPathRole = Qt::UserRole;
constexpr int kIsDirRole = Qt::UserRole + 1;

}  // namespace

DosFileDialog::DosFileDialog(Mode mode, const QString& title, const QString& folder, QWidget* parent, const QString& name)
    : QDialog(parent), mode_(mode) {
    setWindowTitle(title);
    resize(560, 420);
    auto* layout = new QVBoxLayout(this);
    path_ = new QLabel(this);
    path_->setWordWrap(true);
    layout->addWidget(path_);
    list_ = new QListWidget(this);
    list_->setAccessibleName(tr("Folders and files"));
    list_->installEventFilter(this);
    layout->addWidget(list_, 1);
    auto* nameLabel = new QLabel(mode == Mode::OpenFolder ? tr("&Folder:") : tr("File &name:"), this);
    name_ = new QLineEdit(name, this);
    nameLabel->setBuddy(name_);
    layout->addWidget(nameLabel);
    layout->addWidget(name_);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setText(mode == Mode::Save ? tr("&Save") : tr("&Open"));
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("&Cancel"));
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &DosFileDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &DosFileDialog::reject);
    connect(list_, &QListWidget::itemActivated, this, &DosFileDialog::activate);
    connect(list_, &QListWidget::currentItemChanged, this, [this](QListWidgetItem* item) {
        if (item && !item->data(kIsDirRole).toBool() && mode_ != Mode::OpenFolder)
            name_->setText(QFileInfo(item->data(kPathRole).toString()).fileName());
    });
    setFolder(QFileInfo(folder).isDir() ? folder : QDir::homePath());
    list_->setFocus();
}

void DosFileDialog::setFolder(const QString& folder) {
    folder_ = QDir::cleanPath(QFileInfo(folder).absoluteFilePath());
    path_->setText(QDir::toNativeSeparators(folder_));
    list_->clear();
    QDir dir(folder_);
    if (!dir.isRoot()) {
        auto* item = new QListWidgetItem(QStringLiteral("[..]"), list_);
        item->setData(kPathRole, QFileInfo(folder_).absolutePath());
        item->setData(kIsDirRole, true);
    }
    const QFileInfoList entries =
        dir.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden, QDir::DirsFirst | QDir::Name | QDir::IgnoreCase);
    for (const QFileInfo& e : entries) {
        if (!e.isDir() && mode_ == Mode::OpenFolder) continue;
        auto* item = new QListWidgetItem(e.isDir() ? QStringLiteral("[%1]").arg(e.fileName()) : e.fileName(), list_);
        item->setData(kPathRole, e.absoluteFilePath());
        item->setData(kIsDirRole, e.isDir());
    }
    list_->setCurrentRow(0);
}

void DosFileDialog::up() {
    if (!QDir(folder_).isRoot()) setFolder(QFileInfo(folder_).absolutePath());
}

void DosFileDialog::activate() {
    QListWidgetItem* item = list_->currentItem();
    if (!item) return;
    if (item->data(kIsDirRole).toBool()) setFolder(item->data(kPathRole).toString());
    else accept();
}

void DosFileDialog::accept() {
    const QString typed = name_->text().trimmed();
    switch (mode_) {
    case Mode::OpenFolder:
        selected_ = {typed.isEmpty() ? folder_ : QDir(folder_).absoluteFilePath(typed)};
        if (!QFileInfo(selected_.first()).isDir()) return;
        break;
    case Mode::OpenFiles: {
        QListWidgetItem* item = list_->currentItem();
        const QString path = !typed.isEmpty() ? QDir(folder_).absoluteFilePath(typed)
                             : item && !item->data(kIsDirRole).toBool() ? item->data(kPathRole).toString()
                                                                       : QString();
        if (QFileInfo(path).isDir()) {
            setFolder(path);
            name_->clear();
            return;
        }
        if (path.isEmpty() || !QFileInfo(path).isFile()) return;
        selected_ = {path};
        break;
    }
    case Mode::Save:
        if (typed.isEmpty()) return;
        if (QFileInfo(QDir(folder_).absoluteFilePath(typed)).isDir()) {
            setFolder(QDir(folder_).absoluteFilePath(typed));
            name_->clear();
            return;
        }
        selected_ = {QDir(folder_).absoluteFilePath(typed)};
        break;
    }
    QDialog::accept();
}

bool DosFileDialog::eventFilter(QObject* watched, QEvent* event) {
    if (watched == list_ && event->type() == QEvent::KeyPress) {
        auto* key = static_cast<QKeyEvent*>(event);
        if (key->key() == Qt::Key_Backspace) {
            up();
            return true;
        }
        if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
            activate();
            return true;
        }
    }
    return QDialog::eventFilter(watched, event);
}

QStringList DosFileDialog::getOpenFiles(QWidget* parent, const QString& title, const QString& folder) {
    DosFileDialog dialog(Mode::OpenFiles, title, folder, parent);
    return dialog.exec() == QDialog::Accepted ? dialog.selected() : QStringList();
}

QString DosFileDialog::getFolder(QWidget* parent, const QString& title, const QString& folder) {
    DosFileDialog dialog(Mode::OpenFolder, title, folder, parent);
    return dialog.exec() == QDialog::Accepted ? dialog.selected().value(0) : QString();
}

QString DosFileDialog::getSaveFile(QWidget* parent, const QString& title, const QString& path) {
    const QFileInfo info(path);
    DosFileDialog dialog(Mode::Save, title, info.absolutePath(), parent, info.fileName());
    return dialog.exec() == QDialog::Accepted ? dialog.selected().value(0) : QString();
}

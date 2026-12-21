// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/RemoteDialogs.h"

#include <QApplication>
#include <QMainWindow>
#include <QCheckBox>
#include <QComboBox>
#include <QFileInfo>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QStyle>
#include <QVBoxLayout>

#include <algorithm>

#include "remote/RemoteFileSystem.h"
#include "remote/RemotePath.h"
#include "remote/SshConfig.h"

using plumacode::remote::Connection;

ConnectDialog::ConnectDialog(const QStringList& recent, QWidget* parent) : QDialog(parent) {
    setWindowTitle(tr("Connect to Server"));
    auto* layout = new QVBoxLayout(this);
    auto* label = new QLabel(tr("Server (a host of ~/.ssh/config, or user@host:port):"), this);
    layout->addWidget(label);
    hosts_ = new QComboBox(this);
    label->setBuddy(hosts_);  // NF-07: the field is named by its label
    hosts_->setEditable(true);
    hosts_->setInsertPolicy(QComboBox::NoInsert);
    QStringList all = recent;
    for (const QString& host : plumacode::remote::sshConfigHosts())
        if (!all.contains(host)) all.append(host);
    hosts_->addItems(all);
    hosts_->setMinimumWidth(360);
    layout->addWidget(hosts_);
    hint_ = new QLabel(this);
    hint_->setWordWrap(true);
    layout->addWidget(hint_);
    buttons_ = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons_->button(QDialogButtonBox::Ok)->setText(tr("Connect"));
    layout->addWidget(buttons_);
    connect(buttons_, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons_, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(hosts_, &QComboBox::editTextChanged, this, &ConnectDialog::validate);
    validate();
}

QString ConnectDialog::destination() const {
    return hosts_->currentText().trimmed();
}

void ConnectDialog::validate() {
    const QString d = destination();
    const bool ok = plumacode::remote::sshArguments(d).has_value();
    buttons_->button(QDialogButtonBox::Ok)->setEnabled(ok);
    hint_->setText(ok || d.isEmpty() ? QString() : tr("“%1” is not a server name.").arg(d));
}

RemoteFolderDialog::RemoteFolderDialog(const QString& destination, QWidget* parent)
    : QDialog(parent), connection_(Connection::to(destination)) {
    setWindowTitle(tr("Open Folder on %1").arg(plumacode::remote::displayName(destination)));
    resize(520, 420);
    auto* layout = new QVBoxLayout(this);
    auto* row = new QHBoxLayout;
    up_ = new QPushButton(style()->standardIcon(QStyle::SP_FileDialogToParent), QString(), this);
    up_->setToolTip(tr("Parent folder"));
    up_->setAccessibleName(tr("Parent folder"));
    pathEdit_ = new QLineEdit(this);
    pathEdit_->setAccessibleName(tr("Folder"));
    row->addWidget(up_);
    row->addWidget(pathEdit_);
    layout->addLayout(row);
    list_ = new QListWidget(this);
    list_->setAccessibleName(tr("Folders"));
    layout->addWidget(list_);
    auto* statusRow = new QHBoxLayout;
    status_ = new QLabel(this);
    status_->setWordWrap(true);
    status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    retry_ = new QPushButton(tr("Try Again"), this);
    retry_->hide();
    statusRow->addWidget(status_, 1);
    statusRow->addWidget(retry_);
    layout->addLayout(statusRow);
    buttons_ = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons_->button(QDialogButtonBox::Ok)->setText(tr("Open"));
    layout->addWidget(buttons_);

    connect(buttons_, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons_, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(up_, &QPushButton::clicked, this, [this] {
        if (path_ == QLatin1String("/")) return;
        const qsizetype slash = path_.lastIndexOf(u'/');
        go(slash <= 0 ? QStringLiteral("/") : path_.left(slash));
    });
    connect(pathEdit_, &QLineEdit::returnPressed, this, [this] { go(pathEdit_->text().trimmed()); });
    connect(list_, &QListWidget::itemActivated, this, [this](QListWidgetItem* item) {
        go(path_ == QLatin1String("/") ? u'/' + item->text() : path_ + u'/' + item->text());
    });
    connect(retry_, &QPushButton::clicked, connection_, &Connection::open);
    connect(connection_, &Connection::stateChanged, this, &RemoteFolderDialog::connectionChanged);
    connectionChanged();
    connection_->open();
}

QString RemoteFolderDialog::folder() const {
    return path_.isEmpty() ? QString() : plumacode::remote::join(connection_->destination(), path_);
}

void RemoteFolderDialog::connectionChanged() {
    using State = Connection::State;
    const bool connected = connection_->state() == State::Connected;
    list_->setEnabled(connected);
    pathEdit_->setEnabled(connected);
    up_->setEnabled(connected);
    buttons_->button(QDialogButtonBox::Ok)->setEnabled(connected && !path_.isEmpty());
    retry_->setVisible(connection_->state() == State::Disconnected);
    switch (connection_->state()) {
    case State::Connecting: status_->setText(tr("Connecting to %1…").arg(plumacode::remote::displayName(connection_->destination()))); break;
    case State::Disconnected:
        status_->setText(connection_->error().isEmpty() ? tr("Not connected.") : connection_->error());
        break;
    case State::Connected:
        status_->clear();
        if (path_.isEmpty()) go(connection_->server().home.isEmpty() ? QStringLiteral("/") : connection_->server().home);
        break;
    }
}

void RemoteFolderDialog::go(const QString& path) {
    if (!path.startsWith(u'/')) {
        status_->setText(tr("Type an absolute path (starting with /)."));
        return;
    }
    const int listing = ++listing_;
    status_->setText(tr("Listing %1…").arg(path));
    plumacode::remote::RemoteFileSystem::of(connection_->destination())
        ->listDirectory(plumacode::remote::join(connection_->destination(), path), this,
                        [this, path, listing](QList<plumacode::FileEntry> entries, const QString& error) {
                            if (listing != listing_) return;  // another folder since
                            if (!error.isEmpty()) {
                                status_->setText(tr("Cannot open %1: %2").arg(path, error));
                                pathEdit_->setText(path_);
                                return;
                            }
                            path_ = path;
                            pathEdit_->setText(path);
                            QStringList folders;
                            for (const plumacode::FileEntry& e : entries)
                                if (e.isDir) folders.append(e.name);
                            std::sort(folders.begin(), folders.end(), [](const QString& a, const QString& b) {
                                return QString::compare(a, b, Qt::CaseInsensitive) < 0;
                            });
                            list_->clear();
                            list_->addItems(folders);
                            status_->clear();
                            buttons_->button(QDialogButtonBox::Ok)->setEnabled(true);
                        });
}

namespace {

// The window the question shows over. With PlumaCode in the background (the git or ssh that
// asks was started by a timer) there is no active window: without a parent the dialog went to
// another Space on macOS, and with the window in full screen nobody saw it.
QWidget* questionParent() {
    if (QWidget* active = QApplication::activeWindow()) return active;
    QWidget* found = nullptr;
    for (QWidget* w : QApplication::topLevelWidgets()) {
        if (!w->isVisible() || !qobject_cast<QMainWindow*>(w)) continue;
        if (!found || w->isFullScreen()) found = w;
    }
    return found;
}

// In front, and the Dock icon (the taskbar button) asks for attention if PlumaCode is not.
void bringForward(QWidget* dialog) {
    dialog->raise();
    dialog->activateWindow();
    QApplication::alert(dialog);
}

void ask(const Connection::Question& question, const Connection::Answer& answer, const QString& title, const QString& name) {
    QWidget* parent = questionParent();
    if (!question.secret) {
        // A new host: ssh shows its key's fingerprint and asks whether to trust it.
        auto* box = new QMessageBox(QMessageBox::Question, title,
                                    question.prompt, QMessageBox::Yes | QMessageBox::No, parent);
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->setDefaultButton(QMessageBox::No);
        QObject::connect(box, &QMessageBox::finished, box, [answer](int result) {
            answer(result == QMessageBox::Yes ? std::optional<QString>(QStringLiteral("yes")) : std::nullopt);
        });
        box->open();
        bringForward(box);
        return;
    }
    // A password, passphrase or code. "Show" lets the user check what they typed.
    auto* dialog = new QDialog(parent);
    dialog->setObjectName(name);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(title);
    auto* layout = new QVBoxLayout(dialog);
    if (question.retry) {
        auto* refused = new QLabel(QObject::tr("That was not accepted. Try again."), dialog);
        refused->setObjectName(QStringLiteral("sshRefused"));
        QFont bold = refused->font();
        bold.setBold(true);
        refused->setFont(bold);
        layout->addWidget(refused);
    }
    auto* label = new QLabel(question.prompt, dialog);
    label->setWordWrap(true);
    layout->addWidget(label);
    auto* field = new QLineEdit(dialog);
    field->setEchoMode(question.visible ? QLineEdit::Normal : QLineEdit::Password);
    field->setMinimumWidth(300);
    label->setBuddy(field);
    layout->addWidget(field);
    if (!question.visible) {
        auto* show = new QCheckBox(QObject::tr("Show"), dialog);
        show->setObjectName(QStringLiteral("sshShow"));
        QObject::connect(show, &QCheckBox::toggled, field,
                         [field](bool on) { field->setEchoMode(on ? QLineEdit::Normal : QLineEdit::Password); });
        layout->addWidget(show);
    }
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    QObject::connect(dialog, &QDialog::finished, dialog, [answer, field](int result) {
        answer(result == QDialog::Accepted ? std::optional<QString>(field->text()) : std::nullopt);
    });
    field->setFocus();
    dialog->open();
    bringForward(dialog);
}

}  // namespace

void askSshQuestion(const Connection::Question& question, const Connection::Answer& answer) {
    ask(question, answer, QObject::tr("Connect to %1").arg(question.destination), QStringLiteral("sshSecret"));
}

void askGitQuestion(const Connection::Question& question, const Connection::Answer& answer) {
    ask(question, answer, QObject::tr("git — %1").arg(QFileInfo(question.destination).fileName()), QStringLiteral("gitSecret"));
}

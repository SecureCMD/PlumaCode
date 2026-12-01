// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QDialog>
#include <QPointer>
#include <QStringList>

#include <functional>
#include <optional>

#include "remote/Connection.h"

class QComboBox;
class QDialogButtonBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;

// R-01: "Connect to Server…", first step: a host of ~/.ssh/config, or one typed as
// user@host[:port]. The ones used before come first.
class ConnectDialog : public QDialog {
    Q_OBJECT

public:
    ConnectDialog(const QStringList& recent, QWidget* parent = nullptr);

    QString destination() const;
    QComboBox* hosts() const { return hosts_; }

private:
    void validate();

    QComboBox* hosts_ = nullptr;
    QLabel* hint_ = nullptr;
    QDialogButtonBox* buttons_ = nullptr;
};

// R-01, second step: connects to the server (ssh's questions come up meanwhile) and shows its
// folders, starting at the home folder. The chosen folder is an ssh:// path.
class RemoteFolderDialog : public QDialog {
    Q_OBJECT

public:
    explicit RemoteFolderDialog(const QString& destination, QWidget* parent = nullptr);

    // The folder shown ("ssh://destination/path"), once connected.
    QString folder() const;
    QString serverPath() const { return path_; }
    QListWidget* list() const { return list_; }
    QLabel* status() const { return status_; }
    // Shows the folders in `path` (on the server).
    void go(const QString& path);

private:
    void connectionChanged();

    plumacode::remote::Connection* connection_;
    QString path_;
    int listing_ = 0;
    QLineEdit* pathEdit_ = nullptr;
    QPushButton* up_ = nullptr;
    QListWidget* list_ = nullptr;
    QLabel* status_ = nullptr;
    QPushButton* retry_ = nullptr;
    QDialogButtonBox* buttons_ = nullptr;
};

// R-03: ssh's questions in PlumaCode's own dialogs (a password, a passphrase, a code, or
// whether to trust a new host's key), over the active window. Non-blocking: `answer` is
// called when the dialog closes.
void askSshQuestion(const plumacode::remote::Connection::Question& question,
                    const plumacode::remote::Connection::Answer& answer);
// GT-14: git's (and the ssh git runs) the same way, titled with the repository; a user name is
// typed in the open. Nothing is kept.
void askGitQuestion(const plumacode::remote::Connection::Question& question,
                    const plumacode::remote::Connection::Answer& answer);

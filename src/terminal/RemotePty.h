// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// TM-05: a terminal in a folder on a server: the user's shell there, on a pseudo-terminal the
// agent opens (OpenTerminal), over the window's connection to the server. What it runs and
// where come from the agent too, asked again a moment after each burst of output.

#pragma once

#include <QPointer>
#include <QString>
#include <QStringList>

#include <cstdint>

#include "terminal/Pty.h"

class QTimer;

namespace plumacode {

namespace remote {
class Connection;
}

class RemotePty : public PtyBase {
    Q_OBJECT

public:
    explicit RemotePty(QObject* parent = nullptr);
    // Hangs the shell up (Cancel), as closing a terminal window does.
    ~RemotePty() override;

    // The shell in `directory` (a folder on a server, as the window names it), with the
    // variables in `environment` ("NAME=value"), on a terminal of `rows` × `columns`. False if
    // `directory` is not on a server.
    bool start(const QString& directory, const QStringList& environment, int rows, int columns, QString* error = nullptr);
    QString destination() const { return destination_; }

    bool isRunning() const override { return running_; }
    void write(const QByteArray& bytes) override;
    void resize(int rows, int columns) override;
    QString foregroundProgram() const override { return program_; }
    bool othersInFront() const override { return othersInFront_; }
    // As the window names a folder on the server ("ssh://host/path").
    QString currentDirectory() const override;

private:
    void askState();

    QPointer<remote::Connection> connection_;
    QString destination_;
    QString folder_;  // on the server
    uint32_t id_ = 0;
    bool running_ = false;
    QString program_;
    bool othersInFront_ = false;
    QTimer* stateTimer_ = nullptr;
};

}  // namespace plumacode

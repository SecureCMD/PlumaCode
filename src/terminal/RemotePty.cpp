// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "terminal/RemotePty.h"

#include <QTimer>

#include "fs/Paths.h"
#include "remote/Connection.h"
#include "remote/RemotePath.h"
#include "shared/Protocol.h"

namespace plumacode {

namespace protocol = shared::protocol;

RemotePty::RemotePty(QObject* parent) : PtyBase(parent) {
    stateTimer_ = new QTimer(this);
    stateTimer_->setSingleShot(true);
    stateTimer_->setInterval(300);
    connect(stateTimer_, &QTimer::timeout, this, &RemotePty::askState);
}

RemotePty::~RemotePty() {
    if (running_ && connection_) connection_->cancel(id_, true);
}

bool RemotePty::start(const QString& directory, const QStringList& environment, int rows, int columns, QString* error) {
    const auto where = remote::parse(paths::absolute(directory));
    if (!where) {
        if (error) *error = tr("%1 is not a folder on a server.").arg(directory);
        return false;
    }
    destination_ = where->destination;
    folder_ = where->path;
    connection_ = remote::Connection::to(destination_);
    if (connection_->state() == remote::Connection::State::Disconnected) connection_->open();
    protocol::Writer w;
    w.str(folder_.toStdString()).u32(uint32_t(std::max(1, rows))).u32(uint32_t(std::max(1, columns)));
    w.u32(uint32_t(environment.size()));
    for (const QString& variable : environment) w.str(variable.toStdString());
    running_ = true;
    id_ = connection_->request(protocol::OpenTerminal, w.payload(), this, [this](protocol::Type type, std::string_view payload) {
        if (type == protocol::Output) {
            protocol::Reader r(payload);
            r.u8();  // the stream: always the terminal
            const std::string_view bytes = r.str();
            if (!r.ok()) return;
            emit output(QByteArray(bytes.data(), qsizetype(bytes.size())));
            stateTimer_->start();  // what runs may have changed
            return;
        }
        running_ = false;
        stateTimer_->stop();
        program_.clear();
        othersInFront_ = false;
        if (type == protocol::Exited) {
            protocol::Reader r(payload);
            const bool started = r.u8() != 0;
            const int code = r.i32();
            if (!started) emit output(QStringLiteral("\r\n[%1]\r\n").arg(tr("The shell could not start on %1.").arg(destination_)).toUtf8());
            emit finished(started ? code : -1);
            return;
        }
        // Lost with the connection, or refused: said in the terminal, which stays (its text
        // with it) until closed.
        protocol::Reader r(payload);
        r.u32();
        const std::string_view message = r.str();
        emit output(QStringLiteral("\r\n[%1]\r\n").arg(QString::fromUtf8(message.data(), qsizetype(message.size()))).toUtf8());
    });
    askState();
    return true;
}

void RemotePty::write(const QByteArray& bytes) {
    if (!running_ || !connection_ || bytes.isEmpty()) return;
    protocol::Writer w;
    w.u32(id_).str(std::string_view(bytes.constData(), size_t(bytes.size())));
    connection_->post(protocol::TerminalInput, w.payload());
}

void RemotePty::resize(int rows, int columns) {
    if (!running_ || !connection_) return;
    protocol::Writer w;
    w.u32(id_).u32(uint32_t(std::max(1, rows))).u32(uint32_t(std::max(1, columns)));
    connection_->post(protocol::TerminalResize, w.payload());
}

QString RemotePty::currentDirectory() const {
    return destination_.isEmpty() ? QString() : remote::join(destination_, folder_);
}

void RemotePty::askState() {
    if (!running_ || !connection_) return;
    connection_->request(protocol::TerminalState, protocol::Writer().u32(id_).payload(), this,
                         [this](protocol::Type type, std::string_view payload) {
        if (type != protocol::TerminalStateReply) return;
        protocol::Reader r(payload);
        const std::string_view program = r.str();
        const std::string_view folder = r.str();
        const bool others = r.u8() != 0;
        if (!r.ok() || !running_) return;
        program_ = QString::fromUtf8(program.data(), qsizetype(program.size()));
        if (!folder.empty()) folder_ = QString::fromUtf8(folder.data(), qsizetype(folder.size()));
        othersInFront_ = others;
    });
}

}  // namespace plumacode

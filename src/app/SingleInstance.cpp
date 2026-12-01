// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "app/SingleInstance.h"

#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QSharedPointer>

#ifdef Q_OS_UNIX
#include <unistd.h>
#endif

#include "fs/Paths.h"

namespace {

const QByteArray openedLine = R"({"event":"opened"})" "\n";
const QByteArray closedLine = R"({"event":"closed"})" "\n";

}  // namespace

QByteArray OpenRequest::toLine() const {
    QJsonObject o;
    o[QStringLiteral("version")] = 1;
    o[QStringLiteral("paths")] = QJsonArray::fromStringList(paths);
    o[QStringLiteral("wait")] = wait;
    o[QStringLiteral("newWindow")] = newWindow;
    return QJsonDocument(o).toJson(QJsonDocument::Compact) + '\n';
}

std::optional<OpenRequest> OpenRequest::fromLine(const QByteArray& line) {
    if (line.size() > maxLineBytes) return std::nullopt;
    QJsonParseError error;
    const QJsonDocument doc = QJsonDocument::fromJson(line.trimmed(), &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject()) return std::nullopt;
    const QJsonObject o = doc.object();
    if (o.value(QStringLiteral("version")).toInt() != 1) return std::nullopt;
    OpenRequest request;
    for (const QJsonValue& value : o.value(QStringLiteral("paths")).toArray()) {
        const QString path = value.toString();
        if (plumacode::paths::isRemote(path)) {  // R-22
            request.paths.append(plumacode::paths::absolute(path));
            continue;
        }
        if (path.isEmpty() || !QDir::isAbsolutePath(path)) return std::nullopt;
        request.paths.append(QDir::cleanPath(path));
    }
    request.wait = o.value(QStringLiteral("wait")).toBool();
    request.newWindow = o.value(QStringLiteral("newWindow")).toBool();
    return request;
}

InstanceServer::InstanceServer(Handler handler, QObject* parent)
    : QObject(parent), handler_(std::move(handler)), server_(new QLocalServer(this)) {
    server_->setSocketOptions(QLocalServer::UserAccessOption);
    connect(server_, &QLocalServer::newConnection, this, &InstanceServer::accept);
}

InstanceServer::~InstanceServer() = default;

QString InstanceServer::defaultName() {
#ifdef Q_OS_UNIX
    return QStringLiteral("PlumaCode-%1").arg(getuid());
#else
    return QStringLiteral("PlumaCode-%1").arg(qEnvironmentVariable("USERNAME"));
#endif
}

QString InstanceServer::name() const {
    return server_->serverName();
}

bool InstanceServer::listen(const QString& name) {
    // Another instance answers: it is the one. (On Windows a second server could listen on
    // the same pipe name, so this is asked first.)
    {
        QLocalSocket probe;
        probe.connectToServer(name);
        if (probe.waitForConnected(200)) return false;
    }
    if (server_->listen(name)) return true;
    if (server_->serverError() != QAbstractSocket::AddressInUseError) return false;
    // Left behind by an instance that crashed.
    QLocalServer::removeServer(name);
    return server_->listen(name);
}

void InstanceServer::accept() {
    while (QLocalSocket* socket = server_->nextPendingConnection()) {
        connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
        connect(socket, &QLocalSocket::readyRead, this, [this, socket] { read(socket); });
        if (socket->canReadLine()) read(socket);
    }
}

void InstanceServer::read(QLocalSocket* socket) {
    if (socket->property("handled").toBool()) return;
    if (!socket->canReadLine()) {
        if (socket->bytesAvailable() > OpenRequest::maxLineBytes) socket->abort();
        return;
    }
    socket->setProperty("handled", true);
    const std::optional<OpenRequest> request = OpenRequest::fromLine(socket->readLine(OpenRequest::maxLineBytes + 1));
    if (!request) {
        socket->write(R"({"event":"error"})" "\n");
        socket->disconnectFromServer();
        return;
    }
    QList<QPointer<QObject>> waitFor = handler_(*request);
    socket->write(openedLine);
    socket->flush();
    waitFor.removeIf([](const QPointer<QObject>& o) { return o.isNull(); });
    if (!request->wait || waitFor.isEmpty()) {
        if (request->wait) socket->write(closedLine);
        socket->disconnectFromServer();
        return;
    }
    // Answered when the last of them is gone.
    auto left = QSharedPointer<int>::create(int(waitFor.size()));
    QPointer<QLocalSocket> guarded(socket);
    for (const QPointer<QObject>& object : waitFor) {
        connect(object, &QObject::destroyed, socket, [left, guarded] {
            if (--*left > 0 || !guarded) return;
            guarded->write(closedLine);
            guarded->disconnectFromServer();
        });
    }
}

namespace instance {

Result send(const OpenRequest& request, const QString& name, int connectMs) {
    QLocalSocket socket;
    socket.connectToServer(name);
    if (!socket.waitForConnected(connectMs)) return Result::NotRunning;
    socket.write(request.toLine());
    if (!socket.waitForBytesWritten(5000)) return Result::Failed;
    bool opened = false;
    for (;;) {
        if (!socket.canReadLine()) {
            if (socket.state() != QLocalSocket::ConnectedState)
                return opened ? Result::Opened : Result::Failed;  // done, or PlumaCode quit
            // Waiting for an editor's tabs takes as long as the user needs.
            const int timeout = request.wait && opened ? -1 : 10000;
            if (!socket.waitForReadyRead(timeout) && socket.state() == QLocalSocket::ConnectedState &&
                timeout >= 0)
                return Result::Failed;  // no answer
            continue;
        }
        const QByteArray line = socket.readLine();
        if (line == openedLine) {
            opened = true;
            if (!request.wait) return Result::Opened;
        } else if (line == closedLine && opened) {
            return Result::Opened;
        } else {
            return Result::Failed;
        }
    }
}

}  // namespace instance

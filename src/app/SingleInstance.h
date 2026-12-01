// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QStringList>

#include <functional>
#include <optional>

class QLocalServer;
class QLocalSocket;

// MAC-05: `plumacode file` hands the files to the PlumaCode that is running instead of starting
// another one. The running one listens on a local socket that only its user can open; a
// request is one line of JSON, and the answer says when the files are open and, with `wait`,
// when their tabs have been closed (`plumacode -w` as $EDITOR).
struct OpenRequest {
    QStringList paths;  // absolute; files that do not exist open as new documents
    bool wait = false;
    bool newWindow = false;

    QByteArray toLine() const;
    // Not valid: not JSON, too long, relative paths.
    static std::optional<OpenRequest> fromLine(const QByteArray& line);

    static constexpr int maxLineBytes = 1024 * 1024;
};

class InstanceServer : public QObject {
    Q_OBJECT

public:
    // Opens what was asked for and returns what to wait for (the tabs of the files), if the
    // request waits. Each object is waited for until it is destroyed.
    using Handler = std::function<QList<QPointer<QObject>>(const OpenRequest&)>;

    explicit InstanceServer(Handler handler, QObject* parent = nullptr);
    ~InstanceServer() override;

    // This user's name for the socket.
    static QString defaultName();
    // False if another instance is listening (or the socket cannot be made).
    bool listen(const QString& name = defaultName());
    QString name() const;

private:
    void accept();
    void read(QLocalSocket* socket);

    Handler handler_;
    QLocalServer* server_ = nullptr;
};

// The client side.
namespace instance {

enum class Result {
    NotRunning,  // nobody listens: start PlumaCode
    Opened,      // the running one opened the files (and, with wait, they were closed)
    Failed,      // it answered something unexpected
};

// Sends `request` to the instance listening on `name`. With request.wait, blocks until the
// files' tabs are closed or PlumaCode quits.
Result send(const OpenRequest& request, const QString& name = InstanceServer::defaultName(),
            int connectMs = 1000);

}  // namespace instance

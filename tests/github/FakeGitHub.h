// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// A GitHub for the tests, on a local port: answers what a test sets for "METHOD /path" (with or
// without its query), and keeps what it was asked.

#pragma once

#include <QByteArray>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QPointer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrl>

#include <functional>

class FakeGitHub : public QObject {
public:
    struct Request {
        QByteArray method;
        QString path;   // without the query
        QString query;
        QHash<QByteArray, QByteArray> headers;  // names in lower case
        QByteArray body;
        QJsonObject json() const { return QJsonDocument::fromJson(body).object(); }
    };
    struct Answer {
        int status = 200;
        QByteArray body;
        QList<std::pair<QByteArray, QByteArray>> headers;
    };
    using Handler = std::function<Answer(const Request&)>;

    FakeGitHub() {
        connect(&server_, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket* socket = server_.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, this, [this, socket] { read(socket); });
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            }
        });
        server_.listen(QHostAddress::LocalHost);
    }

    QString url() const { return QStringLiteral("http://127.0.0.1:%1").arg(server_.serverPort()); }

    // "GET /repos/o/r/pulls": answers `json` (an object or an array).
    void on(const QByteArray& methodAndPath, const QJsonValue& json, int status = 200) {
        const QByteArray body = json.isArray() ? QJsonDocument(json.toArray()).toJson(QJsonDocument::Compact)
                                               : QJsonDocument(json.toObject()).toJson(QJsonDocument::Compact);
        routes_.insert(methodAndPath, [body, status](const Request&) { return Answer{status, body, {}}; });
    }
    void on(const QByteArray& methodAndPath, Handler handler) { routes_.insert(methodAndPath, std::move(handler)); }
    void off(const QByteArray& methodAndPath) { routes_.remove(methodAndPath); }

    const QList<Request>& requests() const { return requests_; }
    // The requests to `methodAndPath` ("POST /repos/o/r/pulls").
    QList<Request> requestsTo(const QByteArray& methodAndPath) const {
        QList<Request> out;
        for (const Request& r : requests_)
            if (r.method + ' ' + r.path.toUtf8() == methodAndPath) out << r;
        return out;
    }
    void clearRequests() { requests_.clear(); }

private:
    void read(QTcpSocket* socket) {
        QByteArray& buffer = buffers_[socket];
        buffer += socket->readAll();
        const qsizetype end = buffer.indexOf("\r\n\r\n");
        if (end < 0) return;
        const QList<QByteArray> lines = buffer.left(end).split('\n');
        Request r;
        const QList<QByteArray> first = lines.first().trimmed().split(' ');
        if (first.size() < 2) return;
        r.method = first[0];
        const QUrl target(QString::fromUtf8(first[1]));
        r.path = target.path(QUrl::FullyEncoded);
        r.query = target.query(QUrl::FullyDecoded);
        for (qsizetype i = 1; i < lines.size(); ++i) {
            const qsizetype colon = lines[i].indexOf(':');
            if (colon > 0) r.headers.insert(lines[i].left(colon).trimmed().toLower(), lines[i].mid(colon + 1).trimmed());
        }
        const qsizetype length = r.headers.value("content-length", "0").toLongLong();
        if (buffer.size() < end + 4 + length) return;
        r.body = buffer.mid(end + 4, length);
        buffer.remove(0, end + 4 + length);
        requests_ << r;
        Answer answer{404, R"({"message":"Not Found"})", {}};
        const QByteArray key = r.method + ' ' + r.path.toUtf8();
        const QByteArray withQuery = key + (r.query.isEmpty() ? QByteArray() : '?' + r.query.toUtf8());
        if (routes_.contains(withQuery)) answer = routes_.value(withQuery)(r);
        else if (routes_.contains(key)) answer = routes_.value(key)(r);
        QByteArray reply = "HTTP/1.1 " + QByteArray::number(answer.status) + " X\r\nContent-Type: application/json\r\n";
        for (const auto& [name, value] : answer.headers) reply += name + ": " + value + "\r\n";
        reply += "Content-Length: " + QByteArray::number(answer.body.size()) + "\r\nConnection: keep-alive\r\n\r\n" + answer.body;
        socket->write(reply);
        if (!buffer.isEmpty()) read(socket);
    }

    QTcpServer server_;
    QHash<QByteArray, Handler> routes_;
    QHash<QTcpSocket*, QByteArray> buffers_;
    QList<Request> requests_;
};

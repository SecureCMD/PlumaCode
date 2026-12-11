// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// GH-01..GH-08: GitHub's REST API (and GraphQL, for what REST lacks: resolving threads), asked
// in the background. Answers for the same URL are kept with their ETag, so asking again only
// costs a "not modified" (which GitHub does not count against the limit).

#pragma once

#include <QHash>
#include <QJsonObject>
#include <QJsonValue>
#include <QObject>
#include <QPointer>

#include <functional>

#include "github/GitHub.h"

class QNetworkAccessManager;
class QNetworkReply;

namespace plumacode::github {

struct Error {
    int status = 0;     // HTTP; 0: no answer (network)
    QString message;    // to show
    bool unauthorized() const { return status == 401; }
    bool ok() const { return message.isEmpty(); }
};

class Client : public QObject {
    Q_OBJECT

public:
    Client(const Repo& repo, const QString& token, QObject* parent = nullptr);

    const Repo& repo() const { return repo_; }
    void setToken(const QString& token) { token_ = token; }
    QString token() const { return token_; }

    using Done = std::function<void(const QJsonValue& json, const Error& error)>;
    // `path` from the API's root ("/repos/o/r/pulls?state=open") or a full URL.
    void get(const QString& path, Done done);
    // All the pages of an array (at most `maxPages` of 100).
    void getAll(const QString& path, Done done, int maxPages = 30);
    // POST, PATCH, PUT, DELETE with a JSON body.
    void send(const QByteArray& verb, const QString& path, const QJsonObject& body, Done done);
    void graphql(const QString& query, const QJsonObject& variables, Done done);
    // DP-04: a plain text answer (a job's log). GitHub answers with a redirect to a signed address
    // somewhere else, followed here without the token.
    using TextDone = std::function<void(const QByteArray& text, const Error& error)>;
    void getText(const QString& path, TextDone done);

    // Where the repository's calls go: "/repos/OWNER/NAME" + `rest`.
    QString repoPath(const QString& rest = {}) const;

    // Tests: the API is at `url` (a local fake), GraphQL at url + "/graphql".
    static void setApiBaseForTesting(const QString& url);
    static QString apiBaseForTesting();

    // How many requests went out (tests).
    int requestCount() const { return requests_; }

private:
    QString urlOf(const QString& path) const;
    QNetworkReply* start(const QByteArray& verb, const QString& url, const QByteArray& body, const QByteArray& accept = {},
                         bool followRedirects = true);
    void finish(QNetworkReply* reply, const QString& url, bool cache, const Done& done);

    Repo repo_;
    QString token_;
    QNetworkAccessManager* network_ = nullptr;
    struct Cached {
        QByteArray etag;
        QByteArray body;
        QByteArray link;
    };
    QHash<QString, Cached> cache_;
    qsizetype cacheBytes_ = 0;
    static constexpr qsizetype kCacheLimit = 32 * 1024 * 1024;
    int requests_ = 0;
};

// Error messages of GitHub's answers, in words.
QString explain(int status, const QByteArray& body, const QString& networkError);

}  // namespace plumacode::github

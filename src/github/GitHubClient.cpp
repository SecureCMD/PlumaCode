// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "github/GitHubClient.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>

#include <memory>

namespace plumacode::github {

namespace {

QString& testBase() {
    static QString base;
    return base;
}

}  // namespace

void Client::setApiBaseForTesting(const QString& url) { testBase() = url; }
QString Client::apiBaseForTesting() { return testBase(); }

Client::Client(const Repo& repo, const QString& token, QObject* parent)
    : QObject(parent), repo_(repo), token_(token), network_(new QNetworkAccessManager(this)) {}

QString Client::repoPath(const QString& rest) const {
    return QStringLiteral("/repos/%1/%2").arg(repo_.owner, repo_.name) + rest;
}

QString Client::urlOf(const QString& path) const {
    if (path.startsWith(QLatin1String("http://")) || path.startsWith(QLatin1String("https://"))) return path;
    const QString base = testBase().isEmpty() ? repo_.apiBase() : testBase();
    return base + path;
}

QNetworkReply* Client::start(const QByteArray& verb, const QString& url, const QByteArray& body, const QByteArray& accept,
                              bool followRedirects) {
    QNetworkRequest request{QUrl(url)};
    if (!followRedirects) request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setRawHeader("Accept", accept.isEmpty() ? QByteArray("application/vnd.github+json") : accept);
    request.setRawHeader("X-GitHub-Api-Version", "2022-11-28");
    request.setRawHeader("User-Agent", "PlumaCode");
    if (!token_.isEmpty()) request.setRawHeader("Authorization", "Bearer " + token_.toUtf8());
    request.setTransferTimeout(30000);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    if (verb == "GET") {
        if (const auto it = cache_.constFind(url); it != cache_.cend() && !it->etag.isEmpty())
            request.setRawHeader("If-None-Match", it->etag);
    }
    if (!body.isNull()) request.setHeader(QNetworkRequest::ContentTypeHeader, QByteArray("application/json"));
    ++requests_;
    return network_->sendCustomRequest(request, verb, body);
}

void Client::finish(QNetworkReply* reply, const QString& url, bool cache, const Done& done) {
    reply->deleteLater();
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    QByteArray body = reply->readAll();
    if (status == 304 && cache_.contains(url)) {
        body = cache_.value(url).body;
    } else if (status >= 200 && status < 300 && cache) {
        const QByteArray etag = reply->rawHeader("ETag");
        if (!etag.isEmpty()) {
            // The answers kept to ask again with If-None-Match: up to a limit, after which they
            // start again (a window open for days browses many pull requests and runs).
            if (const auto old = cache_.constFind(url); old != cache_.cend()) cacheBytes_ -= old->body.size();
            if (cacheBytes_ + body.size() > kCacheLimit) {
                cache_.clear();
                cacheBytes_ = 0;
            }
            cache_.insert(url, Cached{etag, body, reply->rawHeader("Link")});
            cacheBytes_ += body.size();
        }
    }
    if (status == 304 || (status >= 200 && status < 300)) {
        QJsonParseError error;
        const QJsonDocument doc = body.trimmed().isEmpty() ? QJsonDocument() : QJsonDocument::fromJson(body, &error);
        if (!body.trimmed().isEmpty() && doc.isNull()) {
            done({}, Error{status, QCoreApplication::translate("github", "GitHub's answer could not be read.")});
            return;
        }
        done(doc.isArray() ? QJsonValue(doc.array()) : QJsonValue(doc.object()), {});
        return;
    }
    const QString networkError = status == 0 ? reply->errorString() : QString();
    done({}, Error{status, explain(status, body, networkError)});
}

void Client::get(const QString& path, Done done) {
    const QString url = urlOf(path);
    QNetworkReply* reply = start("GET", url, QByteArray());
    QPointer<Client> self(this);
    connect(reply, &QNetworkReply::finished, this, [self, reply, url, done] {
        if (self) self->finish(reply, url, true, done);
    });
}

void Client::getAll(const QString& path, Done done, int maxPages) {
    auto all = std::make_shared<QJsonArray>();
    auto pages = std::make_shared<int>(0);
    // Each page's reply holds the next step; nothing holds it once no reply is waiting (a
    // client deleted half way leaves nothing behind).
    auto step = std::make_shared<std::function<void(const QString&)>>();
    std::weak_ptr<std::function<void(const QString&)>> weak = step;
    QPointer<Client> self(this);
    *step = [self, all, pages, weak, done, maxPages](const QString& url) {
        const auto step = weak.lock();
        if (!self || !step) return;
        QNetworkReply* reply = self->start("GET", url, QByteArray());
        connect(reply, &QNetworkReply::finished, self, [self, reply, url, all, pages, step, done, maxPages] {
            if (!self) return;
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            QByteArray link = reply->rawHeader("Link");
            if (status == 304 && self->cache_.contains(url)) link = self->cache_.value(url).link;
            self->finish(reply, url, true, [self, url, link, all, pages, step, done, maxPages](const QJsonValue& json, const Error& error) {
                if (!error.ok()) {
                    done({}, error);
                    return;
                }
                for (const QJsonValue& v : json.toArray()) all->append(v);
                const QString next = nextPage(link);
                if (!next.isEmpty() && ++*pages < maxPages) {
                    (*step)(next);
                    return;
                }
                done(*all, {});
            });
        });
    };
    QString first = urlOf(path);
    if (!first.contains(QLatin1String("per_page="))) first += (first.contains(u'?') ? u'&' : u'?') + QStringLiteral("per_page=100");
    (*step)(first);
}

void Client::send(const QByteArray& verb, const QString& path, const QJsonObject& body, Done done) {
    const QString url = urlOf(path);
    QNetworkReply* reply = start(verb, url, QJsonDocument(body).toJson(QJsonDocument::Compact));
    QPointer<Client> self(this);
    connect(reply, &QNetworkReply::finished, this, [self, reply, url, done] {
        if (self) self->finish(reply, url, false, done);
    });
}

void Client::getText(const QString& path, TextDone done) {
    const QString url = urlOf(path);
    // By hand: the token goes to GitHub only.
    QNetworkReply* reply = start("GET", url, QByteArray(), {}, false);
    QPointer<Client> self(this);
    connect(reply, &QNetworkReply::finished, this, [self, reply, url, done] {
        reply->deleteLater();
        if (!self) return;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray body = reply->readAll();
        if (status >= 200 && status < 300) return done(body, {});
        const QUrl to = reply->url().resolved(QUrl(QString::fromUtf8(reply->rawHeader("Location"))));
        if (status < 300 || status >= 400 || !to.isValid() || to.isEmpty()) {
            const QString networkError = status == 0 ? reply->errorString() : QString();
            return done({}, Error{status, explain(status, body, networkError)});
        }
        // The signed address needs nothing else, and must not get the token.
        QNetworkRequest request{to};
        request.setRawHeader("User-Agent", "PlumaCode");
        request.setTransferTimeout(60000);
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
        ++self->requests_;
        QNetworkReply* second = self->network_->get(request);
        connect(second, &QNetworkReply::finished, self, [second, done] {
            second->deleteLater();
            const int status = second->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const QByteArray body = second->readAll();
            if (status >= 200 && status < 300) return done(body, {});
            done({}, Error{status, explain(status, body, status == 0 ? second->errorString() : QString())});
        });
    });
}

void Client::graphql(const QString& query, const QJsonObject& variables, Done done) {
    const QString url = testBase().isEmpty() ? repo_.graphqlUrl() : testBase() + QStringLiteral("/graphql");
    QJsonObject body{{QStringLiteral("query"), query}, {QStringLiteral("variables"), variables}};
    QNetworkReply* reply = start("POST", url, QJsonDocument(body).toJson(QJsonDocument::Compact));
    QPointer<Client> self(this);
    connect(reply, &QNetworkReply::finished, this, [self, reply, url, done] {
        if (!self) return;
        self->finish(reply, url, false, [done](const QJsonValue& json, const Error& error) {
            if (!error.ok()) {
                done({}, error);
                return;
            }
            const QJsonArray errors = json.toObject().value(u"errors").toArray();
            if (!errors.isEmpty()) {
                done({}, Error{200, errors.first().toObject().value(u"message").toString()});
                return;
            }
            done(json.toObject().value(u"data"), {});
        });
    });
}

QString explain(int status, const QByteArray& body, const QString& networkError) {
    if (status == 0)
        return QCoreApplication::translate("github", "GitHub could not be reached: %1").arg(networkError.isEmpty() ? QCoreApplication::translate("github", "no answer") : networkError);
    const QJsonObject json = QJsonDocument::fromJson(body).object();
    QString message = json.value(u"message").toString();
    QStringList details;
    for (const QJsonValue& e : json.value(u"errors").toArray()) {
        const QJsonObject o = e.toObject();
        if (o.value(u"message").isString()) details << o.value(u"message").toString();
        else if (e.isString()) details << e.toString();
        else if (o.value(u"code").toString() == QLatin1String("already_exists")) details << QCoreApplication::translate("github", "it already exists");
        else if (o.value(u"code").isString()) details << o.value(u"field").toString() + u' ' + o.value(u"code").toString();
    }
    if (!details.isEmpty()) message += QStringLiteral(": ") + details.join(QStringLiteral("; "));
    switch (status) {
    case 401: return QCoreApplication::translate("github", "GitHub did not accept the token (it may have expired or been revoked). Sign in again.");
    case 403:
        if (message.contains(QLatin1String("rate limit"), Qt::CaseInsensitive))
            return QCoreApplication::translate("github", "Too many requests to GitHub for now; try again in a while.");
        if (message.contains(QLatin1String("SAML"), Qt::CaseInsensitive))
            return QCoreApplication::translate("github", "The organization asks to authorize the token for its single sign-on (SAML) on GitHub: %1").arg(message);
        return QCoreApplication::translate("github", "GitHub does not allow it: %1").arg(message);
    case 404: return QCoreApplication::translate("github", "GitHub did not find it, or the token cannot see this repository (a private one needs the \"repo\" scope).");
    case 405:
    case 409:
    case 422: return message.isEmpty() ? QCoreApplication::translate("github", "GitHub turned it down.") : message;
    default: break;
    }
    if (status >= 500) return QCoreApplication::translate("github", "GitHub had an error (%1); try again in a while.").arg(status);
    return message.isEmpty() ? QCoreApplication::translate("github", "GitHub answered %1.").arg(status) : message;
}

}  // namespace plumacode::github

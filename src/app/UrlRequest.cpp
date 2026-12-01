// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "app/UrlRequest.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QUrl>
#include <QUrlQuery>

namespace {

// The canonical path of `path`, or an empty string if it is not usable.
QString canonical(const QString& path) {
    if (path.isEmpty() || path.toUtf8().size() > UrlRequest::maxPathBytes) return {};
    if (path.contains(QChar(0))) return {};
    if (!QDir::isAbsolutePath(path)) return {};
    return QFileInfo(path).canonicalFilePath();  // empty if it does not exist
}

}  // namespace

bool UrlRequest::isPlumaUrl(const QUrl& url) {
    return url.scheme().compare(QLatin1String("plumacode"), Qt::CaseInsensitive) == 0;
}

UrlRequest UrlRequest::parse(const QUrl& url) {
    UrlRequest request;
    if (!isPlumaUrl(url) || !url.isValid()) {
        request.error = QCoreApplication::translate("UrlRequest", "Not a plumacode:// URL.");
        return request;
    }
    const QList<std::pair<QString, QString>> items =
        QUrlQuery(url).queryItems(QUrl::FullyDecoded);
    if (items.size() > maxParameters) {
        request.error = QCoreApplication::translate("UrlRequest", "Too many parameters.");
        return request;
    }
    const QString action = url.host().toLower();
    if (action == QLatin1String("open")) {
        for (const auto& [key, value] : items) {
            if (key != QLatin1String("path")) continue;
            const QString path = canonical(value);
            if (!path.isEmpty() && !request.paths.contains(path)) request.paths.append(path);
        }
        if (request.paths.isEmpty()) {
            request.error = QCoreApplication::translate("UrlRequest", "Nothing to open.");
            return request;
        }
        request.action = Action::Open;
    } else if (action == QLatin1String("new-file")) {
        for (const auto& [key, value] : items) {
            if (key != QLatin1String("dir")) continue;
            request.dir = canonical(value);
            break;
        }
        if (request.dir.isEmpty() || !QFileInfo(request.dir).isDir()) {
            request.dir.clear();
            request.error = QCoreApplication::translate("UrlRequest", "The folder does not exist.");
            return request;
        }
        request.action = Action::NewFile;
    } else {
        request.error = QCoreApplication::translate("UrlRequest", "Unknown action.");
    }
    return request;
}

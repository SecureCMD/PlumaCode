// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "markdown/MdImages.h"

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QImageReader>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPainter>
#include <QSvgRenderer>

#include "fs/FileSystem.h"
#include "fs/Paths.h"

namespace plumamd {

namespace {

constexpr qint64 kMaxFileBytes = 64ll * 1024 * 1024;    // larger files are not images we show
constexpr qint64 kMaxRemoteBytes = 20ll * 1024 * 1024;

bool isRemote(const QUrl& url) {
    return url.scheme() == u"http" || url.scheme() == u"https";
}

bool isSvg(const QString& name, const QByteArray& data) {
    if (name.endsWith(QLatin1String(".svg"), Qt::CaseInsensitive) ||
        name.endsWith(QLatin1String(".svgz"), Qt::CaseInsensitive))
        return true;
    const QByteArray head = data.left(512).trimmed();
    return head.startsWith("<svg") || (head.startsWith("<?xml") && head.contains("<svg"));
}

}  // namespace

ImageStore::ImageStore(QObject* parent) : QObject(parent) {
    pool_.setMaxThreadCount(2);
    fetcher_ = [this](const QUrl& url, std::function<void(QByteArray, QString)> done) {
        defaultFetch(url, std::move(done));
    };
}

ImageStore::~ImageStore() {
    // No decoding task may outlive the store: they post their results to it.
    pool_.clear();
    pool_.waitForDone();
}

void ImageStore::setBaseDirectory(const QString& dir) {
    if (dir == baseDir_) return;
    baseDir_ = dir;
    // Relative links now point elsewhere.
    for (auto it = slots_.begin(); it != slots_.end();) {
        if (QUrl(it.key()).isRelative()) {
            used_ -= it->bytes;
            it = slots_.erase(it);
        } else {
            ++it;
        }
    }
}

void ImageStore::setRemoteAllowed(bool allowed) {
    if (allowed == remoteAllowed_) return;
    remoteAllowed_ = allowed;
    // Blocked entries can be requested again.
    QStringList blocked;
    for (auto it = slots_.begin(); it != slots_.end();) {
        if (it->entry.state == State::Blocked) {
            blocked.append(it.key());
            it = slots_.erase(it);
        } else {
            ++it;
        }
    }
    for (const QString& url : blocked) emit changed(url);
}

void ImageStore::waitForIdle() {
    pool_.waitForDone();
}

const ImageStore::Entry& ImageStore::request(const QString& url) {
    auto it = slots_.find(url);
    if (it != slots_.end()) {
        it->lastUse = ++clock_;
        return it->entry;
    }
    Slot& slot = slots_[url];
    slot.lastUse = ++clock_;

    const QUrl parsed(url);
    if (isRemote(parsed)) {
        if (!remoteAllowed_) {
            slot.entry.state = State::Blocked;  // MD-07: no connection without permission
        } else {
            startRemote(url, parsed);
        }
        return slots_[url].entry;
    }
    // R-20: the images of a document on a server come through its connection.
    if (plumacode::paths::isRemote(baseDir_) && (parsed.scheme().isEmpty() || parsed.scheme().size() == 1) &&
        !url.startsWith(u'/')) {
        startServer(url, plumacode::paths::absolute(baseDir_ + u'/' + QUrl::fromPercentEncoding(url.toUtf8())));
        return slots_[url].entry;
    }
    QString path;
    if (parsed.isLocalFile())
        path = parsed.toLocalFile();
    else if (parsed.scheme().isEmpty() || parsed.scheme().size() == 1)  // relative, or "C:/…"
        path = QDir(baseDir_).absoluteFilePath(QUrl::fromPercentEncoding(url.toUtf8()));
    if (path.isEmpty()) {
        slot.entry.state = State::Failed;
        slot.entry.error = tr("Unsupported image location");
        return slot.entry;
    }
    startLocal(url, path);
    return slots_[url].entry;
}

void ImageStore::startLocal(const QString& url, const QString& path) {
    pool_.start([this, url, path] {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            const QString error = tr("Image not found: %1").arg(url);  // as written in the document
            QMetaObject::invokeMethod(this, [this, url, error] { finish(url, {}, error); }, Qt::QueuedConnection);
            return;
        }
        if (file.size() > kMaxFileBytes) {
            const QString error = tr("Image too large");
            QMetaObject::invokeMethod(this, [this, url, error] { finish(url, {}, error); }, Qt::QueuedConnection);
            return;
        }
        const QByteArray data = file.readAll();
        decode(url, data, isSvg(path, data));
    });
}

void ImageStore::startServer(const QString& url, const QString& path) {
    plumacode::FileSystem::forPath(path)->readFile(
        path, this, {}, [this, url, path](QByteArray data, plumacode::FileInfo info, plumacode::FileResult result) {
            if (!result.ok()) {
                finish(url, {}, result.code == plumacode::FileResult::NotFound ? tr("Image not found: %1").arg(url) : result.message);
                return;
            }
            if (info.size > kMaxFileBytes || data.size() > kMaxFileBytes) {
                finish(url, {}, tr("Image too large"));
                return;
            }
            pool_.start([this, url, path, data] { decode(url, data, isSvg(path, data)); });
        });
}

void ImageStore::startRemote(const QString& url, const QUrl& remote) {
    ++remoteRequests_;
    fetcher_(remote, [this, url, name = remote.path()](QByteArray data, QString error) {
        if (!error.isEmpty()) {
            finish(url, {}, error);
            return;
        }
        pool_.start([this, url, name, data] { decode(url, data, isSvg(name, data)); });
    });
}

// Runs on a pool thread.
void ImageStore::decode(const QString& url, QByteArray data, bool svg) {
    QImage image;
    QString error;
    if (svg) {
        QSvgRenderer renderer(data);
        if (renderer.isValid()) {
            QSize size = renderer.defaultSize();
            if (size.isEmpty()) size = QSize(300, 150);
            // Rendered at twice its size so that it stays sharp on high-DPI screens.
            const qreal scale = std::min<qreal>(2.0, qreal(maxWidth_) / size.width());
            image = QImage((QSizeF(size) * scale).toSize(), QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            QPainter painter(&image);
            renderer.render(&painter);
            painter.end();
            image.setDevicePixelRatio(scale);
        } else {
            error = tr("Invalid SVG image");
        }
    } else {
        QBuffer buffer(&data);
        QImageReader reader(&buffer);
        reader.setAutoTransform(true);  // EXIF orientation
        const QSize size = reader.size();
        if (size.width() > maxWidth_) reader.setScaledSize(size.scaled(maxWidth_, maxWidth_ * 64, Qt::KeepAspectRatio));
        if (!reader.read(&image)) error = tr("Unsupported image: %1").arg(reader.errorString());
        // A downscaled image keeps its natural size in device-independent pixels.
        if (!image.isNull() && size.width() > image.width()) image.setDevicePixelRatio(qreal(image.width()) / size.width());
    }
    QMetaObject::invokeMethod(this, [this, url, image, error] { finish(url, image, error); }, Qt::QueuedConnection);
}

void ImageStore::finish(const QString& url, QImage image, const QString& error) {
    auto it = slots_.find(url);
    if (it == slots_.end()) return;  // dropped meanwhile (base directory changed)
    if (image.isNull()) {
        it->entry.state = State::Failed;
        it->entry.error = error.isEmpty() ? tr("Cannot read the image") : error;
    } else {
        it->entry.state = State::Ready;
        it->entry.image = image;
        it->bytes = image.sizeInBytes();
        used_ += it->bytes;
        it->lastUse = ++clock_;
        evict();
    }
    emit changed(url);
}

// Drops the least recently used decoded images until the cache fits its budget. The newest
// image always stays, even if it alone exceeds the budget.
void ImageStore::evict() {
    while (used_ > budget_) {
        auto oldest = slots_.end();
        quint64 newest = 0;
        for (auto it = slots_.begin(); it != slots_.end(); ++it) {
            newest = std::max(newest, it->lastUse);
            if (it->entry.state == State::Ready && (oldest == slots_.end() || it->lastUse < oldest->lastUse))
                oldest = it;
        }
        if (oldest == slots_.end() || oldest->lastUse == newest) break;
        used_ -= oldest->bytes;
        slots_.erase(oldest);
    }
}

void ImageStore::defaultFetch(const QUrl& url, std::function<void(QByteArray, QString)> done) {
    if (!network_) network_ = new QNetworkAccessManager(this);
    QNetworkRequest request(url);
    request.setTransferTimeout(30000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    QNetworkReply* reply = network_->get(request);
    connect(reply, &QNetworkReply::downloadProgress, reply, [reply](qint64 received, qint64) {
        if (received > kMaxRemoteBytes) reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [reply, done = std::move(done)] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError)
            done({}, reply->errorString());
        else
            done(reply->readAll(), {});
    });
}

}  // namespace plumamd

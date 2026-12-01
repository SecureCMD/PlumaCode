// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Images of a Markdown document: decoded off the GUI thread, kept in an LRU cache with a memory
// budget, and never fetched from the network without the user's permission (MD-07).

#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QImage>
#include <QObject>
#include <QString>
#include <QThreadPool>
#include <QUrl>

#include <atomic>
#include <functional>

class QNetworkAccessManager;

namespace plumamd {

class ImageStore : public QObject {
    Q_OBJECT

public:
    enum class State {
        Loading,  // being read or decoded
        Ready,    // `image` is valid
        Failed,   // missing file, unreadable or unsupported data
        Blocked,  // remote image, and remote images are not allowed
    };
    struct Entry {
        State state = State::Loading;
        QImage image;
        QString error;
    };

    // Delivers the body of a remote resource, or an error. Replaceable in tests.
    using Fetcher = std::function<void(const QUrl& url, std::function<void(QByteArray data, QString error)> done)>;

    explicit ImageStore(QObject* parent = nullptr);
    ~ImageStore() override;

    void setBaseDirectory(const QString& dir);
    void setBudget(qint64 bytes) { budget_ = bytes; }
    qint64 budget() const { return budget_; }
    qint64 bytesUsed() const { return used_; }
    // Images are decoded at most this wide (device pixels).
    void setMaxWidth(int pixels) { maxWidth_ = pixels; }

    // MD-19: SVGs with light and dark styles are drawn for this appearance; a change draws
    // them again.
    void setDark(bool dark);

    // Remote images (http, https) are only fetched after this is enabled.
    void setRemoteAllowed(bool allowed);
    bool remoteAllowed() const { return remoteAllowed_; }
    void setFetcher(Fetcher fetcher) { fetcher_ = std::move(fetcher); }
    // Number of remote requests started (to prove that none happen without permission).
    int remoteRequests() const { return remoteRequests_; }

    // State of the image at `url` (a Markdown link destination). Starts loading it if needed;
    // the result arrives later through changed(url).
    const Entry& request(const QString& url);
    // Blocks until no decoding is in progress (tests).
    void waitForIdle();

signals:
    void changed(const QString& url);

private:
    struct Slot {
        Entry entry;
        quint64 lastUse = 0;
        qint64 bytes = 0;
        bool themed = false;  // an SVG that looks different light and dark
        // A local file: read again when it changes on disk (checked at most once a second).
        QString path;
        qint64 modified = -1;
        qint64 size = -1;
        qint64 checked = 0;
    };

    void startLocal(const QString& url, const QString& path);
    void startServer(const QString& url, const QString& path);
    void startRemote(const QString& url, const QUrl& remote);
    void decode(const QString& url, QByteArray data, bool svg);
    void finish(const QString& url, QImage image, const QString& error, bool themed = false);
    // Whether the file of a local slot changed since it was read (and takes its new stamp).
    bool changedOnDisk(Slot& slot);
    void evict();
    void defaultFetch(const QUrl& url, std::function<void(QByteArray, QString)> done);

    QString baseDir_;
    qint64 budget_ = 64ll * 1024 * 1024;
    qint64 used_ = 0;
    int maxWidth_ = 1600;
    bool remoteAllowed_ = false;
    std::atomic<bool> dark_{false};
    QElapsedTimer sinceStart_;
    int remoteRequests_ = 0;
    quint64 clock_ = 0;
    QHash<QString, Slot> slots_;
    QThreadPool pool_;
    Fetcher fetcher_;
    QNetworkAccessManager* network_ = nullptr;  // created on the first allowed remote request
};

}  // namespace plumamd

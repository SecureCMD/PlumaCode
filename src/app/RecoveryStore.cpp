// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "app/RecoveryStore.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTimer>
#include <QUuid>

#include <algorithm>

#include "editor/EditorView.h"
#include "fs/FileSystem.h"
#include "ui/DocumentTab.h"

namespace {

bool writeAtomically(const QString& path, const QByteArray& bytes) {
    QString error;
    return plumacode::writeAtomically(path, bytes, &error);  // in pieces (JS-04: over 2 GB)
}

// JS-04: a document this large is copied (on the GUI thread) and written at most once a
// minute; a smaller one a second after a change, as before.
constexpr qint64 kLargeDocument = qint64(256) << 20;
constexpr qint64 kLargeEveryMs = 60000;

QJsonObject describe(const DocumentTab* tab) {
    const plumacode::TextFormat& f = tab->format();
    const DocumentTab::DiskStamp stamp = tab->diskStamp();
    const auto* window = qobject_cast<const MainWindow*>(tab->window());
    return QJsonObject{
        {QStringLiteral("path"), tab->path()},
        {QStringLiteral("windowFolder"), window ? window->folder() : QString()},
        {QStringLiteral("encoding"), int(f.encoding)},
        {QStringLiteral("lineEnding"), int(f.lineEnding)},
        {QStringLiteral("mixedLineEndings"), f.mixedLineEndings},
        {QStringLiteral("language"), tab->language().name},
        {QStringLiteral("hex"), tab->isHexView()},
        {QStringLiteral("diskExists"), stamp.exists},
        {QStringLiteral("diskSize"), stamp.size},
        // Milliseconds for versions before 0.4; nanoseconds, as servers give them, since.
        {QStringLiteral("diskModified"), stamp.exists ? stamp.modified / 1000000 : qint64(-1)},
        {QStringLiteral("diskModifiedNs"), stamp.exists ? stamp.modified : qint64(-1)},
    };
}

std::optional<MainWindow::RecoveredDocument> readEntry(const QDir& session, const QString& id) {
    QFile meta(session.filePath(id + QStringLiteral(".json")));
    QFile text(session.filePath(id + QStringLiteral(".txt")));
    if (!meta.open(QIODevice::ReadOnly) || !text.open(QIODevice::ReadOnly)) return std::nullopt;
    const QJsonObject o = QJsonDocument::fromJson(meta.readAll()).object();
    if (o.isEmpty()) return std::nullopt;
    MainWindow::RecoveredDocument doc;
    doc.path = o.value(QStringLiteral("path")).toString();
    doc.windowFolder = o.value(QStringLiteral("windowFolder")).toString();
    doc.format.encoding = plumacode::Encoding(std::clamp(o.value(QStringLiteral("encoding")).toInt(), 0, 4));
    doc.format.lineEnding = plumacode::LineEnding(std::clamp(o.value(QStringLiteral("lineEnding")).toInt(), 0, 2));
    doc.format.mixedLineEndings = o.value(QStringLiteral("mixedLineEndings")).toBool();
    doc.language = o.value(QStringLiteral("language")).toString();
    doc.stamp.exists = o.value(QStringLiteral("diskExists")).toBool();
    doc.stamp.size = o.value(QStringLiteral("diskSize")).toInteger(-1);
    const qint64 ns = o.value(QStringLiteral("diskModifiedNs")).toInteger(-1);
    const qint64 ms = o.value(QStringLiteral("diskModified")).toInteger(-1);
    doc.stamp.modified = ns >= 0 ? ns : ms >= 0 ? ms * 1000000 : 0;
    doc.text = text.readAll();
    doc.hex = o.value(QStringLiteral("hex")).toBool();
    return doc;
}

}  // namespace

RecoveryStore::RecoveryStore(const QString& root, QObject* parent) : QObject(parent), root_(root) {
    writer_.setMaxThreadCount(1);
    timer_ = new QTimer(this);
    timer_->setSingleShot(true);
    connect(timer_, &QTimer::timeout, this, &RecoveryStore::writeDue);
}

RecoveryStore::~RecoveryStore() {
    writer_.waitForDone();
    // Normal exit: every document was saved, discarded or closed, so nothing is left to keep.
    if (lock_ && tracked_.isEmpty()) {
        lock_->unlock();
        QDir(session_).removeRecursively();
    }
}

QString RecoveryStore::defaultRoot() {
    // GenericDataLocation + "PlumaCode" rather than AppDataLocation, which would nest the
    // organization and application names (".../PlumaCode/PlumaCode").
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) +
           QStringLiteral("/PlumaCode/Recovery");
}

bool RecoveryStore::open() {
    session_ = QDir(root_).filePath(QUuid::createUuid().toString(QUuid::WithoutBraces));
    if (!QDir().mkpath(session_)) return false;
    lock_ = std::make_unique<QLockFile>(QDir(session_).filePath(QStringLiteral("lock")));
    lock_->setStaleLockTime(0);  // stale only when its process is gone, however old
    if (!lock_->tryLock(0)) {
        lock_.reset();
        return false;
    }
    return true;
}

void RecoveryStore::setDelays(int quietMs, int maxMs) {
    quietMs_ = quietMs;
    maxMs_ = maxMs;
}

void RecoveryStore::watch(MainWindow* window) {
    for (DocumentTab* tab : window->documents()) track(tab);
    connect(window, &MainWindow::documentAdded, this, &RecoveryStore::track);
}

void RecoveryStore::track(DocumentTab* tab) {
    if (tracked_.contains(tab)) return;
    tracked_.insert(tab, {QString::number(nextId_++), false});
    connect(tab, &DocumentTab::contentChanged, this, [this, tab] { changed(tab); });
    connect(tab, &DocumentTab::modifiedChanged, this, [this, tab] { changed(tab); });
    connect(tab, &DocumentTab::formatChanged, this, [this, tab] { changed(tab); });
    // A closed document was saved or discarded on purpose: its copy goes.
    connect(tab, &QObject::destroyed, this, [this, tab] {
        const Tracked tracked = tracked_.take(tab);
        dirty_.remove(tab);
        if (tracked.backedUp) remove(tracked.id);
    });
}

void RecoveryStore::changed(DocumentTab* tab) {
    if (!lock_) return;
    dirty_.insert(tab);
    if (!timer_->isActive()) firstDirty_.start();
    // One second after the last change, but never more than five after the first one.
    const qint64 left = std::max<qint64>(0, maxMs_ - firstDirty_.elapsed());
    timer_->start(int(std::min<qint64>(quietMs_, left)));
}

void RecoveryStore::writeDue() {
    const QSet<DocumentTab*> dirty = std::exchange(dirty_, {});
    for (DocumentTab* tab : dirty) backup(tab);
}

void RecoveryStore::backup(DocumentTab* tab) {
    auto it = tracked_.find(tab);
    if (it == tracked_.end()) return;
    // JS-05: a document in the large file view is not read whole for a copy, unless it holds
    // its text in memory (JS-06).
    const bool large = tab->isLargeView();
    if (!tab->isModified() || tab->isLoading() || (large && !tab->holdsLargeTextInMemory())) {
        if (it->backedUp) remove(it->id);
        it->backedUp = false;
        return;
    }
    if (tab->contentSize() >= kLargeDocument && it->lastWrite.isValid() && it->lastWrite.elapsed() < kLargeEveryMs) {
        dirty_.insert(tab);
        if (!timer_->isActive()) timer_->start(int(kLargeEveryMs - it->lastWrite.elapsed()));
        return;
    }
    it->lastWrite.start();
    it->backedUp = true;
    const QDir session(session_);
    const QString textPath = session.filePath(it->id + QStringLiteral(".txt"));
    const QString metaPath = session.filePath(it->id + QStringLiteral(".json"));
    const QByteArray meta = QJsonDocument(describe(tab)).toJson(QJsonDocument::Compact);
    QByteArray text = large ? tab->largeTextInMemory().value_or(QByteArray()) : tab->content();  // a snapshot; the disk work is done off the GUI thread
    writer_.start([this, textPath, metaPath, meta, text = std::move(text)] {
        // The text first: a copy is only recovered when its description exists.
        if (writeAtomically(textPath, text)) writeAtomically(metaPath, meta);
        QMetaObject::invokeMethod(this, &RecoveryStore::written, Qt::QueuedConnection);
    });
}

void RecoveryStore::remove(const QString& id) {
    const QDir session(session_);
    const QString textPath = session.filePath(id + QStringLiteral(".txt"));
    const QString metaPath = session.filePath(id + QStringLiteral(".json"));
    writer_.start([this, textPath, metaPath] {
        QFile::remove(metaPath);
        QFile::remove(textPath);
        QMetaObject::invokeMethod(this, &RecoveryStore::written, Qt::QueuedConnection);
    });
}

void RecoveryStore::flush() {
    timer_->stop();
    writeDue();
    writer_.waitForDone();
}

int RecoveryStore::recoverInto(MainWindow* window) {
    return recoverInto([window](const QString&) { return window; });
}

int RecoveryStore::recoverInto(const std::function<MainWindow*(const QString& windowFolder)>& windowFor) {
    if (!lock_) return 0;
    QList<MainWindow::RecoveredDocument> recovered;
    QStringList orphanedSessions;
    QList<std::shared_ptr<QLockFile>> held;
    const QDir root(root_);
    for (const QString& name : root.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        const QString path = root.filePath(name);
        if (path == session_) continue;
        auto lock = std::make_shared<QLockFile>(QDir(path).filePath(QStringLiteral("lock")));
        lock->setStaleLockTime(0);
        if (!lock->tryLock(0)) continue;  // another PlumaCode is running with it
        held.append(lock);
        orphanedSessions.append(path);
        const QDir session(path);
        QStringList ids = session.entryList({QStringLiteral("*.json")}, QDir::Files);
        std::sort(ids.begin(), ids.end(), [](const QString& a, const QString& b) {
            return a.section(u'.', 0, 0).toInt() < b.section(u'.', 0, 0).toInt();  // tab order
        });
        for (const QString& file : ids)
            if (auto doc = readEntry(session, file.section(u'.', 0, 0))) recovered.append(std::move(*doc));
    }
    if (!recovered.isEmpty()) {
        // WS-08: each document back in the window of its folder, in order.
        QList<std::pair<MainWindow*, QList<MainWindow::RecoveredDocument>>> byWindow;
        for (MainWindow::RecoveredDocument& doc : recovered) {
            MainWindow* window = windowFor(doc.windowFolder);
            if (!window) continue;
            auto it = std::find_if(byWindow.begin(), byWindow.end(), [window](const auto& e) { return e.first == window; });
            if (it == byWindow.end()) byWindow.append({window, {std::move(doc)}});
            else it->second.append(std::move(doc));
        }
        for (const auto& [window, docs] : byWindow) window->restoreDocuments(docs);
        flush();  // safe in this session before the old copies go
    }
    for (int i = 0; i < orphanedSessions.size(); ++i) {
        held[i]->unlock();
        QDir(orphanedSessions[i]).removeRecursively();
    }
    return int(recovered.size());
}

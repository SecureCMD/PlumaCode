// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "remote/RemoteFileSystem.h"

#include <QCoreApplication>
#include <QHash>
#include <QMap>
#include <QTimer>

#include <memory>

#include "remote/Connection.h"
#include "remote/RemotePath.h"

namespace plumacode::remote {

namespace protocol = shared::protocol;

namespace {

QString text(std::string_view s) {
    return QString::fromUtf8(s.data(), qsizetype(s.size()));
}

FileResult resultOf(std::string_view errorPayload) {
    protocol::Reader r(errorPayload);
    const uint32_t code = r.u32();
    const QString message = text(r.str());
    FileResult::Code mapped = FileResult::Other;
    if (code == Connection::kLost) mapped = FileResult::Disconnected;
    else if (code == uint32_t(protocol::ErrorCode::NotFound)) mapped = FileResult::NotFound;
    else if (code == uint32_t(protocol::ErrorCode::Exists)) mapped = FileResult::Exists;
    else if (code == uint32_t(protocol::ErrorCode::Denied)) mapped = FileResult::Denied;
    else if (code == uint32_t(protocol::ErrorCode::NoSpace)) mapped = FileResult::NoSpace;
    else if (code == uint32_t(protocol::ErrorCode::Conflict)) mapped = FileResult::Conflict;
    return FileResult::failed(mapped, message);
}

FileInfo infoOf(const protocol::FileStat& s) {
    return FileInfo{true, s.kind == protocol::Kind::Folder, qint64(s.size), s.modified};
}

// A file missing when it was read is expected to be missing still: the agent compares only
// the size and modification time, which are 0 for a missing file.
protocol::FileStat statOf(const FileInfo& info) {
    if (!info.exists) return {protocol::Kind::Other, 0, 0};
    return {info.isDir ? protocol::Kind::Folder : protocol::Kind::File, uint64_t(std::max<qint64>(0, info.size)),
            info.modified};
}

// R-15 over the connection: Watch and Unwatch requests, counted here too so that everything is
// watched again after a reconnection (and reported as changed: it may have, meanwhile).
class RemoteWatcher : public FileWatcher {
public:
    RemoteWatcher(Connection* connection, QObject* parent) : FileWatcher(parent), connection_(connection) {
        connect(connection_, &Connection::changed, this, [this](protocol::EventKind kind, const QString& serverPath) {
            const QString path = join(connection_->destination(), serverPath);
            if (kind == protocol::EventKind::FileChanged && files_.contains(path)) emit fileChanged(path);
            if (kind == protocol::EventKind::FolderChanged && dirs_.contains(path)) emit directoryChanged(path);
        });
        // What was added while disconnected is watched once connected; after a reconnection,
        // everything is watched again and reported as changed, as it may have meanwhile.
        connect(connection_, &Connection::connected, this, [this] {
            for (const QString& path : std::as_const(files_)) send(protocol::Watch, protocol::EventKind::FileChanged, path);
            for (auto it = dirs_.cbegin(); it != dirs_.cend(); ++it)
                send(protocol::Watch, protocol::EventKind::FolderChanged, it.key());
            if (wasConnected_) {
                for (const QString& path : std::as_const(files_)) emit fileChanged(path);
                for (auto it = dirs_.cbegin(); it != dirs_.cend(); ++it) emit directoryChanged(it.key());
            }
            wasConnected_ = true;
        });
        wasConnected_ = connection_->state() == Connection::State::Connected;
    }
    ~RemoteWatcher() override {
        for (const QString& path : std::as_const(files_)) send(protocol::Unwatch, protocol::EventKind::FileChanged, path);
        for (auto it = dirs_.cbegin(); it != dirs_.cend(); ++it)
            send(protocol::Unwatch, protocol::EventKind::FolderChanged, it.key());
    }

    void setFiles(const QStringList& paths) override {
        for (const QString& path : QStringList(files_))
            if (!paths.contains(path)) {
                files_.removeOne(path);
                send(protocol::Unwatch, protocol::EventKind::FileChanged, path);
            }
        for (const QString& path : paths)
            if (!files_.contains(path)) {
                files_.append(path);
                send(protocol::Watch, protocol::EventKind::FileChanged, path);
            }
    }
    QStringList files() const override { return files_; }

    void addDirectory(const QString& path) override {
        if (dirs_[path]++ == 0) send(protocol::Watch, protocol::EventKind::FolderChanged, path);
    }
    void removeDirectory(const QString& path) override {
        const auto it = dirs_.find(path);
        if (it == dirs_.end() || --*it > 0) return;
        dirs_.erase(it);
        send(protocol::Unwatch, protocol::EventKind::FolderChanged, path);
    }

private:
    // Only while connected: a reconnection watches everything again.
    void send(protocol::Type type, protocol::EventKind kind, const QString& path) {
        const std::optional<RemotePath> remote = parse(path);
        if (!remote || connection_->state() != Connection::State::Connected) return;
        connection_->request(type, protocol::Writer().u8(uint8_t(kind)).str(remote->path.toStdString()).payload(),
                             nullptr, {});
    }

    Connection* connection_;
    QStringList files_;
    QHash<QString, int> dirs_;  // folder → how many times it was added
    bool wasConnected_ = false;
};

}  // namespace

RemoteFileSystem* RemoteFileSystem::of(const QString& destination) {
    static QMap<QString, RemoteFileSystem*> systems;
    RemoteFileSystem*& fs = systems[destination];
    if (!fs) fs = new RemoteFileSystem(Connection::to(destination));  // lives as long as the program
    return fs;
}

RemoteFileSystem::RemoteFileSystem(Connection* connection) : connection_(connection) {}

QString RemoteFileSystem::destination() const {
    return connection_->destination();
}

namespace {

// The server's path of `path`, or nullopt (reported through `fail`, on the event loop) if it is
// not a path of `destination`.
template <typename Fail>
std::optional<std::string> serverPath(const QString& destination, const QString& path, QObject* context, Fail fail) {
    const std::optional<RemotePath> remote = parse(path);
    if (remote && remote->destination == destination) return remote->path.toStdString();
    QTimer::singleShot(0, context ? context : QCoreApplication::instance(),
                       [fail, path] { fail(FileResult::failed(FileResult::Other, QCoreApplication::translate("RemoteFileSystem", "Not a path on this server: ") + path)); });
    return std::nullopt;
}

}  // namespace

void RemoteFileSystem::listDirectory(const QString& path, QObject* context, EntriesCallback done) {
    const auto where = serverPath(destination(), path, context, [done](const FileResult& r) { done({}, r.message); });
    if (!where) return;
    auto entries = std::make_shared<QList<FileEntry>>();
    connection_->request(protocol::ListDirectory, protocol::Writer().str(*where).payload(), context,
                         [entries, done](protocol::Type type, std::string_view payload) {
                             protocol::Reader r(payload);
                             if (type == protocol::Entries) {
                                 for (uint32_t n = r.u32(); r.ok() && n > 0; --n) {
                                     const QString name = text(r.str());
                                     const bool isDir = r.u8() != 0;
                                     if (r.ok()) entries->append({name, isDir});
                                 }
                             } else if (type == protocol::Done) {
                                 done(std::move(*entries), {});
                             } else if (type == protocol::Error) {
                                 done({}, resultOf(payload).message);
                             }
                         });
}

void RemoteFileSystem::listFiles(const QString& root, const FolderFilter& filter, const Cancel& cancel,
                                 QObject* context, FilesCallback some, FilesCallback done) {
    // On failure the index stays empty: FilesCallback has no error to give.
    const auto where = serverPath(destination(), root, context, [done, cancel](const FileResult&) {
        if (!cancel->load()) done({});
    });
    if (!where) return;
    auto files = std::make_shared<QStringList>();
    // The agent stops when asked; the flag is looked at as replies come and a few times a second.
    auto* watch = new QTimer(connection_);
    watch->setInterval(100);
    const uint32_t id = connection_->request(
        protocol::ListFiles, protocol::Writer().str(*where).filter(filter.toShared()).payload(), context,
        [files, some, done, cancel, watch](protocol::Type type, std::string_view payload) {
            protocol::Reader r(payload);
            if (type == protocol::Paths) {
                const qsizetype before = files->size();
                for (uint32_t n = r.u32(); r.ok() && n > 0; --n) {
                    const QString file = text(r.str());
                    if (r.ok()) files->append(file);
                }
                if (some && !cancel->load() && files->size() > before) some(files->mid(before));
                return;
            }
            watch->deleteLater();
            if (cancel->load()) return;
            done(type == protocol::Done ? std::move(*files) : QStringList());
        });
    connect(watch, &QTimer::timeout, connection_, [this, id, cancel, watch] {
        if (!cancel->load()) return;
        watch->stop();
        connection_->cancel(id);
    });
    // A context destroyed meanwhile drops the reply: then nobody deletes the timer above.
    if (context) connect(context, &QObject::destroyed, watch, [this, id, watch] {
        connection_->cancel(id);
        connection_->forget(id);
        watch->deleteLater();
    });
    watch->start();
}

FileWatcher* RemoteFileSystem::createWatcher(QObject* parent) {
    return new RemoteWatcher(connection_, parent);
}

void RemoteFileSystem::stat(const QString& path, QObject* context, StatCallback done) {
    const auto where = serverPath(destination(), path, context, [done](const FileResult& r) { done({}, r); });
    if (!where) return;
    connection_->request(protocol::Stat, protocol::Writer().str(*where).payload(), context,
                         [done](protocol::Type type, std::string_view payload) {
                             if (type == protocol::StatReply) {
                                 protocol::Reader r(payload);
                                 done(infoOf(r.stat()), {});
                                 return;
                             }
                             const FileResult result = resultOf(payload);
                             if (result.code == FileResult::NotFound) done(FileInfo{}, {});
                             else done({}, result);
                         });
}

void RemoteFileSystem::readFile(const QString& path, QObject* context, ProgressCallback progress, ReadCallback done) {
    const auto where = serverPath(destination(), path, context, [done](const FileResult& r) { done({}, {}, r); });
    if (!where) return;
    struct State {
        QByteArray bytes;
        FileInfo info;
    };
    auto state = std::make_shared<State>();
    connection_->request(protocol::ReadFile, protocol::Writer().str(*where).payload(), context,
                         [state, progress, done](protocol::Type type, std::string_view payload) {
                             switch (type) {
                             case protocol::StatReply: {
                                 protocol::Reader r(payload);
                                 state->info = infoOf(r.stat());
                                 // A hint only, and bounded: the size is the server's word (a sparse
                                 // file says 100 GB), and what arrives is what counts.
                                 state->bytes.reserve(qsizetype(std::clamp<qint64>(state->info.size, 0, 256ll * 1024 * 1024)));
                                 if (progress) progress(0, state->info.size);
                                 break;
                             }
                             case protocol::Data:
                                 state->bytes.append(payload.data(), qsizetype(payload.size()));
                                 if (progress) progress(state->bytes.size(), state->info.size);
                                 break;
                             case protocol::Done:
                                 done(std::move(state->bytes), state->info, {});
                                 break;
                             default:
                                 done({}, {}, resultOf(payload));
                                 break;
                             }
                         });
}

void RemoteFileSystem::readRange(const QString& path, qint64 offset, qint64 length, QObject* context, ReadCallback done) {
    const auto where = serverPath(destination(), path, context, [done](const FileResult& r) { done({}, {}, r); });
    if (!where) return;
    struct State {
        QByteArray bytes;
        FileInfo info;
    };
    auto state = std::make_shared<State>();
    protocol::Writer w;
    w.str(*where).u64(uint64_t(std::max<qint64>(0, offset))).u64(uint64_t(std::clamp<qint64>(length, 0, qint64(protocol::kMaxRange))));
    connection_->request(protocol::ReadRange, w.payload(), context, [state, done](protocol::Type type, std::string_view payload) {
        switch (type) {
        case protocol::StatReply: {
            protocol::Reader r(payload);
            state->info = infoOf(r.stat());
            break;
        }
        case protocol::Data: state->bytes.append(payload.data(), qsizetype(payload.size())); break;
        case protocol::Done: done(std::move(state->bytes), state->info, {}); break;
        default: done({}, {}, resultOf(payload)); break;
        }
    });
}

void RemoteFileSystem::writeFile(const QString& path, const QByteArray& bytes, const std::optional<FileInfo>& expected,
                                 QObject* context, WriteCallback done) {
    const auto where = serverPath(destination(), path, context, [done](const FileResult& r) { done({}, r); });
    if (!where) return;
    // The file goes in one frame, whose length the agent takes up to kMaxFrame (more would end
    // the connection, and over 4 GB the length would wrap and the agent lose its place).
    if (quint64(bytes.size()) + where->size() + 64 > protocol::kMaxFrame) {
        QTimer::singleShot(0, context ? context : QCoreApplication::instance(), [done, path] {
            done({}, FileResult::failed(FileResult::Other,
                                        QCoreApplication::translate("RemoteFileSystem", "Too large to save on the server (over 1 GB): ") + path));
        });
        return;
    }
    protocol::Writer w;
    w.str(*where).u8(expected.has_value()).stat(expected ? statOf(*expected) : protocol::FileStat{});
    w.raw({bytes.constData(), size_t(bytes.size())});
    auto info = std::make_shared<FileInfo>();
    connection_->request(protocol::WriteFile, w.payload(), context,
                         [info, done](protocol::Type type, std::string_view payload) {
                             if (type == protocol::StatReply) {
                                 protocol::Reader r(payload);
                                 *info = infoOf(r.stat());
                             } else if (type == protocol::Done) {
                                 done(*info, {});
                             } else {
                                 done({}, resultOf(payload));
                             }
                         });
}

void RemoteFileSystem::createFile(const QString& path, QObject* context, DoneCallback done) {
    const auto where = serverPath(destination(), path, context, done);
    if (!where) return;
    connection_->request(protocol::CreateFile, protocol::Writer().str(*where).payload(), context,
                         [done](protocol::Type type, std::string_view payload) {
                             done(type == protocol::Done ? FileResult{} : resultOf(payload));
                         });
}

void RemoteFileSystem::makeFolder(const QString& path, QObject* context, DoneCallback done) {
    const auto where = serverPath(destination(), path, context, done);
    if (!where) return;
    connection_->request(protocol::MakeFolder, protocol::Writer().str(*where).payload(), context,
                         [done](protocol::Type type, std::string_view payload) {
                             done(type == protocol::Done ? FileResult{} : resultOf(payload));
                         });
}

void RemoteFileSystem::rename(const QString& from, const QString& to, QObject* context, DoneCallback done) {
    const auto source = serverPath(destination(), from, context, done);
    if (!source) return;
    const auto target = serverPath(destination(), to, context, done);
    if (!target) return;
    connection_->request(protocol::Rename, protocol::Writer().str(*source).str(*target).payload(), context,
                         [done](protocol::Type type, std::string_view payload) {
                             done(type == protocol::Done ? FileResult{} : resultOf(payload));
                         });
}

void RemoteFileSystem::remove(const QString& path, QObject* context, DoneCallback done) {
    const auto where = serverPath(destination(), path, context, done);
    if (!where) return;
    connection_->request(protocol::RemoveTree, protocol::Writer().str(*where).payload(), context,
                         [done](protocol::Type type, std::string_view payload) {
                             done(type == protocol::Done ? FileResult{} : resultOf(payload));
                         });
}

void RemoteFileSystem::copy(const QString& from, const QString& to, QObject* context, DoneCallback done) {
    const auto source = serverPath(destination(), from, context, done);
    if (!source) return;
    const auto target = serverPath(destination(), to, context, done);
    if (!target) return;
    connection_->request(protocol::CopyTree, protocol::Writer().str(*source).str(*target).payload(), context,
                         [done](protocol::Type type, std::string_view payload) {
                             done(type == protocol::Done ? FileResult{} : resultOf(payload));
                         });
}

void RemoteFileSystem::removeFile(const QString& path, QObject* context, DoneCallback done) {
    const auto where = serverPath(destination(), path, context, done);
    if (!where) return;
    connection_->request(protocol::RemoveFile, protocol::Writer().str(*where).payload(), context,
                         [done](protocol::Type type, std::string_view payload) {
                             done(type == protocol::Done ? FileResult{} : resultOf(payload));
                         });
}

}  // namespace plumacode::remote

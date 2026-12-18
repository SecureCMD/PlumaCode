// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "search/FindInFiles.h"

#include <QCoreApplication>
#include <QFile>
#include <QPointer>
#include <QThread>
#include <QThreadPool>

#include <algorithm>
#include <atomic>
#include <cstring>

#include "core/TextFile.h"
#include "fs/Paths.h"
#include "remote/Connection.h"
#include "remote/RemoteFileSystem.h"
#include "remote/RemotePath.h"
#include "shared/Protocol.h"
#include "shared/Search.h"

namespace plumacode {

namespace {

constexpr int kFilesPerTask = 32;

// Background work yields to the interface: on machines with few cores, a thread listing or
// searching tens of thousands of files would otherwise take turns with it.
class LowPriority {
public:
    LowPriority() : thread_(QThread::currentThread()), old_(thread_->priority()) {
        thread_->setPriority(QThread::LowPriority);
    }
    ~LowPriority() { thread_->setPriority(old_ == QThread::InheritPriority ? QThread::NormalPriority : old_); }

private:
    QThread* thread_;
    QThread::Priority old_;
};

// A match at byte `column` of its line, `bytes` long, shown with `text`: the part of the line
// from byte `from` (cut around the match when long), which goes on after it when `more`.
LineMatch describe(QByteArrayView text, qsizetype from, bool more, int number, qsizetype column, qsizetype bytes) {
    const qsizetype at = std::clamp<qsizetype>(column - from, 0, text.size());
    bytes = std::clamp<qsizetype>(bytes, 0, text.size() - at);
    QString before = QString::fromUtf8(text.first(at));
    if (from == 0) {  // indentation says little in a list of results
        qsizetype indent = 0;
        while (indent < before.size() && (before[indent] == u' ' || before[indent] == u'\t')) ++indent;
        before.remove(0, indent);
    }
    const QString match = QString::fromUtf8(text.sliced(at, bytes));
    const QString after = QString::fromUtf8(text.sliced(at + bytes));
    LineMatch m;
    m.line = number;
    m.column = column;
    m.bytes = bytes;
    const QString ellipsis = QStringLiteral("…");
    m.text = (from > 0 ? ellipsis : QString()) + before;
    m.start = int(m.text.size());
    m.length = int(match.size());
    m.text += match + after + (more ? ellipsis : QString());
    return m;
}

LineMatch describe(QByteArrayView line, int number, qsizetype column, qsizetype bytes) {
    // Cut as the remote agent cuts (shared/Protocol.h), so local and remote results read the same.
    const shared::protocol::Cut cut =
        shared::protocol::cutLine({line.data(), size_t(line.size())}, size_t(column), size_t(bytes));
    const qsizetype from = qsizetype(cut.from);
    const qsizetype to = qsizetype(cut.to);
    return describe(line.sliced(from, to - from), from, to < line.size(), number, column, bytes);
}

// The matches of one file, up to `limit`.
QList<LineMatch> searchText(const TextSearch& search, QByteArrayView text, int limit, const std::atomic<bool>* cancel) {
    QList<LineMatch> out;
    for (const shared::LineHit& hit :
         shared::findInText(search.matcher(), {text.data(), size_t(text.size())}, size_t(limit), cancel)) {
        const QByteArrayView line = text.sliced(qsizetype(hit.lineStart), qsizetype(hit.lineEnd - hit.lineStart));
        out.append(describe(line, hit.line, qsizetype(hit.start - hit.lineStart), qsizetype(hit.end - hit.start)));
    }
    return out;
}

}  // namespace

struct FindInFiles::State {
    std::atomic<bool> cancel{false};
    std::atomic<bool> limited{false};
    std::atomic<int> matches{0};
    std::atomic<int> searched{0};
    std::atomic<int> pending{0};
    uint32_t remote = 0;  // the agent's request, for a folder on a server
    remote::Connection* connection = nullptr;
    QString root;
    TextSearch search;
    qint64 maxFileSize = 0;
    int maxMatches = 0;
};

FindInFiles::FindInFiles(QObject* parent) : QObject(parent) {}

FindInFiles::~FindInFiles() {
    stop();
}

void FindInFiles::stop() {
    if (!state_) return;
    state_->cancel = true;
    if (state_->remote && running_) state_->connection->cancel(state_->remote);
}

void FindInFiles::cancel() {
    stop();
    if (running_) {
        running_ = false;
        ++search_;  // what is still on its way is dropped
        emit finished(state_->searched, state_->matches, false);
    }
}

bool FindInFiles::start(const FindInFilesRequest& request, QString* error) {
    TextSearch search;
    if (!search.setPattern(request.pattern, request.options, error)) return false;
    if (search.isEmpty()) {
        if (error) *error = tr("Type what to find.");
        return false;
    }
    stop();
    const int id = ++search_;
    running_ = true;
    auto state = std::make_shared<State>();
    state->root = request.root;
    state->search = search;
    state->maxFileSize = request.maxFileSize;
    state->maxMatches = request.maxMatches;
    state_ = state;
    if (paths::isRemote(request.root)) {
        startRemote(request, id);
        return true;
    }

    const PathFilter filter(request.where);
    QList<std::pair<int, QString>> files;
    for (qsizetype i = 0; i < request.files.size(); ++i)
        if (filter.accepts(request.files[i])) files.append({int(i), request.files[i]});
    const qsizetype tasks = (files.size() + kFilesPerTask - 1) / kFilesPerTask;
    if (tasks == 0) {
        QMetaObject::invokeMethod(this, [this, id] { done(id); }, Qt::QueuedConnection);
        return true;
    }
    state->pending = int(tasks);
    for (qsizetype t = 0; t < tasks; ++t) {
        QList<std::pair<int, QString>> chunk = files.mid(t * kFilesPerTask, kFilesPerTask);
        QThreadPool::globalInstance()->start([state, chunk = std::move(chunk), id, self = QPointer<FindInFiles>(this)] {
            const LowPriority low;
            QList<FileMatches> out;
            const TextSearch search = state->search;  // a copy per thread: Qt's regular expressions are reentrant
            for (const auto& [order, path] : chunk) {
                if (state->cancel.load(std::memory_order_relaxed)) break;
                QFile file(state->root + u'/' + path);
                if (!file.open(QIODevice::ReadOnly) || file.size() > state->maxFileSize) continue;
                const QByteArray bytes = file.readAll();
                if (looksBinary(QByteArrayView(bytes).first(std::min<qsizetype>(bytes.size(), 8192)))) continue;
                ++state->searched;
                const int room = state->maxMatches - state->matches.load();
                if (room <= 0) break;
                QList<LineMatch> matches = searchText(search, bytes, room, &state->cancel);
                if (matches.isEmpty()) continue;
                if (state->matches.fetch_add(int(matches.size())) + int(matches.size()) >= state->maxMatches) {
                    state->limited = true;
                    state->cancel = true;
                }
                out.append({order, path, std::move(matches)});
            }
            // The results are posted before counting this task as done: the task that counts last
            // then posts `done` after every other task's results, so none arrives after `finished`.
            if (!out.isEmpty())
                QMetaObject::invokeMethod(
                    QCoreApplication::instance(),
                    [self, id, out = std::move(out)]() mutable {
                        if (self) self->deliver(id, std::move(out));
                    },
                    Qt::QueuedConnection);
            if (--state->pending == 0)
                QMetaObject::invokeMethod(
                    QCoreApplication::instance(), [self, id] { if (self) self->done(id); }, Qt::QueuedConnection);
        });
    }
    return true;
}

void FindInFiles::startRemote(const FindInFilesRequest& request, int search) {
    namespace protocol = shared::protocol;
    const std::optional<remote::RemotePath> where = remote::parse(request.root);
    remote::Connection* connection = remote::RemoteFileSystem::of(where->destination)->connection();
    auto utf8 = [](const QString& s) { return s.toUtf8().toStdString(); };
    protocol::Writer w;
    w.str(utf8(where->path)).filter(request.filter.toShared()).str(utf8(request.pattern));
    w.u8(request.options.regex).u8(request.options.matchCase).u8(request.options.wholeWord);
    w.str(utf8(request.where)).u64(uint64_t(std::max<qint64>(0, request.maxFileSize)));
    w.u32(uint32_t(std::max(0, request.maxMatches)));
    const std::shared_ptr<State> state = state_;
    state->connection = connection;
    state->remote = connection->request(
        protocol::FindInFiles, w.payload(), this,
        [this, search, state, destination = where->destination](protocol::Type type, std::string_view payload) {
            if (search != search_ || !running_) return;  // cancelled, or another search since
            protocol::Reader r(payload);
            auto text = [](std::string_view s) { return QString::fromUtf8(s.data(), qsizetype(s.size())); };
            if (type == protocol::Hits) {
                FileMatches file;
                file.order = int(r.u32());
                file.path = text(r.str());
                for (uint32_t n = r.u32(); r.ok() && n > 0; --n) {
                    const uint32_t line = r.u32();
                    const uint32_t column = r.u32();
                    const uint32_t length = r.u32();
                    const uint32_t from = r.u32();
                    const std::string_view cut = r.str();
                    const bool more = r.u8() != 0;
                    if (!r.ok()) break;
                    const QByteArrayView bytes(cut.data(), qsizetype(cut.size()));
                    file.matches.append(describe(bytes, from, more, int(line), column, length));
                }
                if (!file.matches.isEmpty()) deliver(search, {std::move(file)});
                return;
            }
            running_ = false;
            if (type == protocol::SearchDone) {
                state->searched = int(r.u32());
                state->matches = int(r.u32());
                const bool complete = r.u8() != 0;
                emit finished(state->searched, state->matches, complete);
                return;
            }
            const uint32_t code = type == protocol::Error ? r.u32() : 0;
            const QString message = type == protocol::Error ? text(r.str()) : QString();
            emit failed(code == remote::Connection::kLost ? tr("Not connected to %1.").arg(destination)
                        : message.isEmpty()                ? tr("The server could not search.")
                                                           : message);
        });
}

void FindInFiles::deliver(int search, QList<FileMatches> files) {
    if (search == search_) emit found(files);
}

void FindInFiles::done(int search) {
    if (search != search_ || !running_) return;
    running_ = false;
    emit finished(state_->searched, state_->matches, !state_->limited);
}

}  // namespace plumacode

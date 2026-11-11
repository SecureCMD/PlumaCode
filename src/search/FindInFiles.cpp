// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "search/FindInFiles.h"

#include <QCoreApplication>
#include <QFile>
#include <QPointer>
#include <QThread>
#include <QThreadPool>

#include <atomic>
#include <cstring>

#include "core/TextFile.h"
#include "shared/Search.h"

namespace plumacode {

namespace {

constexpr int kFilesPerTask = 32;
constexpr qsizetype kLongLine = 300;  // longer lines are cut around the match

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

bool isContinuation(char c) {
    return (static_cast<unsigned char>(c) & 0xC0) == 0x80;
}

LineMatch describe(QByteArrayView line, int number, qsizetype column, qsizetype bytes) {
    qsizetype from = 0;
    qsizetype to = line.size();
    if (line.size() > kLongLine) {
        from = std::max<qsizetype>(0, column - 60);
        to = std::min(line.size(), std::max(column + bytes, column + bytes + 200));
        while (from > 0 && isContinuation(line[from])) --from;
        while (to < line.size() && isContinuation(line[to])) ++to;
    }
    QString before = QString::fromUtf8(line.sliced(from, column - from));
    if (from == 0) {  // indentation says little in a list of results
        qsizetype indent = 0;
        while (indent < before.size() && (before[indent] == u' ' || before[indent] == u'\t')) ++indent;
        before.remove(0, indent);
    }
    const QString match = QString::fromUtf8(line.sliced(column, bytes));
    const QString after = QString::fromUtf8(line.sliced(column + bytes, to - column - bytes));
    LineMatch m;
    m.line = number;
    m.column = column;
    m.bytes = bytes;
    const QString ellipsis = QStringLiteral("…");
    m.text = (from > 0 ? ellipsis : QString()) + before;
    m.start = int(m.text.size());
    m.length = int(match.size());
    m.text += match + after + (to < line.size() ? ellipsis : QString());
    return m;
}

// The matches of one file, up to `limit`.
QList<LineMatch> searchText(const TextSearch& search, QByteArrayView text, int limit) {
    QList<LineMatch> out;
    for (const shared::LineHit& hit :
         shared::findInText(search.matcher(), {text.data(), size_t(text.size())}, size_t(limit))) {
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
    QString root;
    TextSearch search;
    qint64 maxFileSize = 0;
    int maxMatches = 0;
};

FindInFiles::FindInFiles(QObject* parent) : QObject(parent) {}

FindInFiles::~FindInFiles() {
    if (state_) state_->cancel = true;
}

void FindInFiles::cancel() {
    if (state_) state_->cancel = true;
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
    if (state_) state_->cancel = true;
    const int id = ++search_;
    running_ = true;
    auto state = std::make_shared<State>();
    state->root = request.root;
    state->search = search;
    state->maxFileSize = request.maxFileSize;
    state->maxMatches = request.maxMatches;
    state_ = state;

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
                QList<LineMatch> matches = searchText(search, bytes, room);
                if (matches.isEmpty()) continue;
                if (state->matches.fetch_add(int(matches.size())) + int(matches.size()) >= state->maxMatches) {
                    state->limited = true;
                    state->cancel = true;
                }
                out.append({order, path, std::move(matches)});
            }
            const bool last = --state->pending == 0;
            QMetaObject::invokeMethod(
                QCoreApplication::instance(),
                [self, id, last, out = std::move(out)]() mutable {
                    if (!self) return;
                    if (!out.isEmpty()) self->deliver(id, std::move(out));
                    if (last) self->done(id);
                },
                Qt::QueuedConnection);
        });
    }
    return true;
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

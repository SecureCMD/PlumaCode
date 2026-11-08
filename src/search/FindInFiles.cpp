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
#include "search/GitIgnore.h"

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
    qsizetype lineStart = 0;
    int line = 1;
    search.forEach(text, 0, -1, [&](TextRange r) {
        // Count the lines up to the match.
        while (true) {
            const void* nl = std::memchr(text.data() + lineStart, '\n', size_t(r.start - lineStart));
            if (!nl) break;
            lineStart = static_cast<const char*>(nl) - text.data() + 1;
            ++line;
        }
        const void* end = std::memchr(text.data() + r.start, '\n', size_t(text.size() - r.start));
        qsizetype lineEnd = end ? static_cast<const char*>(end) - text.data() : text.size();
        if (lineEnd > lineStart && text[lineEnd - 1] == '\r') --lineEnd;
        const qsizetype bytes = std::max<qsizetype>(0, std::min(r.end, lineEnd) - r.start);
        if (r.start <= lineEnd) out.append(describe(text.sliced(lineStart, lineEnd - lineStart), line, r.start - lineStart, bytes));
        return out.size() < limit;
    });
    return out;
}

}  // namespace

PathFilter::PathFilter(const QString& where) {
    for (QString token : where.split(u',', Qt::SkipEmptyParts)) {
        token = token.trimmed();
        const bool exclude = token.startsWith(u'-');
        if (exclude) token = token.mid(1).trimmed();
        Glob glob;
        glob.folder = token.endsWith(u'/');
        if (glob.folder) token.chop(1);
        if (token.startsWith(QLatin1String("./"))) token = token.mid(2);
        if (token.isEmpty()) continue;
        glob.pattern = token;
        (exclude ? excludes_ : includes_).append(glob);
    }
}

bool PathFilter::matches(const Glob& glob, QStringView path) {
    const bool anchored = glob.pattern.contains(u'/');
    if (!glob.folder) {
        const qsizetype slash = path.lastIndexOf(u'/');
        return wildmatch(glob.pattern, anchored || slash < 0 ? path : path.sliced(slash + 1));
    }
    // A folder: each folder of the path, or each path down to one.
    qsizetype start = 0;
    for (qsizetype slash = path.indexOf(u'/'); slash >= 0; slash = path.indexOf(u'/', slash + 1)) {
        if (wildmatch(glob.pattern, anchored ? path.first(slash) : path.sliced(start, slash - start))) return true;
        start = slash + 1;
    }
    return false;
}

bool PathFilter::accepts(QStringView path) const {
    for (const Glob& glob : excludes_)
        if (matches(glob, path)) return false;
    if (includes_.isEmpty()) return true;
    for (const Glob& glob : includes_)
        if (matches(glob, path)) return true;
    return false;
}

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

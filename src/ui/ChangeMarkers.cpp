// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/ChangeMarkers.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QThreadPool>
#include <QTimer>

#include <Scintilla.h>

#include "core/TextFile.h"
#include "editor/EditorView.h"
#include "fs/Paths.h"
#include "git/GitRepository.h"
#include "ui/DocumentTab.h"

namespace {

int delayMs = 300;

// Reading versions and comparing texts: one thread, drained before the application's objects
// go (a job running at exit must not outlive what it reports to).
QThreadPool& pool() {
    static QThreadPool* p = [] {
        auto* threads = new QThreadPool(qApp);
        threads->setMaxThreadCount(1);
        QObject::connect(qApp, &QCoreApplication::aboutToQuit, threads, [threads] { threads->waitForDone(); });
        return threads;
    }();
    return *p;
}

// The bytes of a version as the editor holds text: UTF-8 with '\n'.
QByteArray toEditorText(const QByteArray& bytes, plumacode::Encoding encoding) {
    QByteArray out;
    auto sink = [&out](QByteArrayView utf8, qsizetype) {
        out.append(utf8);
        return true;
    };
    plumacode::DecodeOptions options;
    options.encoding = encoding;
    if (plumacode::decodeToUtf8(bytes, options, sink)) return out;
    out.clear();
    plumacode::decodeToUtf8(bytes, {}, sink);  // not valid in the document's encoding: guessed
    return out;
}

}  // namespace

void ChangeMarkers::setDelay(int ms) {
    delayMs = ms;
}

ChangeMarkers::ChangeMarkers(DocumentTab* tab) : QObject(tab), tab_(tab) {
    timer_ = new QTimer(this);
    timer_->setSingleShot(true);
    connect(timer_, &QTimer::timeout, this, &ChangeMarkers::recompute);
    repoTimer_ = new QTimer(this);
    repoTimer_->setSingleShot(true);
    repoTimer_->setInterval(300);  // git writes several files for one commit or checkout
    connect(repoTimer_, &QTimer::timeout, this, &ChangeMarkers::refreshBase);
    connect(tab, &DocumentTab::contentChanged, this, &ChangeMarkers::schedule);
    connect(tab, &DocumentTab::modifiedChanged, this, [this] {
        if (!tab_->isModified()) savePoint();
    });
    // Loaded, saved as another file, or into or out of the Markdown view.
    connect(tab, &DocumentTab::formatChanged, this, [this, path = QString()]() mutable {
        if (tab_->path() != path) {
            path = tab_->path();
            refreshBase();
        } else {
            schedule();
        }
    });
    connect(tab, &DocumentTab::documentReplaced, this, &ChangeMarkers::refreshBase);
}

ChangeMarkers::~ChangeMarkers() {
    if (cancel_) cancel_->store(true);
}

void ChangeMarkers::setOptions(const Options& options) {
    if (options == options_) return;
    const bool baseChanged = options.backend != options_.backend || options.program != options_.program ||
                             options.enabled != options_.enabled;
    // The saved text, if it was too large for the old limit and is not for this one.
    const bool readSaved = savedTooLarge_ && options.maxBytes > options_.maxBytes && !tab_->isModified();
    options_ = options;
    tab_->editor()->setChangeMarginVisible(options.enabled);
    if (readSaved) savePoint();
    if (baseChanged) refreshBase();
    else schedule();
}

void ChangeMarkers::savePoint() {
    // QA-03: a text too large for marks is not kept (a huge file would be in memory twice).
    savedTooLarge_ = tab_->contentSize() > options_.maxBytes;
    savedText_ = savedTooLarge_ ? QByteArray() : tab_->content();
    if (base_ == Base::Saved) baseText_ = savedText_;
    schedule();
}

void ChangeMarkers::refreshBase() {
    ++generation_;
    reading_ = false;
    if (!options_.enabled) {
        base_ = Base::None;
        baseKnown_ = true;
        clear({});
        emit baseReady();
        return;
    }
    const QString path = tab_->path();
    if (path.isEmpty()) {  // a new document: nothing to compare it with
        base_ = Base::None;
        baseKnown_ = true;
        clear({});
        emit baseReady();
        return;
    }
    if (plumacode::paths::isRemote(path)) {
        // DG-11 (GT-44): a server's file, against its version in the index, which the server's
        // git gives through the agent; outside a repository (or without git there), against the
        // file as saved.
        reading_ = true;
        const quint64 generation = generation_;
        const plumacode::Encoding encoding = tab_->format().encoding;
        const QPointer<ChangeMarkers> self(this);
        GitRepository::find(plumacode::paths::parent(path), {}, this, [self, generation, path, encoding](GitRepository* repository, const QString&) {
            if (!self || generation != self->generation_) return;
            if (!repository || repository->relativePath(path).isEmpty()) {
                self->baseRead(generation, {}, path);  // NoRepository: against the saved file
                return;
            }
            if (self->remoteRepository_ != repository) {
                if (self->remoteRepository_) {
                    disconnect(self->remoteRepository_, nullptr, self, nullptr);
                    self->remoteRepository_->release(self);
                }
                self->remoteRepository_ = repository;
                repository->hold(self);  // QA-02
                // Its index or HEAD changed (a commit, git add, a checkout…).
                connect(repository, &GitRepository::changed, self, [self] { self->repoTimer_->start(); });
            }
            repository->runner()->read({QStringLiteral("cat-file"), QStringLiteral("blob"), u':' + repository->relativePath(path)},
                                       [self, generation, path, encoding](const GitRunner::Result& r) {
                if (!self) return;
                git::Base read;
                if (r.ok()) {
                    read.state = git::Base::State::Tracked;
                    read.content = toEditorText(r.out, encoding);
                } else if (!r.started || r.exitCode == -1) {
                    read.state = git::Base::State::Failed;
                    read.reason = r.message();
                } else {
                    read.state = git::Base::State::Untracked;  // not in the index
                }
                self->baseRead(generation, read, path);
            });
        });
        return;
    }
    reading_ = true;
    const quint64 generation = generation_;
    const git::Backend backend = options_.backend;
    const QString program = options_.program;
    const plumacode::Encoding encoding = tab_->format().encoding;
    const QPointer<ChangeMarkers> self(this);
    pool().start([self, generation, path, backend, program, encoding] {
        git::Base read = git::indexVersion(path, backend, program);
        if (read.state == git::Base::State::Tracked) read.content = toEditorText(read.content, encoding);
        QMetaObject::invokeMethod(qApp, [self, generation, read, path] {
            if (self) self->baseRead(generation, read, path);
        }, Qt::QueuedConnection);
    });
}

void ChangeMarkers::baseRead(quint64 generation, const git::Base& read, const QString& path) {
    if (generation != generation_ || path != tab_->path()) return;  // asked again since
    watch(read.gitDir);
    baseKnown_ = true;
    reading_ = false;
    switch (read.state) {
    case git::Base::State::Tracked:
        base_ = Base::Git;
        baseText_ = read.content;
        gitNote_.clear();
        break;
    case git::Base::State::Untracked:  // DG-02: a file git does not follow has no marks
        base_ = Base::None;
        gitNote_.clear();
        clear({});
        emit baseReady();
        return;
    case git::Base::State::NoRepository:
        base_ = Base::Saved;
        baseText_ = savedText_;
        gitNote_.clear();
        break;
    case git::Base::State::Failed:  // DG-14: against the saved file, and the status bar says why
        base_ = Base::Saved;
        baseText_ = savedText_;
        gitNote_ = tr("Changes are marked against the saved file: %1").arg(read.reason);
        break;
    }
    timer_->start(0);
    emit baseReady();
}

void ChangeMarkers::watch(const QString& gitDir) {
    if (gitDir == gitDir_) return;
    gitDir_ = gitDir;
    delete watcher_;
    watcher_ = nullptr;
    if (gitDir.isEmpty()) return;
    // The index and HEAD are replaced, not written in place: the folder is watched too.
    watcher_ = new QFileSystemWatcher(this);
    watcher_->addPath(gitDir);
    for (const char* name : {"index", "HEAD"})
        if (QFileInfo::exists(gitDir + u'/' + QLatin1String(name))) watcher_->addPath(gitDir + u'/' + QLatin1String(name));
    auto changed = [this] {
        for (const char* name : {"index", "HEAD"}) {
            const QString file = gitDir_ + u'/' + QLatin1String(name);
            if (!watcher_->files().contains(file) && QFileInfo::exists(file)) watcher_->addPath(file);
        }
        repoTimer_->start();
    };
    connect(watcher_, &QFileSystemWatcher::fileChanged, this, changed);
    connect(watcher_, &QFileSystemWatcher::directoryChanged, this, changed);
}

void ChangeMarkers::schedule() {
    if (!baseKnown_ || !options_.enabled) return;
    timer_->start(delayMs);
}

void ChangeMarkers::recompute() {
    if (!options_.enabled || base_ == Base::None) {
        clear({});
        return;
    }
    if (tab_->isMarkdownView() || tab_->isHexView()) {  // DG-08: the preview has no margin, nor has the hex editor
        clear({});
        return;
    }
    // QA-03: the size first; a text too large for marks is not copied to find it out.
    if (tab_->contentSize() > options_.maxBytes || baseText_.size() > options_.maxBytes ||
        (base_ == Base::Saved && savedTooLarge_)) {
        clear(tr("Too large for change marks (\"gutterDiffMaxSize\")"));  // DG-07
        return;
    }
    QByteArray current = tab_->content();
    if (cancel_) cancel_->store(true);
    cancel_ = std::make_shared<std::atomic<bool>>(false);
    const quint64 generation = ++diffGeneration_;
    const QPointer<ChangeMarkers> self(this);
    pool().start([self, generation, base = baseText_, current = std::move(current), cancel = cancel_] {
        const std::optional<QList<plumacode::LineChange>> changes = plumacode::diffLines(base, current, cancel.get());
        if (cancel->load()) return;
        QMetaObject::invokeMethod(qApp, [self, generation, changes] {
            if (!self || generation != self->diffGeneration_) return;
            if (changes) self->apply(*changes);
            else self->clear(tr("Too many changes to mark"));
        }, Qt::QueuedConnection);
    });
}

void ChangeMarkers::apply(const QList<plumacode::LineChange>& changes) {
    EditorView* editor = tab_->editor();
    for (const int marker : {EditorView::kChangeAdded, EditorView::kChangeModified, EditorView::kChangeDeleted})
        editor->send(SCI_MARKERDELETEALL, marker);
    const qsizetype lines = editor->send(SCI_GETLINECOUNT);
    for (const plumacode::LineChange& c : changes) {
        if (c.kind == plumacode::LineChange::Kind::Deleted) {
            editor->send(SCI_MARKERADD, std::min(c.line, lines - 1), EditorView::kChangeDeleted);
            continue;
        }
        const int marker = c.kind == plumacode::LineChange::Kind::Added ? EditorView::kChangeAdded : EditorView::kChangeModified;
        for (qsizetype line = c.line; line < c.line + c.count && line < lines; ++line) editor->send(SCI_MARKERADD, line, marker);
    }
    changes_ = changes;
    note_ = gitNote_;
    emit updated();
}

void ChangeMarkers::clear(const QString& note) {
    if (cancel_) cancel_->store(true);
    ++diffGeneration_;
    EditorView* editor = tab_->editor();
    for (const int marker : {EditorView::kChangeAdded, EditorView::kChangeModified, EditorView::kChangeDeleted})
        editor->send(SCI_MARKERDELETEALL, marker);
    changes_.clear();
    note_ = note;
    emit updated();
}

int ChangeMarkers::nextChange(int line, bool forward) const {
    if (changes_.isEmpty()) return -1;
    // The change at `line`, if any: going on from it skips the rest of its lines.
    qsizetype at = -1;
    for (qsizetype i = 0; i < changes_.size(); ++i) {
        const plumacode::LineChange& c = changes_[i];
        if (line >= c.line && line < c.line + std::max<qsizetype>(c.count, 1) &&
            c.kind != plumacode::LineChange::Kind::Deleted) {
            at = i;
            break;
        }
        if (c.kind == plumacode::LineChange::Kind::Deleted && line == c.line) at = i;
    }
    // The next one, or from the other end once past the last (as VS Code).
    qsizetype next = -1;
    if (forward) {
        next = at >= 0 ? at + 1 : changes_.size();
        if (at < 0)
            for (qsizetype i = 0; i < changes_.size(); ++i)
                if (changes_[i].line > line) {
                    next = i;
                    break;
                }
        if (next >= changes_.size()) next = 0;
    } else {
        next = at >= 0 ? at - 1 : -1;
        if (at < 0)
            for (qsizetype i = changes_.size() - 1; i >= 0; --i)
                if (changes_[i].line < line) {
                    next = i;
                    break;
                }
        if (next < 0) next = changes_.size() - 1;
    }
    return next == at ? -1 : int(changes_[next].line);
}

int ChangeMarkers::changeAt(int line) const {
    for (qsizetype i = 0; i < changes_.size(); ++i) {
        const plumacode::LineChange& c = changes_[i];
        if (c.kind == plumacode::LineChange::Kind::Deleted ? line == c.line : line >= c.line && line < c.line + c.count)
            return int(i);
    }
    return -1;
}

QByteArray ChangeMarkers::original(int index) const {
    if (index < 0 || index >= changes_.size()) return {};
    const plumacode::LineChange& c = changes_[index];
    QByteArray out;
    qsizetype line = 0;
    qsizetype start = 0;
    for (qsizetype i = 0; i <= baseText_.size() && line < c.baseLine + c.baseCount; ++i) {
        if (i < baseText_.size() && baseText_[i] != '\n') continue;
        if (line >= c.baseLine) out += baseText_.sliced(start, i - start) + '\n';
        ++line;
        start = i + 1;
    }
    return out;
}

bool ChangeMarkers::revert(int index) {
    if (index < 0 || index >= changes_.size()) return false;
    const plumacode::LineChange c = changes_[index];
    EditorView* editor = tab_->editor();
    const QByteArray before = original(index);
    const sptr_t lines = editor->send(SCI_GETLINECOUNT);
    // The current lines of the change, with their line breaks; at the end of the text, the
    // break before them instead.
    sptr_t from = editor->send(SCI_POSITIONFROMLINE, std::min<sptr_t>(c.line, lines));
    sptr_t to = c.kind == plumacode::LineChange::Kind::Deleted ? from
                : c.line + c.count < lines ? editor->send(SCI_POSITIONFROMLINE, c.line + c.count)
                                           : editor->send(SCI_GETLENGTH);
    QByteArray replacement = before;
    if (c.kind != plumacode::LineChange::Kind::Deleted && c.line + c.count >= lines && !replacement.isEmpty())
        replacement.chop(1);  // the last line has no break after it
    if (c.line >= lines && !replacement.isEmpty()) {  // deleted at the very end
        from = to = editor->send(SCI_GETLENGTH);
        replacement.prepend('\n');
        replacement.chop(1);
    }
    editor->send(SCI_BEGINUNDOACTION);
    editor->send(SCI_SETTARGETRANGE, from, to);
    editor->send(SCI_REPLACETARGET, replacement.size(), reinterpret_cast<sptr_t>(replacement.constData()));
    editor->send(SCI_ENDUNDOACTION);
    timer_->start(0);
    return true;
}

QString ChangeMarkers::describe(int line) const {
    for (const plumacode::LineChange& c : changes_) {
        if (c.line != line) continue;
        switch (c.kind) {
        case plumacode::LineChange::Kind::Added:
            return c.count == 1 ? tr("1 line added") : tr("%1 lines added").arg(c.count);
        case plumacode::LineChange::Kind::Modified:
            return c.count == 1 ? tr("1 line modified") : tr("%1 lines modified").arg(c.count);
        case plumacode::LineChange::Kind::Deleted:
            return c.count == 1 ? tr("1 line deleted here") : tr("%1 lines deleted here").arg(c.count);
        }
    }
    return {};
}

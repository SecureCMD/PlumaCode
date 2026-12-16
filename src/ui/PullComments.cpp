// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/PullComments.h"

#include <Scintilla.h>

#include <QDateTime>
#include <QTimer>

#include <algorithm>

#include "core/LineDiff.h"
#include "fs/Paths.h"
#include "git/GitRunner.h"
#include "editor/EditorView.h"
#include "git/GitRepository.h"
#include "github/GitHubSession.h"
#include "ui/DocumentTab.h"

using namespace plumacode;
using namespace plumacode::github;

namespace {

int intervalMs = 2 * 60 * 1000;

// What the editor has, as diffLines() compares it: UTF-8 with '\n'.
QByteArray plainLines(QByteArray text) {
    text.replace("\r\n", "\n");
    text.replace('\r', '\n');
    return text;
}

}  // namespace

// One repository: its pull request on GitHub, shared by all its documents.
struct PullComments::Source {
    QPointer<GitRepository> repository;
    Session* session = nullptr;
    bool remoteRead = false;     // its remotes were looked at
    bool onGitHub = false;
    QString branch;              // the pull request's head
    PullRequest pull;
    QList<Thread> threads;
    bool fetching = false;
    qint64 fetchedAt = 0;        // ms since the epoch; 0: never
    QHash<QString, QByteArray> headFiles;  // "sha:path" → the file at the pull request's head
};

void PullComments::setIntervalForTesting(int ms) { intervalMs = ms; }

PullComments::PullComments(QObject* parent) : QObject(parent) {
    timer_ = new QTimer(this);
    timer_->setInterval(intervalMs);
    connect(timer_, &QTimer::timeout, this, [this] {
        if (source_) freshen(source_, true);
    });
}

PullComments::~PullComments() {
    for (Source* s : std::as_const(sources_)) {
        if (s->repository) s->repository->release(this);
        delete s;
    }
}

void PullComments::setOptions(const Options& options) {
    if (options == options_) return;
    options_ = options;
    if (!options_.enabled) {
        timer_->stop();
        clearMarks();
        source_ = nullptr;
        emit changed();
        return;
    }
    locate();
}

void PullComments::setDocument(DocumentTab* tab) {
    if (tab) tab = tab->document();
    if (tab == tab_) return;
    for (const QMetaObject::Connection& c : connections_) disconnect(c);
    connections_.clear();
    tab_ = tab;
    if (tab) {
        connections_ << connect(tab, &DocumentTab::loadFinished, this, &PullComments::locate)
                     << connect(tab, &DocumentTab::documentReplaced, this, &PullComments::locate)
                     << connect(tab, &DocumentTab::saveFinished, this, &PullComments::locate)
                     << connect(tab, &QObject::destroyed, this, [this] { setDocument(nullptr); });
    }
    locate();
}

void PullComments::refresh() {
    if (source_) freshen(source_, true);
    else locate();
}

PullRequest PullComments::pull() const { return source_ ? source_->pull : PullRequest(); }

Session* PullComments::session() const { return source_ ? source_->session : nullptr; }

GitRepository* PullComments::repository() const { return source_ ? source_->repository.data() : nullptr; }

void PullComments::locate() {
    const quint64 generation = ++generation_;
    DocumentTab* tab = tab_;
    if (!options_.enabled || !tab || tab->isUntitled() || tab->isImage() || tab->isHexView() || tab->isLargeView() || !tab->editor()) {
        clearMarks();
        source_ = nullptr;
        relative_.clear();
        timer_->stop();
        emit changed();
        return;
    }
    const QString path = tab->path();
    const QPointer<PullComments> self(this);
    GitRepository::find(paths::parent(path), options_.program, this, [self, generation, path](GitRepository* repository, const QString&) {
        if (!self || generation != self->generation_ || !self->tab_ || self->tab_->path() != path) return;
        const QString relative = repository ? repository->relativePath(path) : QString();
        if (relative.isEmpty()) {
            self->clearMarks();
            self->source_ = nullptr;
            self->relative_.clear();
            self->timer_->stop();
            emit self->changed();
            return;
        }
        self->relative_ = relative;
        self->source_ = self->sourceFor(repository);
        self->timer_->start(intervalMs);
        self->place();  // what is known already
        self->freshen(self->source_, false);
    });
}

PullComments::Source* PullComments::sourceFor(GitRepository* repository) {
    if (Source* s = sources_.value(repository->root()); s && s->repository == repository) return s;
    // Only the current document's repository is kept (QA-02: the others can be let go).
    for (Source* s : std::as_const(sources_)) {
        if (s->repository) {
            disconnect(s->repository, nullptr, this, nullptr);
            s->repository->release(this);
        }
        delete s->session;
        delete s;
    }
    sources_.clear();
    auto* s = new Source;
    s->repository = repository;
    repository->hold(this);  // QA-02
    sources_.insert(repository->root(), s);
    // A checkout: another branch, another pull request.
    connect(repository, &GitRepository::changed, this, [this, s] {
        if (!sources_.values().contains(s) || !s->repository) return;
        if (s->repository->branch() != s->branch) freshen(s, true);
    });
    return s;
}

void PullComments::freshen(Source* s, bool force) {
    if (!s->repository || s->fetching) return;
    if (!s->remoteRead) {
        s->remoteRead = true;
        s->fetching = true;
        const QPointer<PullComments> self(this);
        // The URLs as configured, not as url.*.insteadOf rewrites them (as the repository window).
        s->repository->runner()->read({QStringLiteral("config"), QStringLiteral("--get-regexp"), QStringLiteral("^remote\\..*\\.url$")},
                                      [self, s](const GitRunner::Result& result) {
            if (!self || !self->sources_.values().contains(s)) return;
            s->fetching = false;
            const auto repo = repoOfConfig(QString::fromUtf8(result.out));
            s->onGitHub = repo.has_value();
            if (!repo) return;
            s->session = new Session(*repo, self);
            connect(s->session, &Session::stateChanged, self, [self, s] {
                if (self && s->session->state() == Session::State::Ready) self->fetch(s);
            });
            s->session->connectAccount();
        });
        return;
    }
    if (!s->session) return;
    switch (s->session->state()) {
    case Session::State::Looking:
        return;
    case Session::State::SignedOut:
        // Signed in since (in the repository window): the token is kept for the run.
        if (force) s->session->connectAccount();
        return;
    case Session::State::Ready:
        break;
    }
    const bool stale = QDateTime::currentMSecsSinceEpoch() - s->fetchedAt >= intervalMs;
    if (force || stale || s->repository->branch() != s->branch) fetch(s);
}

void PullComments::fetch(Source* s) {
    if (!s->repository || !s->session || s->session->state() != Session::State::Ready || s->fetching) return;
    const QString branch = s->repository->branch();
    s->fetchedAt = QDateTime::currentMSecsSinceEpoch();
    auto finish = [this, s](const PullRequest& pull, const QList<Thread>& threads) {
        s->fetching = false;
        s->pull = pull;
        s->threads = threads;
        if (s == source_) place();
    };
    if (branch.isEmpty()) {  // HEAD detached
        s->branch.clear();
        finish({}, {});
        return;
    }
    s->fetching = true;
    s->branch = branch;
    const QPointer<PullComments> self(this);
    s->session->pullOfBranch(branch, [self, s, finish](const PullRequest& pull, const Error& error) {
        if (!self || !self->sources_.values().contains(s)) return;
        if (!error.ok()) {
            s->fetching = false;  // no network: what was known stays
            return;
        }
        if (pull.number == 0) return finish({}, {});
        s->session->threads(pull.number, [self, s, pull, finish](const QList<Thread>& threads, const Error& error) {
            if (!self || !self->sources_.values().contains(s)) return;
            if (!error.ok()) {
                s->fetching = false;
                return;
            }
            finish(pull, threads);
        });
    });
}

void PullComments::place() {
    Source* s = source_;
    DocumentTab* tab = tab_;
    if (!s || !tab || s->pull.number == 0) {
        clearMarks();
        emit changed();
        return;
    }
    const bool any = std::any_of(s->threads.cbegin(), s->threads.cend(), [this](const Thread& t) {
        return !t.comments.isEmpty() && t.comments.first().path == relative_;
    });
    if (!any) {
        clearMarks();
        emit changed();
        return;
    }
    // The file as it is at the pull request's head: from git if it has the commit (it does once
    // the branch is pushed and fetched), else from GitHub.
    const QString key = s->pull.headSha + u':' + relative_;
    if (s->headFiles.contains(key)) return placeWith(s->headFiles.value(key));
    const quint64 generation = generation_;
    const QPointer<PullComments> self(this);
    const QString sha = s->pull.headSha;
    const QString relative = relative_;
    auto keep = [self, s, key, generation](const QByteArray& text) {
        if (!self || !self->sources_.values().contains(s)) return;
        s->headFiles.insert(key, text);
        if (generation == self->generation_ && self->source_ == s) self->placeWith(text);
    };
    s->repository->runner()->read({QStringLiteral("show"), sha + u':' + relative}, [self, s, sha, relative, keep](const GitRunner::Result& result) {
        if (!self || !self->sources_.values().contains(s)) return;
        if (result.ok()) return keep(result.out);
        if (!s->session) return keep(QByteArray());
        s->session->fileAt(relative, sha, [keep](const QString& text, const Error&) { keep(text.toUtf8()); });
    });
}

void PullComments::placeWith(const QByteArray& headText) {
    Source* s = source_;
    DocumentTab* tab = tab_;
    if (!s || !tab || !tab->editor()) return;
    EditorView* editor = tab->editor();
    // Where the head's lines are now. Without the head's text (or too large a file), as GitHub
    // numbers them.
    QList<LineChange> changes;
    if (!headText.isEmpty() && headText.size() <= options_.maxBytes) {
        const QByteArray now = editor->content();
        if (now.size() <= options_.maxBytes)
            if (const auto found = diffLines(plainLines(headText), plainLines(now))) changes = *found;
    }
    clearMarks();
    const sptr_t lines = editor->send(SCI_GETLINECOUNT);
    for (const Thread& t : std::as_const(s->threads)) {
        if (t.comments.isEmpty()) continue;
        const Comment& first = t.comments.first();
        if (first.path != relative_) continue;
        // On the old side of the diff ("LEFT"): a line the branch removed, not in the file.
        if (first.side == QLatin1String("LEFT")) continue;
        if (first.line <= 0) {
            ++outdated_;
            continue;
        }
        const qsizetype line = std::clamp<qsizetype>(mapLine(changes, first.line - 1), 0, std::max<sptr_t>(0, lines - 1));
        const int handle = int(editor->send(SCI_MARKERADD, line, t.resolved ? EditorView::kPullCommentResolved : EditorView::kPullComment));
        if (handle >= 0) marks_ << std::pair{handle, first.id};
    }
    markedTab_ = tab;
    editor->setPullCommentMarginVisible(!marks_.isEmpty());
    emit changed();
}

void PullComments::clearMarks() {
    outdated_ = 0;
    if (markedTab_ && markedTab_->editor()) {
        EditorView* editor = markedTab_->editor();
        editor->send(SCI_MARKERDELETEALL, EditorView::kPullComment);
        editor->send(SCI_MARKERDELETEALL, EditorView::kPullCommentResolved);
        editor->setPullCommentMarginVisible(false);
    }
    marks_.clear();
    markedTab_ = nullptr;
}

QList<PullComments::Placed> PullComments::placed() const {
    QList<Placed> out;
    if (!source_ || !markedTab_ || markedTab_ != tab_ || !tab_->editor()) return out;
    EditorView* editor = tab_->editor();
    for (const auto& [handle, id] : marks_) {
        const int line = int(editor->send(SCI_MARKERLINEFROMHANDLE, handle));
        if (line < 0) continue;
        for (const Thread& t : std::as_const(source_->threads))
            if (!t.comments.isEmpty() && t.comments.first().id == id) out << Placed{t, line};
    }
    std::stable_sort(out.begin(), out.end(), [](const Placed& a, const Placed& b) { return a.line < b.line; });
    return out;
}

QList<Thread> PullComments::threadsAt(int line) const {
    QList<Thread> out;
    for (const Placed& p : placed())
        if (p.line == line) out << p.thread;
    return out;
}

int PullComments::nextLine(int line, bool forward) const {
    QList<int> lines;
    for (const Placed& p : placed())
        if (lines.isEmpty() || lines.last() != p.line) lines << p.line;
    if (lines.isEmpty()) return -1;
    if (forward) {
        for (const int l : std::as_const(lines))
            if (l > line) return l;
        return lines.first();
    }
    for (auto it = lines.crbegin(); it != lines.crend(); ++it)
        if (*it < line) return *it;
    return lines.last();
}

Thread* PullComments::findThread(qint64 id) {
    if (!source_) return nullptr;
    for (Thread& t : source_->threads)
        if (!t.comments.isEmpty() && t.comments.first().id == id) return &t;
    return nullptr;
}

void PullComments::reply(qint64 threadId, const QString& body, Done done) {
    Source* s = source_;
    if (!s || !s->session || s->pull.number == 0 || !findThread(threadId)) return done(tr("The pull request is not known."));
    const QPointer<PullComments> self(this);
    s->session->reply(s->pull.number, threadId, body, [self, s, threadId, done](const Comment& comment, const Error& error) {
        if (!error.ok()) return done(error.message);
        if (self && self->sources_.values().contains(s)) {
            for (Thread& t : s->threads)
                if (!t.comments.isEmpty() && t.comments.first().id == threadId) t.comments << comment;
            if (self->source_ == s) emit self->changed();
        }
        done(QString());
    });
}

void PullComments::resolve(qint64 threadId, bool resolve, Done done) {
    Source* s = source_;
    const Thread* thread = findThread(threadId);
    if (!s || !s->session || !thread || thread->nodeId.isEmpty()) return done(tr("The pull request is not known."));
    const QPointer<PullComments> self(this);
    s->session->resolveThread(thread->nodeId, resolve, [self, s, threadId, resolve, done](const Error& error) {
        if (!error.ok()) return done(error.message);
        if (self && self->sources_.values().contains(s)) {
            for (Thread& t : s->threads)
                if (!t.comments.isEmpty() && t.comments.first().id == threadId) t.resolved = resolve;
            if (self->source_ == s) self->place();  // the mark's colour
        }
        done(QString());
    });
}

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "git/RepositorySet.h"

#include <QFileInfo>
#include <QPointer>

#include <algorithm>
#include <memory>

#include "fs/FileSystem.h"
#include "fs/Paths.h"
#include "git/GitRepository.h"
#include "shared/ListFiles.h"

namespace {

// How many are opened at once (each reads its status with a few git commands).
constexpr int kOpenAtOnce = 4;

bool sameFolder(const QString& a, const QString& b) {
    if (plumacode::paths::isRemote(a) || plumacode::paths::isRemote(b)) return a == b;
    const QString ca = QFileInfo(a).canonicalFilePath();
    return !ca.isEmpty() && ca == QFileInfo(b).canonicalFilePath();
}

bool inside(const QString& path, const QString& folder) {
    return path == folder || path.startsWith(folder.endsWith(u'/') ? folder : folder + u'/');
}

}  // namespace

RepositorySet::RepositorySet(QObject* parent) : QObject(parent) {}

void RepositorySet::scan(const QString& folder, const Options& options, QObject* context,
                         std::function<void(const QStringList& roots)> done) {
    struct State {
        QString folder;
        Options options;
        std::vector<std::string> excludes;
        QStringList roots;
        int pending = 0;
        std::function<void(const QStringList&)> done;
        QPointer<QObject> context;
        std::function<void(const std::shared_ptr<State>&, const QString&, int)> list;
    };
    auto state = std::make_shared<State>();
    state->folder = folder.endsWith(u'/') && folder.size() > 1 ? folder.chopped(1) : folder;
    state->options = options;
    for (const QString& p : options.folderExcludes) state->excludes.push_back(p.toStdString());
    state->done = std::move(done);
    state->context = context;
    plumacode::FileSystem* fs = plumacode::FileSystem::forPath(folder);
    // Only the callbacks waiting hold the state: when the context goes, it goes with them.
    auto finish = [](const std::shared_ptr<State>& state) {
        if (--state->pending > 0) return;
        std::sort(state->roots.begin(), state->roots.end());
        auto done = std::move(state->done);
        done(state->roots);
    };
    state->list = [fs, finish](const std::shared_ptr<State>& state, const QString& dir, int depth) {
        if (!state->context) return;
        ++state->pending;
        fs->listDirectory(dir, state->context, [state, dir, depth, finish](QList<plumacode::FileEntry> entries, QString) {
            const bool repository = std::any_of(entries.cbegin(), entries.cend(),
                                                [](const plumacode::FileEntry& e) { return e.name == u".git"; });
            if (repository && depth > 0) {
                if (state->roots.size() < state->options.max) state->roots.append(dir);
            } else if (depth < state->options.depth && state->roots.size() < state->options.max) {
                for (const plumacode::FileEntry& e : std::as_const(entries)) {
                    // Hidden folders (.cache, .venv…) and dependencies hold no projects of one's own.
                    if (!e.isDir || e.name.startsWith(u'.') || e.name == u"node_modules") continue;
                    const QString path = dir + u'/' + e.name;
                    const std::string name = e.name.toStdString();
                    const std::string relative = path.mid(state->folder.size() + 1).toStdString();
                    if (plumacode::shared::matchesAny(state->excludes, name, relative)) continue;
                    state->list(state, path, depth + 1);
                }
            }
            finish(state);
        });
    };
    state->list(state, state->folder, 0);
}

void RepositorySet::setFolder(const QString& folder, const QString& program, const Options& options) {
    if (configured_ && folder == folder_ && program == program_ && options == options_) return;
    configured_ = true;
    const bool sameOne = folder == folder_;
    folder_ = folder;
    program_ = program;
    options_ = options;
    const int generation = ++generation_;
    queue_.clear();
    opening_ = 0;
    scanning_ = false;
    error_.clear();
    // The same folder again (its settings changed) keeps its repositories, connected: add() does
    // not connect one it has already.
    if (!sameOne) {
        clearEntries();
    }
    several_ = false;
    if (folder.isEmpty()) {
        clearEntries();
        searching_ = false;
        emit changed();
        return;
    }
    searching_ = true;
    GitRepository::find(folder, program, this, [this, folder, generation](GitRepository* repository, const QString& error) {
        if (generation != generation_) return;
        if (repository && sameFolder(repository->root(), folder)) {
            // A repository's folder: that one, as always (its submodules are its window's).
            clearEntries();
            add(folder, repository);
            searching_ = false;
            emit changed();
            return;
        }
        if (!repository) error_ = error;
        several_ = true;
        // Those found before (setFolder() again for other options) stay until the new search ends.
        entries_.removeIf([](const Entry& e) { return !e.repository; });
        if (repository) {
            entries_.removeIf([this](const Entry& e) {
                if (e.path != folder_) return false;
                letGo(e);
                return true;
            });
            add(folder, repository);
        }
        rescan();
    });
}

void RepositorySet::rescan() {
    if (!several_ || scanning_) return;
    if (options_.depth <= 0) {
        found({});
        return;
    }
    scanning_ = true;
    if (!searching_) {
        searching_ = true;
        emit changed();
    }
    const int generation = generation_;
    scan(folder_, options_, this, [this, generation](const QStringList& roots) {
        if (generation != generation_) return;
        scanning_ = false;
        found(roots);
    });
}

void RepositorySet::found(const QStringList& roots) {
    // Those that are gone go; the new ones are opened, a few at a time.
    const qsizetype before = entries_.size();
    entries_.removeIf([this, &roots](const Entry& e) {
        const bool gone = e.path != folder_ && !roots.contains(e.path);
        if (gone) letGo(e);
        return gone;
    });
    bool removed = entries_.size() != before;
    queue_.clear();
    for (const QString& root : roots)
        if (std::none_of(entries_.cbegin(), entries_.cend(), [&root](const Entry& e) { return e.path == root; })) queue_.append(root);
    if (removed) emit changed();
    openNext();
    finishIfDone();
}

void RepositorySet::openNext() {
    const int generation = generation_;
    while (opening_ < kOpenAtOnce && !queue_.isEmpty()) {
        const QString path = queue_.takeFirst();
        ++opening_;
        GitRepository::find(path, program_, this, [this, path, generation](GitRepository* repository, const QString&) {
            if (generation != generation_) return;
            auto opened = [this, path, generation, repository = QPointer<GitRepository>(repository)] {
                if (generation != generation_) return;
                --opening_;
                if (repository) add(path, repository);
                openNext();
                finishIfDone();
            };
            // One is open once it has been read the first time (6 or 7 git commands): the
            // limit is of those running, not only of those being looked for.
            if (!repository || repository->loaded()) return opened();
            // Read, or gone before that: whichever comes first, once.
            auto waits = std::make_shared<std::pair<QMetaObject::Connection, QMetaObject::Connection>>();
            auto once = [waits, opened] {
                disconnect(waits->first);
                disconnect(waits->second);
                opened();
            };
            waits->first = connect(repository, &GitRepository::changed, this, once);
            waits->second = connect(repository, &QObject::destroyed, this, once);
        });
    }
}

void RepositorySet::finishIfDone() {
    if (!searching_ || scanning_ || opening_ > 0 || !queue_.isEmpty()) return;
    searching_ = false;
    emit changed();
}

void RepositorySet::letGo(const Entry& e) {
    if (!e.repository) return;
    disconnect(e.repository, nullptr, this, nullptr);
    e.repository->release(this);
}

void RepositorySet::clearEntries() {
    for (const Entry& e : std::as_const(entries_)) letGo(e);
    entries_.clear();
}

void RepositorySet::add(const QString& path, GitRepository* repository) {
    for (const Entry& e : std::as_const(entries_))
        if (e.repository == repository) return;  // a worktree's .git file pointing at one found already
    Entry entry{path, repository};
    const auto at = std::lower_bound(entries_.begin(), entries_.end(), entry, [this](const Entry& a, const Entry& b) {
        // The folder's own first, then by path.
        if ((a.path == folder_) != (b.path == folder_)) return a.path == folder_;
        return a.path < b.path;
    });
    entries_.insert(at, entry);
    repository->hold(this);
    connect(repository, &GitRepository::changed, this, [this, repository] { emit repositoryChanged(repository); });
    emit changed();
}

QList<GitRepository*> RepositorySet::repositories() const {
    QList<GitRepository*> out;
    for (const Entry& e : entries_)
        if (e.repository) out.append(e.repository);
    return out;
}

GitRepository* RepositorySet::repositoryOf(const QString& path) const {
    if (path.isEmpty()) return nullptr;
    const Entry* best = nullptr;
    for (const Entry& e : entries_)
        if (e.repository && inside(path, e.path) && (!best || e.path.size() > best->path.size())) best = &e;
    if (best) return best->repository;
    // A file from elsewhere (opened on its own) in one of them, by the repository's own root.
    for (const Entry& e : entries_)
        if (e.repository && !e.repository->relativePath(path).isEmpty()) return e.repository;
    return nullptr;
}

QString RepositorySet::pathOf(const GitRepository* repository) const {
    for (const Entry& e : entries_)
        if (e.repository == repository) return e.path;
    return {};
}

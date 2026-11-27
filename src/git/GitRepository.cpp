// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "git/GitRepository.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QFile>
#include <QFileSystemWatcher>
#include <QHash>
#include <QTimer>

#include "git/GitRunner.h"

using namespace plumacode;

namespace {

QHash<QString, QPointer<GitRepository>>& registry() {
    static QHash<QString, QPointer<GitRepository>> repositories;
    return repositories;
}

// git's tree with nothing in it: what a repository without commits is compared with.
const char* const kEmptyTree = "4b825dc642cb6eb9a060e54bf8d69288fbee4904";

bool useTrash = true;

bool blockedByChanges(const QByteArray& err) {
    return err.contains("would be overwritten by checkout") || err.contains("would be overwritten by switch")
        || err.contains("would be overwritten by merge") || err.contains("Please commit your changes or stash them")
        || err.contains("cannot pull with rebase: You have unstaged changes")
        || err.contains("cannot pull with rebase: Your index contains uncommitted changes");
}

// GT-14: git's answer, the parts worth saying in the window.
GitRepository::Outcome outcomeOf(const GitRunner::Result& result) {
    GitRepository::Outcome o;
    o.ok = result.ok();
    o.cancelled = result.cancelled;
    if (o.ok || o.cancelled) return o;
    const QByteArray all = result.out + result.err;
    o.rejected = all.contains("[rejected]") || all.contains("non-fast-forward") || all.contains("fetch first");
    o.conflicts = all.contains("CONFLICT") || all.contains("Automatic merge failed") || all.contains("could not apply");
    o.message = result.message();
    if (o.message.isEmpty()) o.message = QString::fromUtf8(result.out).trimmed();
    return o;
}

}  // namespace

void GitRepository::find(const QString& folder, const QString& program, QObject* context,
                         std::function<void(GitRepository*, const QString&)> done) {
    if (!QFileInfo(folder).isDir()) {
        QTimer::singleShot(0, context, [done] { done(nullptr, QObject::tr("The folder does not exist.")); });
        return;
    }
    auto* runner = new GitRunner(folder, program, context);
    runner->read({QStringLiteral("rev-parse"), QStringLiteral("--show-toplevel"), QStringLiteral("--absolute-git-dir"),
                  QStringLiteral("--git-common-dir")},
                 [runner, folder, program, done](const GitRunner::Result& result) {
                     runner->deleteLater();
                     const QStringList lines = QString::fromUtf8(result.out).split(u'\n', Qt::SkipEmptyParts);
                     if (!result.ok() || lines.size() < 3) {
                         done(nullptr, result.started ? QObject::tr("The folder is not in a git repository.") : result.message());
                         return;
                     }
                     const QString root = QDir::cleanPath(lines[0]);
                     if (GitRepository* known = at(root)) {
                         done(known, {});
                         return;
                     }
                     const QString gitDir = QDir::cleanPath(lines[1]);
                     QString common = lines[2];
                     if (QDir::isRelativePath(common)) common = QDir(folder).absoluteFilePath(common);
                     auto* repository = new GitRepository(root, gitDir, QDir::cleanPath(common), program);
                     registry().insert(root, repository);
                     done(repository, {});
                 });
}

GitRepository* GitRepository::at(const QString& root) { return registry().value(QDir::cleanPath(root)); }

void GitRepository::setTrashForTesting(bool trash) { useTrash = trash; }

void GitRepository::forgetAllForTesting() {
    for (const QPointer<GitRepository>& r : std::as_const(registry()))
        if (r) delete r.data();
    registry().clear();
}

GitRepository::GitRepository(const QString& root, const QString& gitDir, const QString& commonDir, const QString& program)
    : QObject(QCoreApplication::instance()), root_(root), gitDir_(gitDir), commonDir_(commonDir) {
    runner_ = new GitRunner(root, program, this);
    refreshTimer_ = new QTimer(this);
    refreshTimer_->setSingleShot(true);
    refreshTimer_->setInterval(200);
    connect(refreshTimer_, &QTimer::timeout, this, &GitRepository::refreshNow);
    // A command of ours that changed the repository: read it again when it ends (the watcher
    // would too, but later and not on every system).
    connect(runner_, &GitRunner::writingChanged, this, [this](bool writing) {
        if (!writing) refresh();
    });
    // GT-15: what changed the repository, and the reads that failed (a status that could not
    // be read says why the window is empty).
    connect(runner_, &GitRunner::commandFinished, this, [this](const QStringList& args, const GitRunner::Result& result, bool write) {
        if (!write && result.ok()) return;
        Activity a{QDateTime::currentDateTime(), args, result, write};
        if (activity_.size() >= 200) activity_.removeFirst();
        activity_.append(a);
        emit activityAdded(a);
    });
    watch();
    refreshNow();
}

QString GitRepository::name() const { return QFileInfo(root_).fileName(); }

void GitRepository::setProgram(const QString& program) {
    if (program == runner_->program() || (program.isEmpty() && runner_->program() == u"git")) return;
    runner_->setProgram(program);
    refresh();
}

void GitRepository::watch() {
    // git replaces HEAD, the index and packed-refs by renaming a new file over them: the folder
    // changes. Branches are files under refs/ (in folders for "feature/x").
    watcher_ = new QFileSystemWatcher(this);
    QStringList paths{gitDir_};
    if (commonDir_ != gitDir_) paths.append(commonDir_);
    const QString refs = commonDir_ + QStringLiteral("/refs");
    if (QFileInfo(refs).isDir()) {
        paths.append(refs);
        QDirIterator it(refs, QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
        while (it.hasNext()) paths.append(it.next());
    }
    watcher_->addPaths(paths);
    connect(watcher_, &QFileSystemWatcher::directoryChanged, this, [this](const QString& path) {
        // A new folder of branches ("feature/"): watched too.
        if (path.startsWith(commonDir_ + QStringLiteral("/refs"))) {
            QDirIterator it(path, QDir::Dirs | QDir::NoDotAndDotDot);
            while (it.hasNext()) {
                const QString dir = it.next();
                if (!watcher_->directories().contains(dir)) watcher_->addPath(dir);
            }
        }
        refresh();
    });
}

void GitRepository::refresh() { refreshTimer_->start(); }

void GitRepository::refreshNow() {
    refreshTimer_->stop();
    if (reading_ > 0) {
        again_ = true;
        return;
    }
    reading_ = 4;
    auto finished = [this] {
        if (--reading_ > 0) return;
        loaded_ = true;
        emit changed();
        if (again_) {
            again_ = false;
            refresh();
        }
    };
    runner_->read({QStringLiteral("status"), QStringLiteral("--porcelain=v2"), QStringLiteral("-z"), QStringLiteral("--branch"),
                   QStringLiteral("--untracked-files=all")},
                  [this, finished](const GitRunner::Result& result) {
                      if (const auto status = result.ok() ? gitparse::parseStatus(result.out) : std::nullopt) {
                          status_ = *status;
                          lastError_.clear();
                      } else {
                          lastError_ = result.message();
                      }
                      finished();
                  });
    runner_->read({QStringLiteral("for-each-ref"), QStringLiteral("--format=") + QLatin1String(gitparse::kRefsFormat),
                   QStringLiteral("refs/heads"), QStringLiteral("refs/remotes"), QStringLiteral("refs/tags")},
                  [this, finished](const GitRunner::Result& result) {
                      if (result.ok()) refs_ = gitparse::parseRefs(result.out);
                      finished();
                  });
    runner_->read({QStringLiteral("remote")}, [this, finished](const GitRunner::Result& result) {
        if (result.ok()) remotes_ = QString::fromUtf8(result.out).split(u'\n', Qt::SkipEmptyParts);
        finished();
    });
    runner_->read({QStringLiteral("stash"), QStringLiteral("list"), QStringLiteral("-z"),
                   QStringLiteral("--format=") + QLatin1String(gitparse::kStashFormat)},
                  [this, finished](const GitRunner::Result& result) {
                      stashes_ = result.ok() ? gitparse::parseStashes(result.out) : QList<gitparse::Stash>();
                      finished();
                  });
}

void GitRepository::switchBranch(const QString& name, bool stash, OutcomeDone done) {
    withStash({QStringLiteral("switch"), QStringLiteral("--no-guess"), name}, stash, false, {}, std::move(done));
}

void GitRepository::withStash(const QStringList& args, bool stash, bool remote, GitRunner::Progress progress, OutcomeDone done) {
    auto run = [this, args, remote, progress](GitRunner::Done then) {
        if (remote) runner_->remote(args, std::move(then), progress, true);
        else runner_->write(args, std::move(then));
    };
    run([this, run, stash, done](const GitRunner::Result& result) {
        if (result.ok() || result.cancelled || !blockedByChanges(result.err)) {
            done(outcomeOf(result));
            return;
        }
        if (!stash) {
            Outcome o;
            o.blockedByChanges = true;
            o.message = result.message();
            done(o);
            return;
        }
        const QString from = status_.branch.isEmpty() ? status_.oid.left(7) : status_.branch;
        runner_->write({QStringLiteral("stash"), QStringLiteral("push"), QStringLiteral("--include-untracked"), QStringLiteral("-m"),
                        tr("PlumaCode: changes from %1").arg(from)},
                       [this, run, done](const GitRunner::Result& stashed) {
            if (!stashed.ok()) {
                done(outcomeOf(stashed));
                return;
            }
            run([this, done](const GitRunner::Result& again) {
                const Outcome outcome = outcomeOf(again);
                // The changes back in the working copy: after the command, or as they were if
                // it failed.
                runner_->write({QStringLiteral("stash"), QStringLiteral("pop")}, [outcome, done](const GitRunner::Result& popped) {
                    Outcome o = outcome;
                    if (o.ok && !popped.ok())
                        o.message = tr("It went well, but your changes did not apply cleanly afterwards: they are kept in "
                                       "the stash, and the files with conflicts are marked.");
                    done(o);
                });
            });
        });
    });
}

QString GitRepository::localFor(const QString& remoteName) const {
    QString byName;
    const QString shortName = remoteName.section(u'/', 1);
    for (const gitparse::Ref& ref : refs_) {
        if (ref.kind != gitparse::Ref::Kind::Local) continue;
        if (ref.upstream == remoteName) return ref.name;
        if (ref.name == shortName) byName = ref.name;
    }
    return byName;
}

void GitRepository::checkoutRemote(const QString& remoteName, bool stash, OutcomeDone done) {
    const QString local = localFor(remoteName);
    if (!local.isEmpty()) {
        switchBranch(local, stash, done);
        return;
    }
    // git makes the branch only once the files could change: nothing is left half done.
    withStash({QStringLiteral("switch"), QStringLiteral("--track"), remoteName}, stash, false, {}, std::move(done));
}

void GitRepository::diff(const gitparse::FileChange& file, const DiffOptions& options, DiffDone done) {
    QStringList args;
    if (file.untracked) {
        args = {QStringLiteral("diff"), QStringLiteral("--no-index")};
    } else {
        args = {QStringLiteral("diff"), status_.oid.isEmpty() ? QString::fromLatin1(kEmptyTree) : QStringLiteral("HEAD"),
                QStringLiteral("--find-renames"), QStringLiteral("--submodule=short")};
    }
    args << QStringLiteral("--no-ext-diff") << QStringLiteral("--no-color") << QStringLiteral("--src-prefix=a/")
         << QStringLiteral("--dst-prefix=b/") << QStringLiteral("-U%1").arg(options.context);
    if (options.ignoreWhitespace) args << QStringLiteral("--ignore-all-space");
    args << QStringLiteral("--");
    if (file.untracked) args << QStringLiteral("/dev/null");
    else if (!file.originalPath.isEmpty()) args << file.originalPath;
    args << file.path;
    runner_->read(args, [done, untracked = file.untracked](const GitRunner::Result& result) {
        // `diff --no-index` ends with 1 when the files differ, which they do.
        if (!result.started || (result.exitCode != 0 && !(untracked && result.exitCode == 1))) {
            done({}, false, result.message());
            return;
        }
        QByteArrayView out = result.out;
        const bool truncated = out.size() > kMaxDiffBytes;
        if (truncated) out = out.first(out.first(kMaxDiffBytes).lastIndexOf('\n') + 1);
        done(gitparse::parseDiff(out), truncated, {});
    }, QStringLiteral("diff"));
}

void GitRepository::headVersion(const QString& path, std::function<void(const QByteArray&, bool)> done) {
    runner_->read({QStringLiteral("show"), QStringLiteral("HEAD:") + path}, [done](const GitRunner::Result& result) {
        done(result.ok() ? result.out : QByteArray(), result.ok());
    }, QStringLiteral("head"));
}

void GitRepository::changes(const gitparse::FileChange& file, const DiffOptions& options, std::function<void(const FileChanges&)> done) {
    QStringList common{QStringLiteral("--no-ext-diff"), QStringLiteral("--no-color"), QStringLiteral("--src-prefix=a/"),
                       QStringLiteral("--dst-prefix=b/"), QStringLiteral("-U%1").arg(options.context)};
    if (options.ignoreWhitespace) common << QStringLiteral("--ignore-all-space");
    // A file in conflict, or one git does not follow: one diff, shown as not staged.
    if (file.untracked || file.conflicted) {
        diff(file, options, [done](const QList<gitparse::FileDiff>& d, bool truncated, const QString& error) {
            done({{}, d, truncated, error});
        });
        return;
    }
    auto result = std::make_shared<FileChanges>();
    auto left = std::make_shared<int>(int(file.hasStaged()) + int(file.hasUnstaged()));
    if (*left == 0) {
        QTimer::singleShot(0, this, [done] { done({}); });
        return;
    }
    auto read = [this, result, left, done](QStringList args, bool staged, const QString& key) {
        runner_->read(args, [result, left, done, staged](const GitRunner::Result& r) {
            if (!r.ok()) {
                result->error = r.message();
            } else {
                QByteArrayView out = r.out;
                if (out.size() > kMaxDiffBytes) {
                    result->truncated = true;
                    out = out.first(out.first(kMaxDiffBytes).lastIndexOf('\n') + 1);
                }
                (staged ? result->staged : result->unstaged) = gitparse::parseDiff(out);
            }
            if (--*left == 0) done(*result);
        }, key);
    };
    if (file.hasStaged()) {
        QStringList args{QStringLiteral("diff"), QStringLiteral("--cached"),
                         status_.oid.isEmpty() ? QString::fromLatin1(kEmptyTree) : QStringLiteral("HEAD"), QStringLiteral("--find-renames"),
                         QStringLiteral("--submodule=short")};
        args << common << QStringLiteral("--");
        if (!file.originalPath.isEmpty()) args << file.originalPath;
        args << file.path;
        read(args, true, QStringLiteral("diffStaged"));
    }
    if (file.hasUnstaged()) {
        QStringList args{QStringLiteral("diff"), QStringLiteral("--submodule=short")};
        args << common << QStringLiteral("--") << file.path;
        read(args, false, QStringLiteral("diffUnstaged"));
    }
}

namespace {

void report(GitRepository::Done done, const GitRunner::Result& result) {
    if (done) done(result.ok(), result.ok() ? QString() : result.message());
}

}  // namespace

void GitRepository::stage(const QStringList& paths, Done done) {
    if (paths.isEmpty()) return done ? done(true, {}) : void();
    // -A: a deleted file is staged as deleted.
    runner_->write(QStringList{QStringLiteral("add"), QStringLiteral("-A"), QStringLiteral("--")} + paths,
                   [done](const GitRunner::Result& r) { report(done, r); });
}

void GitRepository::unstage(const QStringList& paths, Done done) {
    if (paths.isEmpty()) return done ? done(true, {}) : void();
    // Before the first commit there is no HEAD to take the index back to.
    const QStringList args = status_.oid.isEmpty()
        ? QStringList{QStringLiteral("rm"), QStringLiteral("--cached"), QStringLiteral("-r"), QStringLiteral("-q"), QStringLiteral("--")}
        : QStringList{QStringLiteral("restore"), QStringLiteral("--staged"), QStringLiteral("--")};
    runner_->write(args + paths, [done](const GitRunner::Result& r) { report(done, r); });
}

void GitRepository::applyPatch(const QByteArray& patch, bool cached, bool reverse, Done done) {
    if (patch.isEmpty()) return done ? done(true, {}) : void();
    QStringList args{QStringLiteral("apply"), QStringLiteral("--whitespace=nowarn"), QStringLiteral("--recount")};
    if (cached) args << QStringLiteral("--cached");
    if (reverse) args << QStringLiteral("--reverse");
    args << QStringLiteral("-");
    runner_->write(args, [done](const GitRunner::Result& r) { report(done, r); }, patch);
}

void GitRepository::discard(const QList<gitparse::FileChange>& files, Done done) {
    QStringList restore;  // in HEAD: back as they were there
    QStringList forget;   // new in the index: out of it, then to the trash
    QStringList trash;    // not followed, or new: to the trash
    for (const gitparse::FileChange& f : files) {
        if (f.untracked) {
            trash << f.path;
        } else if (f.staged == 'A' || status_.oid.isEmpty()) {
            forget << f.path;
            trash << f.path;
        } else {
            restore << f.path;
            // Renamed: the old name comes back from HEAD, the new one goes.
            if (!f.originalPath.isEmpty()) restore << f.originalPath;
        }
    }
    auto toTrash = [this, trash]() -> QString {
        QStringList failed;
        for (const QString& path : trash) {
            const QString full = QDir(root_).filePath(path);
            if (!QFileInfo::exists(full)) continue;
            if (!(useTrash && QFile::moveToTrash(full)) && !QFile::remove(full)) failed << path;
        }
        return failed.isEmpty() ? QString() : tr("Could not delete %1.").arg(failed.join(QStringLiteral(", ")));
    };
    auto errors = std::make_shared<QStringList>();
    auto finish = [this, errors, toTrash, done] {
        const QString trashed = toTrash();
        if (!trashed.isEmpty()) errors->append(trashed);
        refresh();
        if (done) done(errors->isEmpty(), errors->join(u'\n'));
    };
    auto collect = [errors](const GitRunner::Result& r) {
        if (!r.ok()) errors->append(r.message());
    };
    if (!forget.isEmpty())
        runner_->write(QStringList{QStringLiteral("rm"), QStringLiteral("--cached"), QStringLiteral("-q"), QStringLiteral("-f"), QStringLiteral("--")} + forget,
                       collect);
    if (!restore.isEmpty())
        runner_->write(QStringList{QStringLiteral("restore"), QStringLiteral("--source=HEAD"), QStringLiteral("--staged"),
                                   QStringLiteral("--worktree"), QStringLiteral("--")} + restore,
                       collect);
    runner_->afterWrites(finish);
}

void GitRepository::commit(const QString& message, bool amend, Done done) {
    QStringList args{QStringLiteral("commit"), QStringLiteral("--cleanup=whitespace"), QStringLiteral("-F"), QStringLiteral("-")};
    if (amend) args << QStringLiteral("--amend");
    runner_->write(args, [done](const GitRunner::Result& r) { report(done, r); }, message.toUtf8());
}

void GitRepository::lastCommitMessage(std::function<void(const QString&)> done) {
    if (status_.oid.isEmpty()) {
        QTimer::singleShot(0, this, [done] { done({}); });
        return;
    }
    runner_->read({QStringLiteral("log"), QStringLiteral("-1"), QStringLiteral("--format=%B")}, [done](const GitRunner::Result& r) {
        done(r.ok() ? QString::fromUtf8(r.out).trimmed() : QString());
    });
}

void GitRepository::fetch(bool ask, OutcomeDone done, GitRunner::Progress progress) {
    runner_->remote({QStringLiteral("fetch"), QStringLiteral("--all"), QStringLiteral("--prune"), QStringLiteral("--progress")},
                    [done](const GitRunner::Result& r) {
                        if (done) done(outcomeOf(r));
                    },
                    std::move(progress), ask);
}

void GitRepository::pull(bool rebase, bool stash, OutcomeDone done, GitRunner::Progress progress) {
    if (status_.branch.isEmpty() || status_.upstream.isEmpty()) {
        Outcome o;
        o.message = status_.branch.isEmpty() ? tr("HEAD is not on a branch: there is nothing to pull into.")
                                             : tr("%1 follows no remote branch. Push it first to publish it.").arg(status_.branch);
        QTimer::singleShot(0, this, [done, o] { done(o); });
        return;
    }
    QStringList args{QStringLiteral("pull"), QStringLiteral("--progress")};
    args << (rebase ? QStringLiteral("--rebase") : QStringLiteral("--no-rebase"));
    withStash(args, stash, true, std::move(progress), std::move(done));
}

void GitRepository::push(OutcomeDone done, GitRunner::Progress progress) {
    const QString branch = status_.branch;
    QStringList args{QStringLiteral("push"), QStringLiteral("--progress")};
    if (branch.isEmpty()) {
        Outcome o;
        o.message = tr("HEAD is not on a branch: there is nothing to push.");
        QTimer::singleShot(0, this, [done, o] { done(o); });
        return;
    }
    if (status_.upstream.isEmpty()) {
        // Published, and followed from then on.
        const QString remote = remotes_.contains(QStringLiteral("origin")) ? QStringLiteral("origin") : remotes_.value(0);
        if (remote.isEmpty()) {
            Outcome o;
            o.message = tr("The repository has no remote to push to.");
            QTimer::singleShot(0, this, [done, o] { done(o); });
            return;
        }
        args << QStringLiteral("--set-upstream") << remote << branch;
    }
    runner_->remote(args, [done](const GitRunner::Result& r) { done(outcomeOf(r)); }, std::move(progress), true);
}

void GitRepository::cancel() { runner_->cancel(); }

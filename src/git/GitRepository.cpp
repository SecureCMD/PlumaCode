// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "git/GitRepository.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QFile>
#include <QFileSystemWatcher>
#include <QHash>
#include <QJsonArray>
#include <QRegularExpression>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QTimer>

#include "fs/FileSystem.h"
#include "fs/Paths.h"
#include "git/GitRunner.h"
#include "remote/Connection.h"
#include "remote/RemoteFileSystem.h"
#include "remote/RemotePath.h"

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

// QA-04: the finds running, by folder and program, and who waits for each. A file opened in a
// window with its folder asked three times at once (the folder, the line's blame, the pull
// request's comments): git ran once for each.
struct FindWaiter {
    QPointer<QObject> context;
    bool withoutContext = false;  // called always
    std::function<void(GitRepository*, const QString&)> done;
};
QHash<QString, QList<FindWaiter>>& findsRunning() {
    static QHash<QString, QList<FindWaiter>> running;
    return running;
}

}  // namespace

void GitRepository::find(const QString& folder, const QString& program, QObject* context,
                         std::function<void(GitRepository*, const QString&)> done) {
    // GT-44: on a server, the agent runs the server's git; a file stands for its folder.
    if (const auto remote = remote::parse(paths::absolute(folder))) {
        const QString destination = remote->destination;
        // From Git → Recent Repositories, before any window connected to the server.
        if (remote::Connection::to(destination)->state() == remote::Connection::State::Disconnected)
            remote::Connection::to(destination)->open();
        FileSystem::forPath(folder)->stat(paths::absolute(folder), context,
                                          [folder = paths::absolute(folder), destination, context, done](FileInfo info, FileResult result) {
            if (!result.ok() || !info.exists) {
                done(nullptr, result.ok() ? QObject::tr("The folder does not exist.") : result.message);
                return;
            }
            const QString dir = info.isDir ? folder : paths::parent(folder);
            auto* runner = new GitRunner(dir, {}, context);
            runner->read({QStringLiteral("rev-parse"), QStringLiteral("--show-toplevel"), QStringLiteral("--absolute-git-dir"),
                          QStringLiteral("--git-common-dir")},
                         [runner, dir, destination, done](const GitRunner::Result& result) {
                runner->deleteLater();
                const QStringList lines = QString::fromUtf8(result.out).split(u'\n', Qt::SkipEmptyParts);
                if (!result.ok() || lines.size() < 3) {
                    if (!result.started) done(nullptr, QObject::tr("git is not installed on the server."));
                    else if (result.exitCode == -1) done(nullptr, result.message());
                    else done(nullptr, QObject::tr("The folder is not in a git repository."));
                    return;
                }
                const QString root = remote::join(destination, QDir::cleanPath(lines[0]));
                if (GitRepository* known = at(root)) {
                    done(known, {});
                    return;
                }
                QString common = lines[2];
                if (QDir::isRelativePath(common)) common = remote::parse(dir)->path + u'/' + common;
                auto* repository = new GitRepository(root, QDir::cleanPath(lines[1]), QDir::cleanPath(common), {});
                registry().insert(root, repository);
                done(repository, {});
            });
        });
        return;
    }
    if (!QFileInfo(folder).isDir()) {
        QTimer::singleShot(0, context, [done] { done(nullptr, QObject::tr("The folder does not exist.")); });
        return;
    }
    const QString key = program + u'\n' + QDir::cleanPath(folder);
    QList<FindWaiter>& waiters = findsRunning()[key];
    waiters.append({context, context == nullptr, std::move(done)});
    if (waiters.size() > 1) return;  // asked already: it answers them all
    auto* runner = new GitRunner(folder, program, qApp);
    runner->read({QStringLiteral("rev-parse"), QStringLiteral("--show-toplevel"), QStringLiteral("--absolute-git-dir"),
                  QStringLiteral("--git-common-dir")},
                 [runner, key, folder, program](const GitRunner::Result& result) {
                     runner->deleteLater();
                     GitRepository* repository = nullptr;
                     QString error;
                     const QStringList lines = QString::fromUtf8(result.out).split(u'\n', Qt::SkipEmptyParts);
                     if (!result.ok() || lines.size() < 3) {
                         error = result.started ? QObject::tr("The folder is not in a git repository.") : result.message();
                     } else if (GitRepository* known = at(QDir::cleanPath(lines[0]))) {
                         repository = known;
                     } else {
                         const QString root = QDir::cleanPath(lines[0]);
                         const QString gitDir = QDir::cleanPath(lines[1]);
                         QString common = lines[2];
                         if (QDir::isRelativePath(common)) common = QDir(folder).absoluteFilePath(common);
                         repository = new GitRepository(root, gitDir, QDir::cleanPath(common), program);
                         registry().insert(root, repository);
                     }
                     // A waiter's answer may let the repository go: the others get nullptr then.
                     const QPointer<GitRepository> found(repository);
                     for (const FindWaiter& waiter : findsRunning().take(key))
                         if (waiter.context || waiter.withoutContext) waiter.done(found.data(), error);
                 });
}

GitRepository* GitRepository::at(const QString& root) {
    return registry().value(paths::isRemote(root) ? paths::absolute(root) : QDir::cleanPath(root));
}

void GitRepository::setTrashForTesting(bool trash) { useTrash = trash; }

void GitRepository::forgetAllForTesting() {
    for (const QPointer<GitRepository>& r : std::as_const(registry()))
        if (r) delete r.data();
    registry().clear();
}

void GitRepository::hold(QObject* user) {
    if (!user || holders_.contains(user)) return;
    holders_.insert(user);
    connect(user, &QObject::destroyed, this, [this, user] { release(user); });
}

void GitRepository::release(QObject* user) {
    if (!holders_.remove(user)) return;
    disconnect(user, &QObject::destroyed, this, nullptr);
    if (!holders_.isEmpty()) return;
    // Let go and taken again in the same turn (a side bar reading its folder again): it stays.
    QTimer::singleShot(0, this, [this] {
        if (!holders_.isEmpty()) return;
        for (auto it = registry().begin(); it != registry().end();) {
            if (it.value() == this) it = registry().erase(it);
            else ++it;
        }
        deleteLater();
    });
}

GitRepository::GitRepository(const QString& root, const QString& gitDir, const QString& commonDir, const QString& program)
    : QObject(QCoreApplication::instance()), root_(root), gitDir_(gitDir), commonDir_(commonDir) {
    if (const auto remote = remote::parse(root)) {
        destination_ = remote->destination;
        serverRoot_ = remote->path;
    }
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
        // `config --get-regexp` finding nothing (no git-flow) ends with 1: not a failure.
        if (!write && result.exitCode == 1 && args.value(0) == u"config") return;
        Activity a{QDateTime::currentDateTime(), args, result, write};
        if (activity_.size() >= 200) activity_.removeFirst();
        activity_.append(a);
        emit activityAdded(a);
    });
    watch();
    refreshNow();
}

QString GitRepository::name() const { return paths::fileName(root_); }

QString GitRepository::filePath(const QString& relative) const {
    if (relative.isEmpty()) return root_;
    return isRemote() ? root_ + u'/' + relative : QDir(root_).filePath(relative);
}

QString GitRepository::relativePath(const QString& path) const {
    if (!isRemote()) {
        if (paths::isRemote(path)) return {};
        const QString relative = QDir(root_).relativeFilePath(path);
        return relative.startsWith(QLatin1String("..")) || QDir::isAbsolutePath(relative) ? QString() : relative;
    }
    const QString full = paths::absolute(path);
    return full.startsWith(root_ + u'/') ? full.mid(root_.size() + 1) : QString();
}

QString GitRepository::fullPath(const QString& absolute) const {
    return isRemote() && !paths::isRemote(absolute) ? remote::join(destination_, absolute) : absolute;
}

QString GitRepository::gitPath(const QString& name) const {
    return isRemote() ? remote::join(destination_, gitDir_ + u'/' + name) : gitDir_ + u'/' + name;
}

bool GitRepository::exists(const QString& path) const {
    return isRemote() ? present_.contains(path) : QFileInfo::exists(path);
}

void GitRepository::existing(const QStringList& relative, std::function<void(const QSet<QString>& files, const QSet<QString>& any)> done) {
    if (!isRemote()) {
        QSet<QString> files, any;
        for (const QString& p : relative) {
            const QFileInfo info(QDir(root_).filePath(p));
            if (info.exists()) any.insert(p);
            if (info.isFile()) files.insert(p);
        }
        done(files, any);
        return;
    }
    struct Found {
        QSet<QString> files, any;
        qsizetype left = 0;
    };
    auto found = std::make_shared<Found>();
    found->left = relative.size();
    if (relative.isEmpty()) {
        QTimer::singleShot(0, this, [done] { done({}, {}); });
        return;
    }
    for (const QString& p : relative) {
        FileSystem::forPath(root_)->stat(filePath(p), this, [found, p, done](FileInfo info, FileResult) {
            if (info.exists) found->any.insert(p);
            if (info.exists && !info.isDir) found->files.insert(p);
            if (--found->left == 0) done(found->files, found->any);
        });
    }
}

void GitRepository::workingFile(const QString& path, std::function<void(const QByteArray&, bool found)> done) {
    if (!isRemote()) {
        QFile f(filePath(path));
        const bool ok = f.open(QIODevice::ReadOnly);
        const QByteArray bytes = ok ? f.readAll() : QByteArray();
        QTimer::singleShot(0, this, [done, bytes, ok] { done(bytes, ok); });
        return;
    }
    FileSystem::forPath(root_)->readFile(filePath(path), this, {}, [done](QByteArray bytes, FileInfo, FileResult result) {
        done(bytes, result.ok());
    });
}

void GitRepository::removeFiles(const QStringList& relative, std::function<void(const QStringList& failed)> done) {
    if (!isRemote()) {
        QStringList failed;
        for (const QString& path : relative) {
            const QString full = filePath(path);
            if (!QFileInfo::exists(full)) continue;
            if (!(useTrash && QFile::moveToTrash(full)) && !QFile::remove(full)) failed << path;
        }
        done(failed);
        return;
    }
    // On a server there is no trash: the files are deleted.
    auto failed = std::make_shared<QStringList>();
    auto left = std::make_shared<qsizetype>(relative.size());
    if (relative.isEmpty()) return done({});
    auto* fs = static_cast<remote::RemoteFileSystem*>(FileSystem::forPath(root_));
    for (const QString& path : relative) {
        fs->removeFile(filePath(path), this, [failed, left, path, done](FileResult result) {
            if (!result.ok() && result.code != FileResult::NotFound) failed->append(path);
            if (--*left == 0) done(*failed);
        });
    }
}

void GitRepository::setProgram(const QString& program) {
    if (program == runner_->program() || (program.isEmpty() && runner_->program() == u"git")) return;
    runner_->setProgram(program);
    refresh();
}

void GitRepository::watch() {
    if (isRemote()) {
        // GT-44: the agent watches the same folders on the server (not every folder of branches:
        // the window reads it all again when it comes to the front, and after our commands).
        remoteWatcher_ = FileSystem::forPath(root_)->createWatcher(this);
        QStringList dirs{gitDir_};
        if (commonDir_ != gitDir_) dirs.append(commonDir_);
        dirs << commonDir_ + QStringLiteral("/refs/heads") << commonDir_ + QStringLiteral("/refs/tags");
        for (const QString& d : dirs) remoteWatcher_->addDirectory(remote::join(destination_, d));
        connect(remoteWatcher_, &FileWatcher::directoryChanged, this, &GitRepository::refresh);
        return;
    }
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
    // GT-44: on a server, `submodule status` runs every time (it says nothing without
    // submodules), and the files that say what is half done are looked at with the rest.
    const bool hasSubmodules = isRemote() || QFileInfo::exists(root_ + QStringLiteral("/.gitmodules"));
    reading_ = (hasSubmodules ? 7 : 6) + (isRemote() ? 2 : 0);
    if (!hasSubmodules) submodules_.clear();
    auto finished = [this] {
        if (--reading_ > 0) return;
        loaded_ = true;
        emit changed();
        if (again_) {
            again_ = false;
            refresh();
        }
    };
    if (isRemote()) {
        static const QStringList kMarkers{QStringLiteral("MERGE_HEAD"), QStringLiteral("rebase-merge"), QStringLiteral("rebase-apply"),
                                          QStringLiteral("CHERRY_PICK_HEAD"), QStringLiteral("REVERT_HEAD")};
        auto found = std::make_shared<QSet<QString>>();
        auto left = std::make_shared<qsizetype>(kMarkers.size());
        for (const QString& m : kMarkers) {
            const QString path = gitPath(m);
            FileSystem::forPath(root_)->stat(path, this, [this, found, left, path, finished](FileInfo info, FileResult) {
                if (info.exists) found->insert(path);
                if (--*left > 0) return;
                present_ = *found;
                finished();
            });
        }
        FileSystem::forPath(root_)->readFile(flowStateFile(), this, {}, [this, finished](QByteArray bytes, FileInfo, FileResult result) {
            flowState_ = result.ok() ? bytes : QByteArray();
            finished();
        });
    }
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
    // GT-20: none set: exit code 1, and the defaults.
    runner_->read({QStringLiteral("config"), QStringLiteral("--get-regexp"), QStringLiteral("^gitflow\\.")},
                  [this, finished](const GitRunner::Result& result) {
                      flowConfig_ = gitflow::parseConfig(result.ok() ? result.out : QByteArray());
                      finished();
                  });
    // GT-43.
    if (hasSubmodules) {
        runner_->read({QStringLiteral("submodule"), QStringLiteral("status")}, [this, finished](const GitRunner::Result& result) {
            submodules_ = result.ok() ? gitparse::parseSubmodules(result.out) : QList<gitparse::Submodule>();
            finished();
        });
    }
    runner_->read({QStringLiteral("worktree"), QStringLiteral("list"), QStringLiteral("--porcelain")}, [this, finished](const GitRunner::Result& result) {
        worktrees_ = result.ok() ? gitparse::parseWorktrees(result.out) : QList<gitparse::Worktree>();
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
    auto errors = std::make_shared<QStringList>();
    auto finish = [this, errors, trash, done] {
        removeFiles(trash, [this, errors, done](const QStringList& failed) {
            if (!failed.isEmpty()) errors->append(tr("Could not delete %1.").arg(failed.join(QStringLiteral(", "))));
            refresh();
            if (done) done(errors->isEmpty(), errors->join(u'\n'));
        });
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

// GT-20..GT-22 ------------------------------------------------------------------------------

QString GitRepository::flowStateFile() const { return gitPath(QStringLiteral("plumacode-flow")); }

QByteArray GitRepository::readFlowState() const {
    if (isRemote()) return flowState_;
    QFile f(flowStateFile());
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

void GitRepository::writeFlowState(const QByteArray& bytes) {
    if (isRemote()) {
        // Kept here at once; on the server soon after (read again with the rest).
        flowState_ = bytes;
        if (bytes.isEmpty())
            static_cast<remote::RemoteFileSystem*>(FileSystem::forPath(root_))->removeFile(flowStateFile(), this, [](FileResult) {});
        else
            FileSystem::forPath(root_)->writeFile(flowStateFile(), bytes, std::nullopt, this, [](FileInfo, FileResult) {});
        return;
    }
    if (bytes.isEmpty()) {
        QFile::remove(flowStateFile());
        return;
    }
    QSaveFile f(flowStateFile());
    if (f.open(QIODevice::WriteOnly)) {
        f.write(bytes);
        f.commit();
    }
}

bool GitRepository::merging() const { return exists(gitPath(QStringLiteral("MERGE_HEAD"))); }

bool GitRepository::rebasing() const {
    return exists(gitPath(QStringLiteral("rebase-merge"))) || exists(gitPath(QStringLiteral("rebase-apply")));
}

namespace {

QJsonObject saveStep(const gitflow::Step& s) {
    return {{QStringLiteral("arguments"), QJsonArray::fromStringList(s.arguments)},
            {QStringLiteral("remote"), s.remote},
            {QStringLiteral("merge"), s.merge}};
}

gitflow::Step loadStep(const QJsonObject& o) {
    gitflow::Step s;
    for (const QJsonValue& v : o.value(QStringLiteral("arguments")).toArray()) s.arguments << v.toString();
    s.remote = o.value(QStringLiteral("remote")).toBool();
    s.merge = o.value(QStringLiteral("merge")).toBool();
    return s;
}

struct FlowState {
    QString title;
    QList<gitflow::Step> steps;  // the first: the one that stopped
    bool conflict = false;       // it stopped with conflicts: once resolved, it counts as done
};

std::optional<FlowState> readState(const QByteArray& bytes) {
    if (bytes.isEmpty()) return std::nullopt;
    const QJsonObject o = QJsonDocument::fromJson(bytes).object();
    FlowState state;
    state.title = o.value(QStringLiteral("title")).toString();
    state.conflict = o.value(QStringLiteral("conflict")).toBool();
    for (const QJsonValue& v : o.value(QStringLiteral("steps")).toArray()) state.steps << loadStep(v.toObject());
    if (state.steps.isEmpty()) return std::nullopt;
    return state;
}

}  // namespace

QString GitRepository::flowStopped() const {
    const auto state = readState(readFlowState());
    return state ? state->title : QString();
}

void GitRepository::runSteps(const QString& title, QList<gitflow::Step> steps, OutcomeDone done, GitRunner::Progress progress) {
    if (steps.isEmpty()) {
        writeFlowState({});
        refresh();
        done({true, false, false, false, false, {}});
        return;
    }
    const gitflow::Step step = steps.first();
    auto next = [this, title, steps, done, progress, step](const GitRunner::Result& result) {
        if (result.ok()) {
            runSteps(title, steps.mid(1), done, progress);
            return;
        }
        Outcome o = outcomeOf(result);
        o.conflicts = o.conflicts || (step.merge && (merging() || rebasing()));
        // What is left, to go on from there (flowFinish() drops it when nothing was done yet).
        {
            QJsonArray list;
            for (const gitflow::Step& s : steps) list.append(saveStep(s));
            writeFlowState(QJsonDocument(QJsonObject{{QStringLiteral("title"), title},
                                                     {QStringLiteral("conflict"), o.conflicts},
                                                     {QStringLiteral("steps"), list}})
                               .toJson());
        }
        refresh();
        done(o);
    };
    if (step.remote) runner_->remote(step.arguments, next, progress, true);
    else runner_->write(step.arguments, next);
}

void GitRepository::flowInit(const gitflow::Config& config, OutcomeDone done) {
    QList<gitflow::Step> steps;
    for (const QStringList& c : gitflow::configCommands(config)) steps.append({c, false, false});
    bool hasDevelopment = false;
    for (const gitparse::Ref& r : refs_)
        if (r.kind == gitparse::Ref::Kind::Local && r.name == config.development) hasDevelopment = true;
    if (!hasDevelopment) steps.append({{QStringLiteral("branch"), config.development, config.production}, false, false});
    if (status_.branch != config.development) steps.append({{QStringLiteral("switch"), config.development}, false, false});
    // Nothing to go on with if it fails: it is all quick and the first steps cannot fail.
    runSteps(tr("Initialize git-flow"), steps, [this, done](const Outcome& o) {
        writeFlowState({});
        done(o);
    }, {});
}

void GitRepository::flowStart(gitflow::Kind kind, const QString& name, OutcomeDone done) {
    runSteps(QString(), gitflow::startSteps(flowConfig_, kind, name), [this, done](const Outcome& o) {
        writeFlowState({});
        done(o);
    }, {});
}

void GitRepository::flowFinish(gitflow::Kind kind, const QString& name, const gitflow::FinishOptions& options, OutcomeDone done,
                               GitRunner::Progress progress) {
    const QString what = kind == gitflow::Kind::Feature ? tr("Finish feature %1").arg(name)
                       : kind == gitflow::Kind::Release ? tr("Finish release %1").arg(name)
                                                        : tr("Finish hotfix %1").arg(name);
    const QList<gitflow::Step> steps = gitflow::finishSteps(flowConfig_, kind, name, options);
    // Failing before any merge (a branch that is not there…) leaves nothing half done: no
    // state to go on with.
    runSteps(what, steps, [this, steps, done](const Outcome& o) {
        if (!o.ok && !o.conflicts) {
            if (const auto state = readState(readFlowState())) {
                bool merged = false;
                for (qsizetype i = 0; i < steps.size() - state->steps.size(); ++i) merged = merged || steps[i].merge;
                if (!merged) writeFlowState({});
            }
        }
        done(o);
    }, std::move(progress));
}

void GitRepository::flowContinue(OutcomeDone done, GitRunner::Progress progress) {
    const auto state = readState(readFlowState());
    if (!state) {
        QTimer::singleShot(0, this, [done] { done({true, false, false, false, false, {}}); });
        return;
    }
    bool conflicted = false;
    for (const gitparse::FileChange& f : status_.files) conflicted = conflicted || f.conflicted;
    if (conflicted) {
        Outcome o;
        o.conflicts = true;
        o.message = tr("Some files are still in conflict. Resolve them and stage them first.");
        QTimer::singleShot(0, this, [done, o] { done(o); });
        return;
    }
    QList<gitflow::Step> steps = state->steps;
    if (state->conflict) {
        // The step that stopped, finished by hand or here: the merge's commit, or the rebase
        // going on.
        steps.removeFirst();
        if (rebasing()) steps.prepend({{QStringLiteral("rebase"), QStringLiteral("--continue")}, false, true});
        else if (merging()) steps.prepend({{QStringLiteral("commit"), QStringLiteral("--no-edit")}, false, false});
    }
    runSteps(state->title, steps, std::move(done), std::move(progress));
}

void GitRepository::flowAbort(OutcomeDone done) {
    writeFlowState({});
    QStringList args;
    if (rebasing()) args = {QStringLiteral("rebase"), QStringLiteral("--abort")};
    else if (merging()) args = {QStringLiteral("merge"), QStringLiteral("--abort")};
    if (args.isEmpty()) {
        refresh();
        QTimer::singleShot(0, this, [done] { done({true, false, false, false, false, {}}); });
        return;
    }
    runner_->write(args, [done](const GitRunner::Result& r) { done(outcomeOf(r)); });
}

// GT-30, GT-31 -------------------------------------------------------------------------------

void GitRepository::log(const LogQuery& q, LogDone done) {
    QString format = QString::fromLatin1(q.lines.isEmpty() ? gitlog::kLogFormat : gitlog::kPatchLogFormat);
    // GT-42: the reflog's own words ("checkout: moving from main to x") as the subject.
    if (q.reflog) format.replace(QStringLiteral("%s%x1e"), QStringLiteral("%gs%x1e"));
    QStringList args{QStringLiteral("log"), QStringLiteral("--format=") + format, QStringLiteral("--decorate=short"),
                     QStringLiteral("-n"), QString::number(q.count), QStringLiteral("--skip=") + QString::number(q.skip)};
    if (q.reflog) args << QStringLiteral("-g");
    if (!q.lines.isEmpty()) args << QStringLiteral("-L") + q.lines;
    // A file's history across its renames (git follows one path at a time).
    const bool follow = !q.path.isEmpty() && !q.all && q.lines.isEmpty();
    if (!q.grep.isEmpty()) args << QStringLiteral("-i") << QStringLiteral("--fixed-strings") << QStringLiteral("--grep=") + q.grep;
    if (!q.author.isEmpty()) args << QStringLiteral("-i") << QStringLiteral("--author=") + QRegularExpression::escape(q.author);
    if (q.all) args << QStringLiteral("--branches") << QStringLiteral("--remotes") << QStringLiteral("--tags") << QStringLiteral("HEAD");
    else if (!q.ref.isEmpty()) args << q.ref;
    else if (status_.oid.isEmpty()) {
        // Nothing committed yet: no history.
        QTimer::singleShot(0, this, [done] { done({}, {}); });
        return;
    }
    if (q.lines.isEmpty()) {
        args << QStringLiteral("--");
        if (!q.path.isEmpty()) args << q.path;
    }
    auto run = [this, done](const QStringList& args) {
        runner_->read(args, [done](const GitRunner::Result& r) {
            if (!r.ok()) done({}, r.message());
            else done(gitlog::parseLog(r.out), {});
        }, QStringLiteral("log"));
    };
    if (!follow) return run(args);
    if (!isRemote()) {
        if (QFileInfo(QDir(root_).filePath(q.path)).isFile()) args.insert(args.indexOf(QStringLiteral("--")), QStringLiteral("--follow"));
        return run(args);
    }
    existing({q.path}, [args, q, run](const QSet<QString>& files, const QSet<QString>&) mutable {
        if (files.contains(q.path)) args.insert(args.indexOf(QStringLiteral("--")), QStringLiteral("--follow"));
        run(args);
    });
}

void GitRepository::commitDetail(const QString& oid, const DiffOptions& options, std::function<void(const CommitDetail&)> done) {
    auto detail = std::make_shared<CommitDetail>();
    runner_->read({QStringLiteral("show"), QStringLiteral("-s"), QStringLiteral("--format=%H%x00%P%x00%an%x00%ae%x00%at%x00%D%x00%cn%x00%ct%x00%B"), oid},
                  [this, detail, oid, options, done](const GitRunner::Result& r) {
        if (!r.ok()) {
            detail->error = r.message();
            done(*detail);
            return;
        }
        const QList<QByteArray> f = r.out.split('\0');
        if (f.size() < 9) {
            detail->error = tr("git said something unexpected about %1.").arg(oid);
            done(*detail);
            return;
        }
        gitlog::Commit& c = detail->commit;
        c.oid = QString::fromLatin1(f[0]);
        c.parents = QString::fromLatin1(f[1]).split(u' ', Qt::SkipEmptyParts);
        c.author = QString::fromUtf8(f[2]);
        c.email = QString::fromUtf8(f[3]);
        c.date = f[4].toLongLong();
        for (const QString& ref : QString::fromUtf8(f[5]).split(QStringLiteral(", "), Qt::SkipEmptyParts)) c.refs << ref.trimmed();
        detail->committer = QString::fromUtf8(f[6]);
        detail->commitDate = f[7].toLongLong();
        detail->message = QString::fromUtf8(f[8]).trimmed();
        c.subject = detail->message.section(u'\n', 0, 0);
        QStringList args{QStringLiteral("diff"), c.parents.isEmpty() ? QString::fromLatin1(kEmptyTree) : c.parents.first(), c.oid,
                         QStringLiteral("--find-renames"), QStringLiteral("--submodule=short"), QStringLiteral("--no-ext-diff"),
                         QStringLiteral("--no-color"), QStringLiteral("--src-prefix=a/"), QStringLiteral("--dst-prefix=b/"),
                         QStringLiteral("-U%1").arg(options.context)};
        if (options.ignoreWhitespace) args << QStringLiteral("--ignore-all-space");
        runner_->read(args, [detail, done](const GitRunner::Result& d) {
            if (!d.ok()) {
                detail->error = d.message();
            } else {
                QByteArrayView out = d.out;
                if (out.size() > kMaxDiffBytes) {
                    detail->truncated = true;
                    out = out.first(out.first(kMaxDiffBytes).lastIndexOf('\n') + 1);
                }
                detail->diff = gitparse::parseDiff(out);
            }
            done(*detail);
        }, QStringLiteral("commitDiff"));
    }, QStringLiteral("commit"));
}

// GT-32..GT-34 -------------------------------------------------------------------------------

void GitRepository::run(const QStringList& arguments, OutcomeDone done) {
    runner_->write(arguments, [done](const GitRunner::Result& r) {
        if (done) done(outcomeOf(r));
    });
}

void GitRepository::runRemote(const QStringList& arguments, OutcomeDone done, GitRunner::Progress progress) {
    runner_->remote(arguments, [done](const GitRunner::Result& r) {
        if (done) done(outcomeOf(r));
    }, std::move(progress), true);
}

bool GitRepository::picking() const {
    return exists(gitPath(QStringLiteral("CHERRY_PICK_HEAD"))) || exists(gitPath(QStringLiteral("REVERT_HEAD")));
}

// GT-40 --------------------------------------------------------------------------------------

GitRepository::Operation GitRepository::operation() const {
    if (rebasing()) return Operation::Rebase;
    if (merging()) return Operation::Merge;
    if (exists(gitPath(QStringLiteral("CHERRY_PICK_HEAD")))) return Operation::CherryPick;
    if (exists(gitPath(QStringLiteral("REVERT_HEAD")))) return Operation::Revert;
    return Operation::None;
}

void GitRepository::continueOperation(OutcomeDone done) {
    for (const gitparse::FileChange& f : status_.files) {
        if (!f.conflicted) continue;
        Outcome o;
        o.conflicts = true;
        o.message = tr("Some files are still in conflict. Resolve them and stage them first.");
        QTimer::singleShot(0, this, [done, o] { done(o); });
        return;
    }
    switch (operation()) {
    case Operation::Rebase: run({QStringLiteral("rebase"), QStringLiteral("--continue")}, std::move(done)); break;
    case Operation::Merge: run({QStringLiteral("commit"), QStringLiteral("--no-edit")}, std::move(done)); break;
    case Operation::CherryPick: run({QStringLiteral("cherry-pick"), QStringLiteral("--continue")}, std::move(done)); break;
    case Operation::Revert: run({QStringLiteral("revert"), QStringLiteral("--continue")}, std::move(done)); break;
    case Operation::None: QTimer::singleShot(0, this, [done] { done({true, false, false, false, false, {}}); }); break;
    }
}

void GitRepository::abortOperation(OutcomeDone done) {
    QString command;
    switch (operation()) {
    case Operation::Rebase: command = QStringLiteral("rebase"); break;
    case Operation::Merge: command = QStringLiteral("merge"); break;
    case Operation::CherryPick: command = QStringLiteral("cherry-pick"); break;
    case Operation::Revert: command = QStringLiteral("revert"); break;
    case Operation::None: break;
    }
    if (command.isEmpty()) {
        QTimer::singleShot(0, this, [done] { done({true, false, false, false, false, {}}); });
        return;
    }
    run({command, QStringLiteral("--abort")}, std::move(done));
}

void GitRepository::resolve(const QStringList& paths, Resolution resolution, std::function<void(bool, const QString&)> done) {
    if (paths.isEmpty()) return done ? done(true, {}) : void();
    auto errors = std::make_shared<QStringList>();
    if (resolution != Resolution::AsIs) {
        // In a rebase, the commit being made again is "theirs" to git.
        const bool rebase = rebasing();
        const bool ours = (resolution == Resolution::Mine) != rebase;
        for (const QString& path : paths) {
            runner_->write({QStringLiteral("checkout"), ours ? QStringLiteral("--ours") : QStringLiteral("--theirs"), QStringLiteral("--"), path},
                           [this, path, errors](const GitRunner::Result& r) {
                if (r.ok()) return;
                // That side deleted the file: resolved by deleting it.
                if (r.err.contains("does not have")) {
                    runner_->write({QStringLiteral("rm"), QStringLiteral("-q"), QStringLiteral("--"), path}, [errors](const GitRunner::Result& rm) {
                        if (!rm.ok()) errors->append(rm.message());
                    });
                } else {
                    errors->append(r.message());
                }
            });
        }
    }
    runner_->afterWrites([this, paths, errors, done] {
        existing(paths, [this, paths, errors, done](const QSet<QString>&, const QSet<QString>& any) {
        // Staged: resolved (a deleted one is already out of the index).
        QStringList present;
        for (const QString& p : paths)
            if (any.contains(p)) present << p;
        auto finish = [errors, done] {
            if (done) done(errors->isEmpty(), errors->join(u'\n'));
        };
        if (present.isEmpty()) {
            finish();
            return;
        }
        runner_->write(QStringList{QStringLiteral("add"), QStringLiteral("--")} + present, [errors, finish](const GitRunner::Result& r) {
            if (!r.ok()) errors->append(r.message());
            finish();
        });
        });
    });
}

// GT-41 --------------------------------------------------------------------------------------

void GitRepository::snapshotIndex(std::function<void(const QString&)> done) {
    runner_->write({QStringLiteral("write-tree")}, [done](const GitRunner::Result& r) {
        done(r.ok() ? QString::fromLatin1(r.out).trimmed() : QString());
    });
}

void GitRepository::restoreIndex(const QString& tree, OutcomeDone done) {
    run({QStringLiteral("read-tree"), tree}, std::move(done));
}

void GitRepository::saveFiles(const QStringList& paths, std::function<void(const QList<SavedFile>&)> done) {
    auto saved = std::make_shared<QList<SavedFile>>();
    auto save = [this, paths, saved, done](const QSet<QString>& files) {
        for (const QString& path : paths) {
            if (!files.contains(path)) {
                saved->append({path, {}});
                continue;
            }
            runner_->write({QStringLiteral("hash-object"), QStringLiteral("-w"), QStringLiteral("--"), path},
                           [saved, path](const GitRunner::Result& r) {
                if (r.ok()) saved->append({path, QString::fromLatin1(r.out).trimmed()});
            });
        }
        runner_->afterWrites([saved, done] { done(*saved); });
    };
    if (!isRemote()) {
        QSet<QString> files;
        for (const QString& path : paths)
            if (QFileInfo(QDir(root_).filePath(path)).isFile()) files.insert(path);
        return save(files);
    }
    existing(paths, [save](const QSet<QString>& files, const QSet<QString>&) { save(files); });
}

void GitRepository::restoreFiles(const QList<SavedFile>& files, std::function<void(bool, const QString&)> done) {
    auto errors = std::make_shared<QStringList>();
    if (isRemote()) {
        // GT-44: the same through the agent; the writes go one after the other.
        auto left = std::make_shared<qsizetype>(files.size() + 1);
        auto one = [this, left, errors, done] {
            if (--*left > 0) return;
            refresh();
            done(errors->isEmpty(), errors->join(u'\n'));
        };
        for (const SavedFile& f : files) {
            const QString full = filePath(f.path);
            if (f.blob.isEmpty()) {
                runner_->afterWrites([this, full, one] {
                    static_cast<remote::RemoteFileSystem*>(FileSystem::forPath(root_))->removeFile(full, this, [one](FileResult) { one(); });
                });
                continue;
            }
            runner_->write({QStringLiteral("cat-file"), QStringLiteral("blob"), f.blob}, [this, full, errors, one](const GitRunner::Result& r) {
                if (!r.ok()) {
                    errors->append(r.message());
                    return one();
                }
                FileSystem::forPath(root_)->writeFile(full, r.out, std::nullopt, this, [full, errors, one](FileInfo, FileResult result) {
                    if (!result.ok()) errors->append(tr("Could not write %1.").arg(paths::display(full)));
                    one();
                });
            });
        }
        runner_->afterWrites(one);
        return;
    }
    for (const SavedFile& f : files) {
        const QString full = QDir(root_).filePath(f.path);
        if (f.blob.isEmpty()) {
            runner_->afterWrites([full] { QFile::remove(full); });
            continue;
        }
        runner_->write({QStringLiteral("cat-file"), QStringLiteral("blob"), f.blob}, [full, errors](const GitRunner::Result& r) {
            if (!r.ok()) {
                errors->append(r.message());
                return;
            }
            QDir().mkpath(QFileInfo(full).absolutePath());
            QSaveFile out(full);
            if (!out.open(QIODevice::WriteOnly) || out.write(r.out) != r.out.size() || !out.commit())
                errors->append(tr("Could not write %1.").arg(full));
        });
    }
    runner_->afterWrites([this, errors, done] {
        refresh();
        done(errors->isEmpty(), errors->join(u'\n'));
    });
}

// GT-42 --------------------------------------------------------------------------------------

void GitRepository::blame(const QString& path, std::function<void(const QList<gitparse::BlameLine>&, const QString&)> done) {
    runner_->read({QStringLiteral("blame"), QStringLiteral("--porcelain"), QStringLiteral("--"), path}, [done](const GitRunner::Result& r) {
        if (!r.ok()) done({}, r.message());
        else done(gitparse::parseBlame(r.out), {});
    }, QStringLiteral("blame:") + path);  // one per file: two windows at once both get theirs
}

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "git/GitRepository.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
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

bool blockedByChanges(const QByteArray& err) {
    return err.contains("would be overwritten by checkout") || err.contains("would be overwritten by switch")
        || err.contains("Please commit your changes or stash them");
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
    reading_ = 3;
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
    runner_->read({QStringLiteral("stash"), QStringLiteral("list"), QStringLiteral("-z"),
                   QStringLiteral("--format=") + QLatin1String(gitparse::kStashFormat)},
                  [this, finished](const GitRunner::Result& result) {
                      stashes_ = result.ok() ? gitparse::parseStashes(result.out) : QList<gitparse::Stash>();
                      finished();
                  });
}

void GitRepository::switchBranch(const QString& name, bool stash, OutcomeDone done) {
    switchWith({QStringLiteral("switch"), QStringLiteral("--no-guess"), name}, stash, std::move(done));
}

void GitRepository::switchWith(const QStringList& args, bool stash, OutcomeDone done) {
    runner_->write(args, [this, args, stash, done](const GitRunner::Result& result) {
        if (result.ok()) {
            done({true, false, {}});
            return;
        }
        if (!blockedByChanges(result.err)) {
            done({false, false, result.message()});
            return;
        }
        if (!stash) {
            done({false, true, result.message()});
            return;
        }
        const QString from = status_.branch.isEmpty() ? status_.oid.left(7) : status_.branch;
        runner_->write({QStringLiteral("stash"), QStringLiteral("push"), QStringLiteral("--include-untracked"), QStringLiteral("-m"),
                        tr("PlumaCode: changes from %1").arg(from)},
                       [this, args, done](const GitRunner::Result& stashed) {
            if (!stashed.ok()) {
                done({false, false, stashed.message()});
                return;
            }
            runner_->write(args, [this, done](const GitRunner::Result& switched) {
                const bool ok = switched.ok();
                const QString switchError = switched.message();
                // The changes back in the working copy: on the new branch, or on the old one
                // if that failed.
                runner_->write({QStringLiteral("stash"), QStringLiteral("pop")}, [ok, switchError, done](const GitRunner::Result& popped) {
                    if (!ok) done({false, false, switchError});
                    else if (!popped.ok())
                        done({true, false, tr("The branch changed, but your changes did not apply cleanly on it: they "
                                              "are kept in the stash, and the files with conflicts are marked.")});
                    else done({true, false, {}});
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
    switchWith({QStringLiteral("switch"), QStringLiteral("--track"), remoteName}, stash, std::move(done));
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

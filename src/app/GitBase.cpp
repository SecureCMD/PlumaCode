// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "app/GitBase.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QProcess>

#include <git2.h>

#include <memory>
#include <mutex>

#include "core/ProcessEnvironment.h"

namespace git {

namespace {

QString lastError() {
    const git_error* e = git_error_last();
    return e && e->message ? QString::fromUtf8(e->message) : QString();
}

Base builtin(const QString& file) {
    static std::once_flag init;
    std::call_once(init, [] { git_libgit2_init(); });  // for the life of the process
    Base base;
    const QFileInfo info(file);
    const QString dir = info.absolutePath();
    git_buf found = {};
    if (git_repository_discover(&found, QFile::encodeName(dir).constData(), 0, nullptr) != 0) return base;
    const QByteArray repoPath(found.ptr, qsizetype(found.size));
    git_buf_dispose(&found);
    git_repository* opened = nullptr;
    if (git_repository_open(&opened, repoPath.constData()) != 0) {
        base.state = Base::State::Failed;
        base.reason = lastError();
        return base;
    }
    std::unique_ptr<git_repository, decltype(&git_repository_free)> repo(opened, git_repository_free);
    const char* workdir = git_repository_workdir(repo.get());
    if (!workdir) return base;  // a bare repository: no files of its own
    base.gitDir = QDir::cleanPath(QFile::decodeName(git_repository_path(repo.get())));
    // The path inside the work tree, with the links of both resolved (/tmp, /var on macOS).
    const QString root = QFileInfo(QFile::decodeName(workdir)).canonicalFilePath();
    const QString canonical = info.canonicalFilePath();
    if (root.isEmpty() || canonical.isEmpty() || !canonical.startsWith(root + u'/')) {
        base.state = Base::State::Untracked;
        return base;
    }
    const QByteArray relative = canonical.mid(root.size() + 1).toUtf8();
    git_index* rawIndex = nullptr;
    if (git_repository_index(&rawIndex, repo.get()) != 0) {
        base.state = Base::State::Failed;
        base.reason = lastError();
        return base;
    }
    std::unique_ptr<git_index, decltype(&git_index_free)> index(rawIndex, git_index_free);
    const git_index_entry* entry = git_index_get_bypath(index.get(), relative.constData(), 0);
    if (!entry) {
        base.state = Base::State::Untracked;
        return base;
    }
    git_blob* rawBlob = nullptr;
    if (git_blob_lookup(&rawBlob, repo.get(), &entry->id) != 0) {
        base.state = Base::State::Failed;
        base.reason = lastError();
        return base;
    }
    std::unique_ptr<git_blob, decltype(&git_blob_free)> blob(rawBlob, git_blob_free);
    base.state = Base::State::Tracked;
    base.content = QByteArray(static_cast<const char*>(git_blob_rawcontent(blob.get())), qsizetype(git_blob_rawsize(blob.get())));
    return base;
}

// Runs git in `dir`; false if it could not run at all (`reason` says why).
bool runGit(const QString& program, const QString& dir, const QStringList& arguments, QByteArray* out, int* exitCode,
            QString* reason) {
    QProcess process;
    process.setWorkingDirectory(dir);
    // Only reads: `git status` would otherwise take the index's lock to refresh it, and taking
    // it changes the git folder the side bar watches, which asks for the status again, and so on
    // (and a commit in the terminal at that moment fails).
    QProcessEnvironment env = plumacode::systemEnvironment();
    env.insert(QStringLiteral("GIT_OPTIONAL_LOCKS"), QStringLiteral("0"));
    env.insert(QStringLiteral("GIT_TERMINAL_PROMPT"), QStringLiteral("0"));
    process.setProcessEnvironment(env);
    process.start(program.isEmpty() ? QStringLiteral("git") : program, arguments, QIODevice::ReadOnly);
    if (!process.waitForStarted(5000)) {
        *reason = QCoreApplication::translate("git", "%1 could not be started: %2")
                      .arg(program.isEmpty() ? QStringLiteral("git") : program, process.errorString());
        return false;
    }
    process.closeWriteChannel();
    if (!process.waitForFinished(15000)) {
        process.kill();
        process.waitForFinished(1000);
        *reason = QCoreApplication::translate("git", "git took too long");
        return false;
    }
    *out = process.readAllStandardOutput();
    *exitCode = process.exitStatus() == QProcess::NormalExit ? process.exitCode() : -1;
    return true;
}

Base system(const QString& file, const QString& program) {
    Base base;
    const QFileInfo info(file);
    const QString dir = info.absolutePath();
    QByteArray out;
    int code = 0;
    if (!runGit(program, dir, {QStringLiteral("rev-parse"), QStringLiteral("--absolute-git-dir")}, &out, &code, &base.reason)) {
        base.state = Base::State::Failed;
        return base;
    }
    if (code != 0) return base;  // not in a repository
    base.gitDir = QDir::cleanPath(QString::fromUtf8(out.trimmed()));
    // ":./name": the index's version of the file, by its path from here.
    if (!runGit(program, dir, {QStringLiteral("cat-file"), QStringLiteral("blob"), QStringLiteral(":./") + info.fileName()},
                &out, &code, &base.reason)) {
        base.state = Base::State::Failed;
        return base;
    }
    if (code != 0) {
        base.state = Base::State::Untracked;
        return base;
    }
    base.state = Base::State::Tracked;
    base.content = out;
    return base;
}

}  // namespace

Base indexVersion(const QString& file, Backend backend, const QString& program) {
    return backend == Backend::Builtin ? builtin(file) : system(file, program);
}

QHash<QString, QChar> status(const QString& folder, Backend backend, const QString& program, QString* gitDir) {
    QHash<QString, QChar> out;
    const QString root = QFileInfo(folder).canonicalFilePath();
    if (root.isEmpty()) return out;
    // Paths come from the repository's top; those inside `folder` are kept, from `folder`.
    auto keep = [&](const QString& top, const QString& fromTop, QChar what) {
        const QString full = QDir::cleanPath(top + u'/' + fromTop);
        if (full.startsWith(root + u'/')) out.insert(full.mid(root.size() + 1), what);
    };
    if (backend == Backend::Builtin) {
        static std::once_flag init;
        std::call_once(init, [] { git_libgit2_init(); });
        git_buf found = {};
        if (git_repository_discover(&found, QFile::encodeName(root).constData(), 0, nullptr) != 0) return out;
        const QByteArray repoPath(found.ptr, qsizetype(found.size));
        git_buf_dispose(&found);
        git_repository* opened = nullptr;
        if (git_repository_open(&opened, repoPath.constData()) != 0) return out;
        std::unique_ptr<git_repository, decltype(&git_repository_free)> repo(opened, git_repository_free);
        const char* workdir = git_repository_workdir(repo.get());
        if (!workdir) return out;
        if (gitDir) *gitDir = QDir::cleanPath(QFile::decodeName(git_repository_path(repo.get())));
        const QString top = QFileInfo(QFile::decodeName(workdir)).canonicalFilePath();
        git_status_options options = GIT_STATUS_OPTIONS_INIT;
        options.show = GIT_STATUS_SHOW_INDEX_AND_WORKDIR;
        // As `git status`: a file whose times changed but not its content is hashed once, and the
        // index keeps that it is the same; otherwise every refresh hashed it again (a tracked
        // image of 1 GB, each time anything in the folder changed). If the index cannot be
        // written (git holds its lock), without.
        options.flags = GIT_STATUS_OPT_INCLUDE_UNTRACKED | GIT_STATUS_OPT_RECURSE_UNTRACKED_DIRS | GIT_STATUS_OPT_EXCLUDE_SUBMODULES |
                        GIT_STATUS_OPT_UPDATE_INDEX;
        git_status_list* rawList = nullptr;
        if (git_status_list_new(&rawList, repo.get(), &options) != 0) {
            options.flags &= ~unsigned(GIT_STATUS_OPT_UPDATE_INDEX);
            if (git_status_list_new(&rawList, repo.get(), &options) != 0) return out;
        }
        std::unique_ptr<git_status_list, decltype(&git_status_list_free)> list(rawList, git_status_list_free);
        for (size_t i = 0; i < git_status_list_entrycount(list.get()); ++i) {
            const git_status_entry* e = git_status_byindex(list.get(), i);
            const git_diff_delta* delta = e->index_to_workdir ? e->index_to_workdir : e->head_to_index;
            if (!delta || !delta->new_file.path) continue;
            QChar what = u'M';
            if (e->status & GIT_STATUS_WT_NEW) what = u'U';
            else if (e->status & GIT_STATUS_INDEX_NEW) what = u'A';
            if (e->status & (GIT_STATUS_IGNORED | GIT_STATUS_WT_DELETED | GIT_STATUS_INDEX_DELETED)) continue;
            keep(top, QString::fromUtf8(delta->new_file.path), what);
        }
        return out;
    }
    QByteArray text;
    int code = 0;
    QString reason;
    if (!runGit(program, root, {QStringLiteral("rev-parse"), QStringLiteral("--show-toplevel"), QStringLiteral("--absolute-git-dir")},
                &text, &code, &reason) ||
        code != 0)
        return out;
    const QList<QByteArray> lines = text.trimmed().split('\n');
    if (lines.size() < 2) return out;
    const QString top = QFileInfo(QString::fromUtf8(lines[0].trimmed())).canonicalFilePath();
    if (gitDir) *gitDir = QDir::cleanPath(QString::fromUtf8(lines[1].trimmed()));
    if (!runGit(program, root, {QStringLiteral("status"), QStringLiteral("--porcelain=v1"), QStringLiteral("-z"), QStringLiteral("-uall")},
                &text, &code, &reason) ||
        code != 0)
        return out;
    // "XY path\0", and for a rename "XY new\0old\0".
    const QList<QByteArray> entries = text.split('\0');
    for (qsizetype i = 0; i < entries.size(); ++i) {
        const QByteArray& e = entries[i];
        if (e.size() < 4) continue;
        const char x = e[0];
        const char y = e[1];
        if (x == 'R' || x == 'C') ++i;  // the old path follows
        if (x == 'D' || y == 'D' || x == '!') continue;
        const QChar what = x == '?' ? u'U' : x == 'A' ? u'A' : u'M';
        keep(top, QString::fromUtf8(e.mid(3)), what);
    }
    return out;
}

}  // namespace git

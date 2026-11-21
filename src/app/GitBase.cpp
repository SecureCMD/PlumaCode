// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "app/GitBase.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QProcess>

#include <git2.h>

#include <memory>
#include <mutex>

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

}  // namespace git

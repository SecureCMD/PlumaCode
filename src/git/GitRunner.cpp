// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "git/GitRunner.h"

#include <QHash>
#include <QProcess>
#include <QProcessEnvironment>

namespace {

QProcessEnvironment environment(bool write) {
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("LC_ALL"), QStringLiteral("C"));
    env.insert(QStringLiteral("LANGUAGE"), QStringLiteral("C"));
    // Never wait for a password on a terminal there is none of (GT-14 asks in a dialog).
    env.insert(QStringLiteral("GIT_TERMINAL_PROMPT"), QStringLiteral("0"));
    env.insert(QStringLiteral("GIT_PAGER"), QStringLiteral("cat"));
    env.insert(QStringLiteral("GIT_EDITOR"), QStringLiteral("true"));
    // Reading the status refreshes the index if it can, which takes its lock: then a commit in
    // the terminal at that moment fails. Reads leave the index alone.
    if (!write) env.insert(QStringLiteral("GIT_OPTIONAL_LOCKS"), QStringLiteral("0"));
    return env;
}

QString gitProgram(const QString& program) { return program.isEmpty() ? QStringLiteral("git") : program; }

}  // namespace

QString GitRunner::Result::message() const {
    if (!started) return QObject::tr("git could not run. Is it installed?");
    QString text = QString::fromUtf8(err).trimmed();
    if (text.isEmpty()) text = QString::fromUtf8(out).trimmed();
    return text;
}

GitRunner::GitRunner(const QString& workTree, const QString& program, QObject* parent)
    : QObject(parent), workTree_(workTree), program_(program) {}

GitRunner::~GitRunner() {
    // The processes are children: they are killed with it, and their callbacks never run.
    for (QProcess* p : findChildren<QProcess*>()) {
        p->disconnect(this);
        p->disconnect();
        p->kill();
        p->waitForFinished(1000);
    }
}

void GitRunner::setProgram(const QString& program) { program_ = program; }

QString GitRunner::program() const { return gitProgram(program_); }

QStringList GitRunner::baseArguments() {
    return {QStringLiteral("-c"), QStringLiteral("core.quotepath=false"), QStringLiteral("-c"), QStringLiteral("color.ui=false"),
            QStringLiteral("--no-pager")};
}

QProcess* GitRunner::start(const QStringList& arguments, bool write, Done done, const QByteArray& input) {
    auto* process = new QProcess(this);
    process->setWorkingDirectory(workTree_);
    process->setProcessEnvironment(environment(write));
    process->setProgram(program());
    process->setArguments(baseArguments() + arguments);
    auto finish = [this, process, arguments, write, done](bool started) {
        Result result;
        result.started = started;
        if (started) {
            result.exitCode = process->exitStatus() == QProcess::NormalExit ? process->exitCode() : -1;
            result.out = process->readAllStandardOutput();
            result.err = process->readAllStandardError();
        }
        process->deleteLater();
        emit commandFinished(arguments, result, write);
        if (done) done(result);
    };
    connect(process, &QProcess::finished, this, [finish] { finish(true); });
    // A crash still ends with finished(); only a process that never started does not.
    connect(process, &QProcess::errorOccurred, this, [finish](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) finish(false);
    });
    if (input.isEmpty()) {
        process->start(QIODevice::ReadOnly);
    } else {
        process->start(QIODevice::ReadWrite);
        process->write(input);
        process->closeWriteChannel();
    }
    return process;
}

void GitRunner::read(const QStringList& arguments, Done done, const QString& key) {
    if (!key.isEmpty()) {
        if (QProcess* old = keyed_.value(key)) {
            // Its answer is no longer wanted; it goes once it has ended.
            old->disconnect(this);
            connect(old, &QProcess::finished, old, &QObject::deleteLater);
            old->kill();
        }
    }
    QProcess* process = start(arguments, false, std::move(done));
    if (!key.isEmpty()) keyed_.insert(key, process);
}

void GitRunner::write(const QStringList& arguments, Done done, const QByteArray& input) {
    const bool was = writing();
    queue_.append({arguments, std::move(done), input});
    if (!writing_) next();
    if (!was) emit writingChanged(true);
}

void GitRunner::next() {
    if (queue_.isEmpty()) {
        emit writingChanged(false);
        return;
    }
    Pending pending = queue_.takeFirst();
    if (pending.arguments.isEmpty()) {  // afterWrites()
        if (pending.done) pending.done({});
        next();
        return;
    }
    writing_ = start(pending.arguments, true, [this, done = std::move(pending.done)](const Result& result) {
        writing_ = nullptr;
        if (done) done(result);
        next();
    }, pending.input);
}

void GitRunner::afterWrites(std::function<void()> done) {
    if (!writing()) {
        done();
        return;
    }
    queue_.append({{}, [done](const Result&) { done(); }, {}});
}

GitRunner::Result GitRunner::runNow(const QString& program, const QString& dir, const QStringList& arguments, int timeoutMs) {
    Result result;
    QProcess process;
    process.setWorkingDirectory(dir);
    process.setProcessEnvironment(environment(false));
    process.start(gitProgram(program), baseArguments() + arguments, QIODevice::ReadOnly);
    if (!process.waitForStarted(timeoutMs)) return result;
    result.started = true;
    if (!process.waitForFinished(timeoutMs)) {
        process.kill();
        process.waitForFinished(1000);
        return result;
    }
    result.exitCode = process.exitStatus() == QProcess::NormalExit ? process.exitCode() : -1;
    result.out = process.readAllStandardOutput();
    result.err = process.readAllStandardError();
    return result;
}

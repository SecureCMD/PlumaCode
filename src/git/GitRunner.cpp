// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "git/GitRunner.h"

#include <QHash>
#include <QProcess>
#include <QCoreApplication>
#include <QProcessEnvironment>
#include <QSet>
#include <QVariant>

#include <memory>

#include "core/ProcessEnvironment.h"
#include "remote/Connection.h"
#include "remote/RemotePath.h"
#include "shared/Protocol.h"

namespace protocol = plumacode::shared::protocol;

namespace {

// GT-44: a git command on a server, as a request to its agent. Destroyed while running, it asks
// the agent to stop it.
class RemoteJob : public QObject {
public:
    RemoteJob(plumacode::remote::Connection* connection, QObject* parent) : QObject(parent), connection_(connection) {}
    ~RemoteJob() override {
        // Quietly: the reply would run now, on this job and its runner being destroyed.
        if (running && connection_) connection_->cancel(id, true);
    }
    void stop() {
        if (running && connection_) connection_->cancel(id);
    }

    QPointer<plumacode::remote::Connection> connection_;
    uint32_t id = 0;
    bool running = true;
    bool cancelled = false;
};

// The variables every git command gets, here and on servers.
QList<std::pair<QString, QString>> gitVariables(bool write) {
    QList<std::pair<QString, QString>> v{
        {QStringLiteral("LC_ALL"), QStringLiteral("C")},
        {QStringLiteral("LANGUAGE"), QStringLiteral("C")},
        // Never wait for a password on a terminal there is none of (GT-14 asks in a dialog).
        {QStringLiteral("GIT_TERMINAL_PROMPT"), QStringLiteral("0")},
        {QStringLiteral("GIT_PAGER"), QStringLiteral("cat")},
        {QStringLiteral("GIT_EDITOR"), QStringLiteral("true")},
    };
    // Reading the status refreshes the index if it can, which takes its lock: then a commit in
    // the terminal at that moment fails. Reads leave the index alone.
    if (!write) v.append({QStringLiteral("GIT_OPTIONAL_LOCKS"), QStringLiteral("0")});
    return v;
}

// git rewrites a progress line with '\r': the last piece with words is the news.
void reportProgress(const QByteArray& more, const GitRunner::Progress& progress) {
    QByteArray copy = more;
    const QList<QByteArray> pieces = copy.replace('\r', '\n').split('\n');
    for (qsizetype i = pieces.size() - 1; i >= 0; --i) {
        if (const QByteArray piece = pieces[i].trimmed(); !piece.isEmpty()) {
            progress(QString::fromUtf8(piece));
            return;
        }
    }
}

QProcessEnvironment environment(bool write) {
    QProcessEnvironment env = plumacode::systemEnvironment();
    for (const auto& [name, value] : gitVariables(write)) env.insert(name, value);
    return env;
}

QString gitProgram(const QString& program) { return program.isEmpty() ? QStringLiteral("git") : program; }

// RM-05: the reads of git on this computer running at once, in the whole program. A folder of
// repositories asked for 6 or 7 of each at the same time (over 300 files open with 12 of them:
// macOS gives a program from the Dock 256), and they only competed for the cores.
constexpr int kMaxReads = 8;
QSet<QProcess*>& runningReads() {
    static QSet<QProcess*> running;
    return running;
}
QList<QPointer<QProcess>>& waitingReads() {
    static QList<QPointer<QProcess>> waiting;
    return waiting;
}

void launch(QProcess* process) {
    const QByteArray input = process->property("input").toByteArray();
    if (input.isEmpty()) {
        process->start(QIODevice::ReadOnly);
    } else {
        process->start(QIODevice::ReadWrite);
        process->write(input);
        process->closeWriteChannel();
    }
}

// The read has ended (or will never run): the next one waiting starts.
void readEnded(QProcess* process) {
    if (!runningReads().remove(process)) return;
    while (runningReads().size() < kMaxReads && !waitingReads().isEmpty()) {
        const QPointer<QProcess> next = waitingReads().takeFirst();
        if (!next) continue;
        runningReads().insert(next.data());
        launch(next.data());
    }
}

}  // namespace

int GitRunner::readsRunning() { return int(runningReads().size()); }
int GitRunner::readsWaiting() { return int(waitingReads().size()); }

QString GitRunner::Result::message() const {
    if (!started) return QObject::tr("git could not run. Is it installed?");
    QString text = QString::fromUtf8(err).trimmed();
    if (text.isEmpty()) text = QString::fromUtf8(out).trimmed();
    return text;
}

GitRunner::GitRunner(const QString& workTree, const QString& program, QObject* parent)
    : QObject(parent), workTree_(workTree), program_(program) {
    if (const auto remote = plumacode::remote::parse(workTree)) {
        destination_ = remote->destination;
        serverPath_ = remote->path;
    }
}

GitRunner::~GitRunner() {
    // The processes are children: they are killed with it, and their callbacks never run. The
    // agent is asked to stop the commands on servers (RemoteJob's destructor).
    // All of them out of the queue and deaf first: one ending lets the next waiting read start,
    // and that could be one of these. Started now in a folder that is gone, it failed at once,
    // and its callback ran on the owner being destroyed (heap corruption on macOS).
    const QList<QProcess*> processes = findChildren<QProcess*>();
    for (QProcess* p : processes) {
        waitingReads().removeAll(p);
        p->disconnect(this);
        p->disconnect();
    }
    for (QProcess* p : processes) {
        readEnded(p);
        p->kill();
        p->waitForFinished(1000);
    }
}

void GitRunner::stop(QObject* job, bool cancelled) {
    if (auto* process = qobject_cast<QProcess*>(job)) {
        if (cancelled) process->setProperty("cancelled", true);
        process->kill();
    } else if (auto* remote = dynamic_cast<RemoteJob*>(job)) {
        remote->cancelled = remote->cancelled || cancelled;
        remote->stop();
    }
}

void GitRunner::setProgram(const QString& program) { program_ = program; }

QString GitRunner::program() const { return isRemote() ? QStringLiteral("git") : gitProgram(program_); }

QStringList GitRunner::baseArguments() {
    return {QStringLiteral("-c"), QStringLiteral("core.quotepath=false"), QStringLiteral("-c"), QStringLiteral("color.ui=false"),
            QStringLiteral("--no-pager")};
}

QObject* GitRunner::startRemote(const Pending& pending, bool write) {
    auto* connection = plumacode::remote::Connection::to(destination_);
    auto* job = new RemoteJob(connection, this);
    protocol::Writer w;
    w.str(serverPath_.toStdString());
    const QStringList arguments = baseArguments() + pending.arguments;
    w.u32(uint32_t(arguments.size()));
    for (const QString& a : arguments) w.str(a.toStdString());
    const auto variables = gitVariables(write);
    w.u32(uint32_t(variables.size()));
    for (const auto& [name, value] : variables) w.str(name.toStdString()).str(value.toStdString());
    w.str(std::string_view(pending.input.constData(), size_t(pending.input.size())));
    auto out = std::make_shared<QByteArray>();
    auto err = std::make_shared<QByteArray>();
    job->id = connection->request(protocol::RunGit, w.payload(), job,
                                  [this, job, out, err, write, arguments = pending.arguments, done = pending.done,
                                   progress = pending.progress](protocol::Type type, std::string_view payload) {
        protocol::Reader r(payload);
        if (type == protocol::Output) {
            const uint8_t stream = r.u8();
            const std::string_view bytes = r.str();
            const QByteArray more(bytes.data(), qsizetype(bytes.size()));
            if (stream == 1) {
                out->append(more);
            } else {
                err->append(more);
                if (progress) reportProgress(more, progress);
            }
            return;
        }
        job->running = false;
        Result result;
        result.out = *out;
        result.err = *err;
        result.cancelled = job->cancelled;
        if (type == protocol::Exited) {
            result.started = r.u8() != 0;
            result.exitCode = r.i32();
        } else {
            // The folder is not there, or the connection was lost: said as git's own failures.
            r.u32();
            const std::string_view message = r.str();
            result.started = true;
            result.err += QByteArray(message.data(), qsizetype(message.size()));
        }
        job->deleteLater();
        emit commandFinished(arguments, result, write);
        if (done) done(result);
    });
    return job;
}

QObject* GitRunner::start(const Pending& pending, bool write) {
    if (isRemote()) return startRemote(pending, write);
    auto* process = new QProcess(this);
    process->setWorkingDirectory(workTree_);
    QProcessEnvironment env = environment(write);
    if (pending.ask) plumacode::remote::addGitAskpass(env, workTree_);
    process->setProcessEnvironment(env);
    process->setProgram(program());
    process->setArguments(baseArguments() + pending.arguments);
    // A command with progress: its stderr read as it comes, the whole of it kept for the end.
    auto err = std::make_shared<QByteArray>();
    if (pending.progress) {
        connect(process, &QProcess::readyReadStandardError, this, [process, err, progress = pending.progress] {
            const QByteArray more = process->readAllStandardError();
            err->append(more);
            reportProgress(more, progress);
        });
    }
    auto finish = [this, process, err, arguments = pending.arguments, write, done = pending.done](bool started) {
        Result result;
        result.started = started;
        if (started) {
            result.exitCode = process->exitStatus() == QProcess::NormalExit ? process->exitCode() : -1;
            result.cancelled = process->property("cancelled").toBool();
            result.out = process->readAllStandardOutput();
            result.err = *err + process->readAllStandardError();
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
    process->setProperty("input", pending.input);
    if (write) {
        launch(process);
        return process;
    }
    // Also when its answer is no longer wanted (connected to the runner no more).
    connect(process, &QProcess::finished, qApp, [process] { readEnded(process); });
    connect(process, &QProcess::errorOccurred, qApp, [process](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) readEnded(process);
    });
    if (runningReads().size() < kMaxReads) {
        runningReads().insert(process);
        launch(process);
    } else {
        waitingReads().append(process);
    }
    return process;
}

void GitRunner::read(const QStringList& arguments, Done done, const QString& key, const QByteArray& input) {
    if (!key.isEmpty()) {
        if (QObject* old = keyed_.value(key)) {
            // Its answer is no longer wanted; it goes once it has ended.
            if (auto* process = qobject_cast<QProcess*>(old); process && waitingReads().removeAll(process) > 0) {
                process->deleteLater();  // it never started
            } else if (process) {
                process->disconnect(this);
                connect(process, &QProcess::finished, process, &QObject::deleteLater);
                process->kill();
            } else {
                delete old;  // drops its answer and asks the agent to stop it
            }
        }
    }
    QObject* job = start({arguments, std::move(done), input, {}, false}, false);
    if (!key.isEmpty()) keyed_.insert(key, job);
}

void GitRunner::write(const QStringList& arguments, Done done, const QByteArray& input) {
    const bool was = writing();
    queue_.append({arguments, std::move(done), input, {}, false});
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
        if (!writing_) next();
        return;
    }
    pending.done = [this, done = std::move(pending.done)](const Result& result) {
        writing_ = nullptr;
        if (done) done(result);
        // `done` may have queued a command, which then started at once: it goes on from there.
        if (!writing_) next();
    };
    writing_ = start(pending, true);
}

void GitRunner::remote(const QStringList& arguments, Done done, Progress progress, bool ask, const QByteArray& input) {
    const bool was = writing();
    queue_.append({arguments, std::move(done), input, std::move(progress), ask});
    if (!writing_) next();
    if (!was) emit writingChanged(true);
}

void GitRunner::cancel() {
    if (writing_) stop(writing_, true);
}

void GitRunner::afterWrites(std::function<void()> done) {
    if (!writing()) {
        done();
        return;
    }
    queue_.append({{}, [done](const Result&) { done(); }, {}, {}, false});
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

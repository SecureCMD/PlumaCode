// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "remote/Connection.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMap>
#include <QRandomGenerator>
#include <QTimer>

#include <algorithm>
#include <cstdio>
#include <memory>
#include <vector>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "core/ProcessEnvironment.h"
#include "remote/RemotePath.h"
#include "shared/Bootstrap.h"

namespace plumacode::remote {

namespace protocol = shared::protocol;

namespace {

constexpr char kSocketVariable[] = "PLUMACODE_ASKPASS_SOCKET";
constexpr char kTokenVariable[] = "PLUMACODE_ASKPASS_TOKEN";
constexpr char kDestinationVariable[] = "PLUMACODE_ASKPASS_DESTINATION";
constexpr int kMaxRetryDelayMs = 30000;
constexpr qsizetype kMaxBootstrapLine = 64 * 1024;

Connection::Options& currentOptions() {
    static Connection::Options options;
    return options;
}

Connection::AskHandler& gitAskHandler() {
    static Connection::AskHandler handler;
    return handler;
}

// What git's questions carry as their destination, before the repository's folder.
constexpr char kGitDestination[] = "git:";

Connection::AskHandler& askHandler() {
    static Connection::AskHandler handler;
    return handler;
}

QMap<QString, Connection*>& connections() {
    static QMap<QString, Connection*> map;
    return map;
}

QString agentsDir() {
    const Connection::Options& o = currentOptions();
    if (!o.agentsDir.isEmpty()) return o.agentsDir;
    if (qEnvironmentVariableIsSet("PLUMACODE_AGENTS")) return qEnvironmentVariable("PLUMACODE_AGENTS");
    // Where the packages put them (R-NF-9): in the bundle's resources on macOS, in
    // share/plumacode next to bin/ on Linux (.deb and AppImage), next to the program on Windows
    // (and in a build folder).
    const QString app = QCoreApplication::applicationDirPath();
#ifdef Q_OS_MACOS
    const QString bundled = QDir::cleanPath(app + QStringLiteral("/../Resources/agents"));
#else
    const QString bundled = QDir::cleanPath(app + QStringLiteral("/../share/plumacode/agents"));
#endif
    if (QFileInfo::exists(bundled)) return bundled;
    return app + QStringLiteral("/agents");
}

// The agents this copy of PlumaCode carries, with their checksums: computed once per folder.
struct Builds {
    QString dir;
    std::vector<shared::AgentBuild> list;
    QHash<QString, QString> files;  // build name → its file
};

const Builds& builds() {
    static Builds cache;
    const QString dir = agentsDir();
    if (cache.dir == dir && !cache.list.empty()) return cache;
    cache = Builds{dir, {}, {}};
    const QString prefix = QStringLiteral("plumacode-agent-");
    for (const QFileInfo& file : QDir(dir).entryInfoList({prefix + u'*'}, QDir::Files, QDir::Name)) {
        QFile f(file.filePath());
        if (!f.open(QIODevice::ReadOnly)) continue;
        QCryptographicHash hash(QCryptographicHash::Sha256);
        if (!hash.addData(&f)) continue;
        const QString name = file.fileName().mid(prefix.size());
        cache.list.push_back({name.toStdString(), uint64_t(file.size()), hash.result().toHex().toStdString()});
        cache.files.insert(name, file.filePath());
    }
    return cache;
}

// The answers to ssh's questions travel through a local socket that only this user can open,
// with a random token in ssh's environment: askpassMain() sends "token\0destination\0prompt\0",
// and gets "1answer\0" or "0\0" back.
class AskpassServer : public QObject {
public:
    static AskpassServer& instance() {
        static AskpassServer* server = new AskpassServer;  // lives as long as the program
        return *server;
    }

    QString name() const { return server_.fullServerName(); }
    QString token() const { return token_; }

private:
    AskpassServer() {
        token_ = QString::number(QRandomGenerator::system()->generate64(), 16) +
                 QString::number(QRandomGenerator::system()->generate64(), 16);
        server_.setSocketOptions(QLocalServer::UserAccessOption);
        const QString name = QStringLiteral("plumacode-askpass-%1-%2")
                                 .arg(QCoreApplication::applicationPid())
                                 .arg(QRandomGenerator::system()->generate(), 0, 16);
        server_.listen(name);
        connect(&server_, &QLocalServer::newConnection, this, [this] {
            while (QLocalSocket* socket = server_.nextPendingConnection()) {
                connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
                connect(socket, &QLocalSocket::readyRead, this, [this, socket] { read(socket); });
            }
        });
    }

    void read(QLocalSocket* socket) {
        if (socket->property("asked").toBool()) return;
        QByteArray data = socket->property("data").toByteArray() + socket->readAll();
        if (data.count('\0') < 3) {
            if (data.size() > 64 * 1024) socket->abort();
            else socket->setProperty("data", data);
            return;
        }
        socket->setProperty("asked", true);
        const QList<QByteArray> parts = data.split('\0');
        auto reply = [socket = QPointer<QLocalSocket>(socket)](std::optional<QString> answer) {
            if (!socket) return;  // ssh gave up meanwhile
            socket->write(answer ? "1" + answer->toUtf8() + '\0' : QByteArray("0", 2));
            socket->flush();
            socket->disconnectFromServer();
        };
        if (QString::fromUtf8(parts[0]) != token_) {
            reply(std::nullopt);
            return;
        }
        Connection::Question question;
        question.destination = QString::fromUtf8(parts[1]);
        question.prompt = QString::fromUtf8(parts[2]).trimmed();
        // A new host's key: "Are you sure you want to continue connecting (yes/no/[fingerprint])?"
        question.secret = !question.prompt.contains(QLatin1String("(yes/no"));
        if (question.destination.startsWith(QLatin1String(kGitDestination))) {
            // GT-14: git's own, or the ssh git runs.
            question.destination = question.destination.sliced(int(qstrlen(kGitDestination)));
            question.visible = question.secret && question.prompt.startsWith(QLatin1String("Username"));
            if (!gitAskHandler()) reply(std::nullopt);
            else gitAskHandler()(question, reply);
            return;
        }
        if (!askHandler()) {
            reply(std::nullopt);
            return;
        }
        Connection* connection = Connection::to(question.destination);
        question.retry = question.secret && connection->answerRefused();
        connection->setAsking(true);
        askHandler()(question, [reply, connection = QPointer<Connection>(connection)](std::optional<QString> answer) {
            if (connection) connection->setAsking(false);
            reply(std::move(answer));
        });
    }

    QLocalServer server_;
    QString token_;
};

}  // namespace

void Connection::setOptions(const Options& options) {
    currentOptions() = options;
}

const Connection::Options& Connection::options() {
    return currentOptions();
}

void Connection::setAskHandler(AskHandler handler) {
    askHandler() = std::move(handler);
}

void setGitAskHandler(Connection::AskHandler handler) { gitAskHandler() = std::move(handler); }

void addGitAskpass(QProcessEnvironment& env, const QString& repository) {
    // git asks through GIT_ASKPASS; the ssh it runs, through SSH_ASKPASS. Both are this program.
    env.insert(QStringLiteral("GIT_ASKPASS"), QCoreApplication::applicationFilePath());
    env.insert(QStringLiteral("SSH_ASKPASS"), QCoreApplication::applicationFilePath());
    env.insert(QStringLiteral("SSH_ASKPASS_REQUIRE"), QStringLiteral("force"));
#ifndef Q_OS_WIN
    if (!env.contains(QStringLiteral("DISPLAY"))) env.insert(QStringLiteral("DISPLAY"), QStringLiteral(":0"));
#endif
    AskpassServer& askpass = AskpassServer::instance();
    env.insert(QString::fromLatin1(kSocketVariable), askpass.name());
    env.insert(QString::fromLatin1(kTokenVariable), askpass.token());
    env.insert(QString::fromLatin1(kDestinationVariable), QLatin1String(kGitDestination) + repository);
}

Connection* Connection::to(const QString& destination) {
    Connection*& connection = connections()[destination];
    if (!connection) connection = new Connection(destination);  // lives as long as the program
    return connection;
}

QList<Connection*> Connection::all() {
    return connections().values();
}

Connection::Connection(const QString& destination) : destination_(destination) {
    retryTimer_ = new QTimer(this);
    retryTimer_->setSingleShot(true);
    connect(retryTimer_, &QTimer::timeout, this, &Connection::start);
    timeout_ = new QTimer(this);
    timeout_->setSingleShot(true);
    connect(timeout_, &QTimer::timeout, this, [this] {
        // Still not through (the timer stops while a question waits for an answer).
        if (process_ && state_ == State::Connecting)
            fail(tr("%1 did not answer in time.").arg(destination_), wasConnected_);
    });
}

void Connection::open() {
    if (state_ == State::Connected) return;
    if (process_) return;  // connecting already
    if (state_ == State::Disconnected) {
        wasConnected_ = false;
        attempts_ = 0;
    }
    retryTimer_->stop();
    start();
}

void Connection::close() {
    retryTimer_->stop();
    wasConnected_ = false;
    if (process_) {
        QProcess* process = std::exchange(process_, nullptr);
        process->disconnect(this);
        if (phase_ == Phase::Frames) sendFrameTo(process, ++nextId_, protocol::Quit, {});
        process->closeWriteChannel();
        // ssh ends when the agent does; if it does not, it is killed.
        QTimer::singleShot(3000, process, [process] { process->kill(); });
        connect(process, &QProcess::finished, process, &QObject::deleteLater);
    }
    timeout_->stop();
    phase_ = Phase::Bootstrap;
    error_.clear();
    failAll(false);
    setState(State::Disconnected);
}

void Connection::setAsking(bool asking) {
    if (state_ != State::Connecting || !process_) return;
    if (asking) timeout_->stop();
    else timeout_->start(currentOptions().connectTimeoutMs);
}

bool Connection::answerRefused() {
    if (!process_) return false;
    // ssh wrote it before asking again, but it may still be waiting to be read.
    stderr_ += process_->readAllStandardError();
    return stderr_.contains("Permission denied, please try again") || stderr_.contains("Sorry, try again");
}

void Connection::stopProcess() {
    if (!process_) return;
    QProcess* process = std::exchange(process_, nullptr);
    process->disconnect(this);
    if (process->state() == QProcess::NotRunning) {
        process->deleteLater();
        return;
    }
    connect(process, &QProcess::finished, process, &QObject::deleteLater);
    process->kill();
}

void Connection::dropForTesting() {
    if (process_) process_->kill();
}

std::optional<std::pair<QString, QStringList>> Connection::command(const QString& destination, const Options& o) {
    // R-30: a WSL distribution: its shell, as the default user, with no network or password.
    if (destination.startsWith(kWslPrefix)) {
        const std::optional<QString> name = wslDistribution(destination);
        if (!name) return std::nullopt;
        return std::pair{o.wsl, QStringList{QStringLiteral("-d"), *name, QStringLiteral("--exec"), QStringLiteral("sh")}};
    }
    const std::optional<QStringList> target = sshArguments(destination);
    if (!target) return std::nullopt;
    // The user's options first: for ssh, the first value of an option wins.
    QStringList arguments = o.sshOptions;
    arguments << QStringLiteral("-T") << QStringLiteral("-e") << QStringLiteral("none")
              << QStringLiteral("-o") << QStringLiteral("Compression=yes")
              << QStringLiteral("-o") << QStringLiteral("ServerAliveInterval=15")
              << QStringLiteral("-o") << QStringLiteral("ConnectTimeout=20")
              << *target << QStringLiteral("sh");
    return std::pair{o.ssh, arguments};
}

void Connection::start() {
    const Builds& available = builds();
    const auto launch = command(destination_, currentOptions());
    if (!launch) {
        fail(tr("“%1” is not a valid server name.").arg(destination_), false);
        return;
    }
    if (available.list.empty()) {
        fail(tr("This copy of PlumaCode does not include the remote agent (looked in %1).")
                 .arg(QDir::toNativeSeparators(available.dir)),
             false);
        return;
    }
    error_.clear();
    phase_ = Phase::Bootstrap;
    in_.clear();
    frames_.clear();
    stderr_.clear();
    bootstrapFailure_.clear();
    helloSeen_ = false;
    setState(State::Connecting);

    process_ = new QProcess(this);
    QProcessEnvironment env = plumacode::systemEnvironment();
    env.insert(QStringLiteral("SSH_ASKPASS"), QCoreApplication::applicationFilePath());
    env.insert(QStringLiteral("SSH_ASKPASS_REQUIRE"), QStringLiteral("force"));
#ifndef Q_OS_WIN
    // OpenSSH before 8.4 only uses SSH_ASKPASS with a display.
    if (!env.contains(QStringLiteral("DISPLAY"))) env.insert(QStringLiteral("DISPLAY"), QStringLiteral(":0"));
#endif
    AskpassServer& askpass = AskpassServer::instance();
    env.insert(QString::fromLatin1(kSocketVariable), askpass.name());
    env.insert(QString::fromLatin1(kTokenVariable), askpass.token());
    env.insert(QString::fromLatin1(kDestinationVariable), destination_);
    process_->setProcessEnvironment(env);

    connect(process_, &QProcess::readyReadStandardOutput, this, &Connection::readOutput);
    connect(process_, &QProcess::readyReadStandardError, this, [this] {
        stderr_ += process_->readAllStandardError();
        if (stderr_.size() > 16 * 1024) stderr_ = stderr_.right(16 * 1024);
    });
    connect(process_, &QProcess::finished, this, &Connection::finished);
    connect(process_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) finished();
    });

    const Options& o = currentOptions();
    process_->start(launch->first, launch->second);
    const std::string script = shared::bootstrapScript(QCoreApplication::applicationVersion().isEmpty()
                                                           ? std::string(PLUMACODE_AGENT_VERSION)
                                                           : QCoreApplication::applicationVersion().toStdString(),
                                                       available.list, o.agentDir.toStdString());
    process_->write(script.data(), qint64(script.size()));
    timeout_->start(o.connectTimeoutMs);
}

void Connection::readOutput() {
    in_ += process_->readAllStandardOutput();
    if (phase_ == Phase::Bootstrap) readBootstrap();
    if (phase_ == Phase::Frames) readFrames();
}

void Connection::readBootstrap() {
    for (qsizetype nl; phase_ == Phase::Bootstrap && process_ && (nl = in_.indexOf('\n')) >= 0;) {
        const QByteArray line = in_.left(nl).trimmed();
        in_.remove(0, nl + 1);
        if (line.startsWith("PLUMA-SEND ")) {
            const QString name = QString::fromUtf8(line.mid(11));
            QFile file(builds().files.value(name));
            if (!file.open(QIODevice::ReadOnly)) {
                fail(tr("Cannot read the agent for %1.").arg(name), false);
                return;
            }
            process_->write(file.readAll());
        } else if (line.startsWith("PLUMA-READY ")) {
            phase_ = Phase::Frames;
        } else if (line.startsWith("PLUMA-FAIL ")) {
            bootstrapFailure_ = QString::fromUtf8(line.mid(11));
        }
        // Anything else comes from the user's shell start-up files.
    }
    // QA-03: start-up files that print without end and no line end are not kept whole.
    if (phase_ == Phase::Bootstrap && in_.size() > kMaxBootstrapLine) in_.remove(0, in_.size() - 256);
}

void Connection::readFrames() {
    // QA-04: the whole frames are taken from the buffer in one go, not one by one (each drop
    // moved what was left: many small replies in one read went quadratic), and answered in
    // order from a queue (a callback that runs an event loop reads on from where it is).
    qsizetype at = 0;
    while (in_.size() - at >= 4) {
        const uint32_t size = protocol::Reader({in_.constData() + at, 4}).u32();
        if (size < 5 || size > protocol::kMaxFrame) {
            in_.clear();
            frames_.clear();
            fail(tr("The connection to %1 got garbled.").arg(destination_), true);
            return;
        }
        if (uint32_t(in_.size() - at) < 4 + size) break;
        protocol::Reader head({in_.constData() + at + 4, 5});
        Frame frame;
        frame.id = head.u32();
        frame.type = protocol::Type(head.u8());
        frame.payload.assign(in_.constData() + at + 9, size - 5);
        frames_.push_back(std::move(frame));
        at += qsizetype(4 + size);
        received_ += qint64(4 + size);
    }
    if (at > 0) in_.remove(0, at);
    while (process_ && !frames_.empty()) {
        Frame frame = std::move(frames_.front());
        frames_.pop_front();
        handleFrame(frame.id, frame.type, frame.payload);
    }
}

void Connection::handleFrame(uint32_t id, protocol::Type type, const std::string& payload) {
    if (id == 0) {
        if (type == protocol::HelloReply && !helloSeen_) {
            protocol::Reader r(payload);
            const uint32_t version = r.u32();
            auto text = [&r] {
                const std::string_view s = r.str();
                return QString::fromUtf8(s.data(), qsizetype(s.size()));
            };
            server_.version = text();
            server_.os = text();
            server_.arch = text();
            server_.home = text();
            if (version != protocol::kVersion) {
                fail(tr("The agent on %1 speaks another version of the protocol.").arg(destination_), false);
                return;
            }
            helloSeen_ = true;
            timeout_->stop();
            attempts_ = 0;
            wasConnected_ = true;
            setState(State::Connected);
            sendQueued();
            emit connected();
        } else if (type == protocol::Event) {
            protocol::Reader r(payload);
            const auto kind = protocol::EventKind(r.u8());
            const std::string_view path = r.str();
            if (r.ok()) emit changed(kind, QString::fromUtf8(path.data(), qsizetype(path.size())));
        }
        return;
    }
    const auto it = pending_.find(id);
    if (it == pending_.end()) return;  // forgotten
    const bool last = type == protocol::Done || type == protocol::SearchDone || type == protocol::Exited || type == protocol::Error ||
                      (it->type == protocol::Stat && type == protocol::StatReply) ||
                      (it->type == protocol::TerminalState && type == protocol::TerminalStateReply) ||
                      (it->type == protocol::Hello && type == protocol::HelloReply);
    // A request made with a context is answered only while it lives. The callback may
    // make or forget requests: it runs on a copy.
    const bool alive = it->alive();
    // QA-02: a read still coming for a context that is gone (a tab closed while its file comes):
    // the agent stops it. Never a write or git: those finish, whoever waits for them.
    const bool aRead = it->type == protocol::ReadFile || it->type == protocol::ListFiles || it->type == protocol::FindInFiles;
    if (!last && !alive && aRead && !it->cancelSent) {
        it->cancelSent = true;
        sendFrame(++nextId_, protocol::Cancel, protocol::Writer().u32(id).payload());
    }
    Reply reply = last ? std::move(it->reply) : it->reply;
    if (last) pending_.erase(it);
    if (alive) reply(type, payload);
}

uint32_t Connection::request(protocol::Type type, std::string payload, QObject* context, Reply reply) {
    const uint32_t id = ++nextId_;
    pending_.insert(id, Pending{type, std::move(payload), context, context != nullptr, std::move(reply)});
    if (state_ == State::Connected) {
        Pending& p = pending_[id];
        sendFrame(id, p.type, p.payload);
        p.sent = true;
        p.payload.clear();
    } else if (state_ == State::Connecting) {
        queue_.append(id);
    } else {
        QTimer::singleShot(0, this, [this, id] {
            const auto it = pending_.find(id);
            if (it == pending_.end()) return;
            Pending p = std::move(*it);
            pending_.erase(it);
            const std::string lost = protocol::Writer().u32(kLost).str(tr("Not connected to %1.").arg(destination_).toStdString()).payload();
            if (p.alive()) p.reply(protocol::Error, lost);
        });
    }
    return id;
}

void Connection::cancel(uint32_t id, bool quietly) {
    const auto it = pending_.find(id);
    if (it == pending_.end()) return;
    if (!it->sent) {  // never sent: it ends here
        queue_.removeOne(id);
        Pending p = std::move(*it);
        pending_.erase(it);
        const std::string cancelled = protocol::Writer().u32(uint32_t(protocol::ErrorCode::Other)).str("cancelled").payload();
        if (p.alive() && !quietly) p.reply(protocol::Error, cancelled);
        return;
    }
    if (state_ == State::Connected) sendFrame(++nextId_, protocol::Cancel, protocol::Writer().u32(id).payload());
}

void Connection::post(protocol::Type type, std::string_view payload) {
    if (state_ == State::Connected) sendFrame(++nextId_, type, payload);
}

void Connection::forget(uint32_t id) {
    queue_.removeOne(id);
    pending_.remove(id);
}

void Connection::sendQueued() {
    const QList<uint32_t> queue = std::exchange(queue_, {});
    for (const uint32_t id : queue) {
        const auto it = pending_.find(id);
        if (it == pending_.end()) continue;
        sendFrame(id, it->type, it->payload);
        it->sent = true;
        it->payload.clear();
    }
}

void Connection::sendFrame(uint32_t id, protocol::Type type, std::string_view payload) {
    if (process_) sendFrameTo(process_, id, type, payload);
}

void Connection::sendFrameTo(QProcess* process, uint32_t id, protocol::Type type, std::string_view payload) {
    const std::string frame = protocol::Writer::frame(id, type, payload);
    process->write(frame.data(), qint64(frame.size()));
}

void Connection::finished() {
    if (!process_) return;
    if (phase_ == Phase::Frames) readOutput();  // what came before the end
    stderr_ += process_->readAllStandardError();
    const auto [message, retry] = explainExit();
    fail(message, retry);
}

// R-04: what went wrong, from the bootstrap script's last word or ssh's messages, and whether
// trying again later may help.
std::pair<QString, bool> Connection::explainExit() const {
    const QString d = displayName(destination_);
    const bool wsl = destination_.startsWith(kWslPrefix);
    if (process_ && process_->error() == QProcess::FailedToStart) {
        if (wsl)
            return {tr("Cannot run WSL (%1). WSL is part of Windows 10 and 11: install it with “wsl --install”.")
                        .arg(currentOptions().wsl),
                    false};
        return {tr("Cannot run ssh (%1). Install OpenSSH, or set the ssh program in the settings.")
                    .arg(currentOptions().ssh),
                false};
    }
    const QString f = bootstrapFailure_;
    if (f.startsWith(QLatin1String("unsupported")))
        return {tr("PlumaCode does not support the system of %1 (%2). It works with Linux, macOS and FreeBSD servers, "
                   "on x86_64 and arm64.")
                    .arg(d, f.mid(12)),
                false};
    if (f.startsWith(QLatin1String("cannot run programs")))
        return {tr("%1 does not allow running programs in the agent's folder (it may be mounted noexec). "
                   "Choose another folder with the remote.agentDir setting.")
                    .arg(d),
                false};
    if (f.startsWith(QLatin1String("cannot")))
        return {tr("Cannot install the PlumaCode agent on %1 (%2): the disk may be full, or the folder not writable. "
                   "Free some space, or choose another folder with the remote.agentDir setting.")
                    .arg(d, f),
                false};
    if (f == QLatin1String("checksum"))
        return {tr("The agent arrived damaged on %1. Try again.").arg(d), true};

    // wsl.exe writes its own messages in UTF-16 (a distribution that does not exist).
    QString err = QString::fromLocal8Bit(stderr_);
    if (wsl && stderr_.count('\0') > stderr_.size() / 4) err = QString::fromUtf16(reinterpret_cast<const char16_t*>(stderr_.constData()), stderr_.size() / 2);
    if (wsl && helloSeen_ == false && (err.contains(QLatin1String("WSL_E_DISTRO_NOT_FOUND")) ||
                                        err.contains(QLatin1String("There is no distribution with the supplied name"))))
        return {tr("There is no WSL distribution called %1. “wsl -l” lists those installed.").arg(*wslDistribution(destination_)), false};
    if (err.contains(QLatin1String("REMOTE HOST IDENTIFICATION HAS CHANGED")))
        return {tr("The identity of %1 has changed since you last connected. Someone could be intercepting the connection, "
                   "or the server was reinstalled. PlumaCode will not connect. If you know why it changed, remove "
                   "the old key from known_hosts (ssh-keygen -R) and try again.")
                    .arg(d),
                false};
    if (err.contains(QLatin1String("Host key verification failed")))
        return {tr("The identity of %1 was not accepted, so PlumaCode did not connect.").arg(d), false};
    if (err.contains(QLatin1String("Could not resolve hostname")))
        return {tr("Cannot find the server %1. Check its name, and your network.").arg(d), true};
    if (err.contains(QLatin1String("Permission denied")) || err.contains(QLatin1String("Too many authentication failures")))
        return {tr("%1 did not accept the login. Check the user name, password or key.").arg(d), false};
    if (err.contains(QLatin1String("Connection refused")))
        return {tr("%1 refused the connection. Check that its SSH server is running, and the port.").arg(d), true};
    if (err.contains(QLatin1String("timed out")) || err.contains(QLatin1String("No route to host")) ||
        err.contains(QLatin1String("Network is unreachable")) || err.contains(QLatin1String("Connection reset")) ||
        err.contains(QLatin1String("Broken pipe")) || err.contains(QLatin1String("closed by remote host")))
        return {tr("Cannot reach %1. Check your network.").arg(d), true};
    if (err.contains(QLatin1String("sh: ")) && err.contains(QLatin1String("not found")))
        return {tr("%1 has no POSIX shell (sh), which PlumaCode needs.").arg(d), false};

    QString last;
    for (const QString& line : err.split(u'\n', Qt::SkipEmptyParts))
        if (!line.trimmed().isEmpty()) last = line.trimmed();
    if (helloSeen_) return {last.isEmpty() ? tr("The connection to %1 was lost.").arg(d) : last, true};
    return {last.isEmpty() ? tr("The connection to %1 closed while starting.").arg(d)
                           : tr("Cannot connect to %1: %2").arg(d, last),
            true};
}

void Connection::fail(const QString& error, bool retry) {
    stopProcess();
    timeout_->stop();
    phase_ = Phase::Bootstrap;
    error_ = error;
    // Only a connection that got through comes back by itself; refusals are final.
    const bool again = wasConnected_ && retry;
    if (again) {
        const int delay = std::min(kMaxRetryDelayMs, 1000 << std::min(attempts_, 5));
        ++attempts_;
        retryTimer_->start(delay);
    } else {
        wasConnected_ = false;
    }
    failAll(again);
    setState(again ? State::Connecting : State::Disconnected);
}

void Connection::failAll(bool again) {
    QList<uint32_t> lostIds;
    for (auto it = pending_.begin(); it != pending_.end(); ++it)
        if (it->sent || !again) lostIds.append(it.key());
    std::sort(lostIds.begin(), lostIds.end());
    const std::string lost =
        protocol::Writer().u32(kLost).str((error_.isEmpty() ? tr("Disconnected from %1.").arg(destination_) : error_).toStdString()).payload();
    for (const uint32_t id : lostIds) {
        const auto it = pending_.find(id);
        if (it == pending_.end()) continue;  // a callback forgot it
        Pending p = std::move(*it);
        pending_.erase(it);
        queue_.removeOne(id);
        if (p.alive()) p.reply(protocol::Error, lost);
    }
}

void Connection::setState(State state) {
    if (state == state_ && state != State::Connecting) return;
    state_ = state;
    emit stateChanged();
}

std::optional<int> askpassMain(int argc, char** argv) {
    const QByteArray socketName = qgetenv(kSocketVariable);
    if (socketName.isEmpty() || qEnvironmentVariableIsEmpty("SSH_ASKPASS")) return std::nullopt;
    const QByteArray prompt = argc > 1 ? QByteArray(argv[1]) : QByteArray();
    QCoreApplication app(argc, argv);
    QLocalSocket socket;
    socket.connectToServer(QString::fromLocal8Bit(socketName));
    if (!socket.waitForConnected(5000)) return 1;
    socket.write(qgetenv(kTokenVariable) + '\0' + qgetenv(kDestinationVariable) + '\0' + prompt + '\0');
    socket.flush();
    QByteArray reply;
    // The user may take their time; ssh has its own limits.
    while (!reply.contains('\0') && socket.state() == QLocalSocket::ConnectedState) {
        socket.waitForReadyRead(-1);
        reply += socket.readAll();
    }
    reply += socket.readAll();
    if (!reply.startsWith('1')) return 1;
    const QByteArray answer = reply.mid(1, reply.indexOf('\0') - 1) + '\n';
#ifdef Q_OS_WIN
    // A GUI program's stdout is not set up by the C runtime: write to the handle ssh gave.
    DWORD written = 0;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), answer.constData(), DWORD(answer.size()), &written, nullptr);
#else
    std::fwrite(answer.constData(), 1, size_t(answer.size()), stdout);
    std::fflush(stdout);
#endif
    return 0;
}

}  // namespace plumacode::remote

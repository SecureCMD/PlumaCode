// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QByteArray>
#include <QHash>
#include <QObject>
#include <QProcessEnvironment>
#include <QPointer>
#include <QProcess>
#include <QString>
#include <QStringList>

#include <deque>
#include <functional>
#include <optional>
#include <utility>
#include <string>
#include <string_view>

#include "shared/Protocol.h"

class QTimer;

namespace plumacode::remote {

// What the agent said about the server when it started.
struct ServerInfo {
    QString version;  // the agent's, the same as the app's (R-11)
    QString os;       // "Linux", "Darwin", "FreeBSD"
    QString arch;     // "x86_64", "aarch64", "arm64"…
    QString home;     // the user's home folder on the server
};

// R-01–R-06: one connection to a server, shared by every window that has files there. It runs
// the system's ssh with "sh" as the remote command, sends the bootstrap script (installing
// plumacode-agent through the same connection when it is missing) and then speaks the agent's
// protocol (shared/Protocol.h) over ssh's stdin and stdout. Nothing waits: requests answer
// through callbacks, on the GUI thread.
//
// ssh asks for passwords, passphrases and new host keys through SSH_ASKPASS, which is this same
// program in askpass mode (askpassMain()): it hands the question to askHandler() here.
//
// When an established connection drops, it reconnects by itself, waiting 1, 2, 4… up to 30
// seconds between attempts. A connection that never got through, or that was refused (wrong
// password, a changed host key…), stops and says why (error()). Requests made while it
// (re)connects wait for it; requests in flight when it drops fail with kLost.
class Connection : public QObject {
    Q_OBJECT

public:
    enum class State {
        Disconnected,  // not connected, and not trying (error() says why, if something failed)
        Connecting,    // the first attempt, or reconnecting() after a drop
        Connected,
    };

    // How every connection runs ssh and finds the agents (set before connecting).
    struct Options {
        QString ssh = QStringLiteral("ssh");  // the program
        QStringList sshOptions;               // extra arguments, before the destination
        // R-30: what runs the agent in a WSL distribution ("wsl+Ubuntu"): `wsl -d Ubuntu --exec sh`.
        QString wsl = QStringLiteral("wsl.exe");
        // The folder with plumacode-agent-<os>-<arch> for each server system. Default:
        // $PLUMACODE_AGENTS, else where the packages put them (agentsDir() in Connection.cpp),
        // else "agents" next to the application.
        QString agentsDir;
        // R-12: where the agent is installed on servers (default: ~/.cache/plumacode/agent).
        QString agentDir;
        // How long ssh may take to get through before the attempt is given up (it may be
        // waiting for an answer to a question, which does not count).
        int connectTimeoutMs = 60000;
    };
    static void setOptions(const Options& options);
    static const Options& options();
    // The program and arguments that reach `destination`'s shell (sh): ssh, or wsl.exe for a WSL
    // distribution. nullopt if it is not a valid destination.
    static std::optional<std::pair<QString, QStringList>> command(const QString& destination, const Options& options);

    // ssh's questions: `secret` for passwords, passphrases and codes (hidden input), else a
    // yes/no question (a new host key). `answer` takes the reply, or nullopt to cancel; it may
    // be called later, from the event loop.
    struct Question {
        QString destination;
        QString prompt;
        bool secret = true;
        // ssh turned down the previous answer and asks again ("Permission denied, please try
        // again").
        bool retry = false;
        // GT-14: an answer shown as it is typed (git's "Username for …"), not hidden.
        bool visible = false;
    };
    using Answer = std::function<void(std::optional<QString> reply)>;
    using AskHandler = std::function<void(const Question& question, Answer answer)>;
    // Without one, every question is cancelled.
    static void setAskHandler(AskHandler handler);

    // The connection to `destination` (see RemotePath.h), created the first time; it lives as
    // long as the program. Creating it does not connect: open() does.
    static Connection* to(const QString& destination);
    // Every connection made so far.
    static QList<Connection*> all();

    QString destination() const { return destination_; }
    State state() const { return state_; }
    // Connecting again after an established connection dropped.
    bool reconnecting() const { return state_ == State::Connecting && wasConnected_; }
    // Why the last attempt failed, in words for the user (R-04); empty if it did not.
    QString error() const { return error_; }
    const ServerInfo& server() const { return server_; }
    // How many attempts failed in a row since the connection dropped.
    int attempts() const { return attempts_; }

    // Connects, if not connected or connecting already. Also reconnects at once while waiting
    // between attempts ("Reconnect" in the status bar).
    void open();
    // Disconnects and stops trying. Requests in flight fail with kLost.
    void close();
    // Kills ssh as if the network had dropped (tests).
    void dropForTesting();
    // The bytes of the frames received so far (tests), and the requests still waiting.
    qint64 receivedForTesting() const { return received_; }
    int pendingForTesting() const { return int(pending_.size()); }

    // A reply frame of a request: its type and payload. The last one is Done, SearchDone,
    // Exited or Error; a request lost with the connection gets Error with code kLost.
    using Reply = std::function<void(shared::protocol::Type type, std::string_view payload)>;
    static constexpr uint32_t kLost = 0xFFFFFFFF;

    // Sends a request (or keeps it until connected). `reply` is dropped if `context` is
    // destroyed first. Returns its id (for cancel()). With the connection Disconnected and not
    // trying, it fails at once (on the event loop) with kLost.
    uint32_t request(shared::protocol::Type type, std::string payload, QObject* context, Reply reply);
    // Asks the agent to stop a ListFiles, FindInFiles or RunGit; its last reply still comes.
    // `quietly`: no reply at all for one not sent yet (for an owner being destroyed).
    void cancel(uint32_t id, bool quietly = false);
    // Forgets a request: its replies are dropped.
    void forget(uint32_t id);
    // TM-05: a message that gets no reply (a terminal's input, its size); dropped unless
    // connected.
    void post(shared::protocol::Type type, std::string_view payload);

    // While ssh waits for an answer to a question, the time limit to get through stops.
    void setAsking(bool asking);
    // Whether ssh, in this attempt, has turned down an answer and asked again.
    bool answerRefused();

signals:
    void stateChanged();
    // Each time the agent is ready, the first time and after each reconnection: watches must
    // be made again.
    void connected();
    // R-15: a watched file or folder changed (`path` is the server's).
    void changed(shared::protocol::EventKind kind, const QString& path);

private:
    explicit Connection(const QString& destination);

    struct Pending {
        shared::protocol::Type type;
        std::string payload;
        QPointer<QObject> context;
        bool hasContext = false;
        Reply reply;
        bool sent = false;
        bool cancelSent = false;  // QA-02: its context went while it was still coming

        bool alive() const { return reply && (!hasContext || context); }
    };
    enum class Phase { Bootstrap, Frames };

    void start();
    void readOutput();
    void readBootstrap();
    void readFrames();
    void handleFrame(uint32_t id, shared::protocol::Type type, const std::string& payload);
    void sendQueued();
    void sendFrame(uint32_t id, shared::protocol::Type type, std::string_view payload);
    static void sendFrameTo(QProcess* process, uint32_t id, shared::protocol::Type type, std::string_view payload);
    void finished();
    void fail(const QString& error, bool retry);
    // Fails the requests lost with the connection: all of them, or only the ones already sent
    // when there will be another attempt.
    void failAll(bool again);
    void setState(State state);
    std::pair<QString, bool> explainExit() const;
    void stopProcess();

    QString destination_;
    State state_ = State::Disconnected;
    bool wasConnected_ = false;  // got through since the last open()
    int attempts_ = 0;
    QString error_;
    ServerInfo server_;
    QProcess* process_ = nullptr;
    QTimer* retryTimer_ = nullptr;
    QTimer* timeout_ = nullptr;
    Phase phase_ = Phase::Bootstrap;
    QByteArray in_;
    struct Frame {
        uint32_t id = 0;
        shared::protocol::Type type{};
        std::string payload;
    };
    std::deque<Frame> frames_;  // read, not answered yet
    QByteArray stderr_;  // ssh's own messages, to tell what went wrong
    QString bootstrapFailure_;
    bool helloSeen_ = false;
    uint32_t nextId_ = 0;
    QHash<uint32_t, Pending> pending_;
    qint64 received_ = 0;
    QList<uint32_t> queue_;  // ids waiting to be sent, in order
};

// GT-14: the questions of git (GIT_ASKPASS: user names and passwords for HTTPS remotes) and of
// the ssh git runs (passphrases, new host keys) go to `handler`; Question::destination is then
// the repository's folder. Without one, they are cancelled (and git says it could not ask).
void setGitAskHandler(Connection::AskHandler handler);
// GT-14: what a git command needs in its environment to ask through this program.
void addGitAskpass(QProcessEnvironment& env, const QString& repository);

// Runs this program as ssh's SSH_ASKPASS: when the environment says so, asks the application
// that started ssh (through a local socket), prints the answer and returns the exit code
// (0 answered, 1 cancelled). Returns nullopt when this is a normal start.
std::optional<int> askpassMain(int argc, char** argv);

}  // namespace plumacode::remote

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// remote-probe (phase 7): connects to a server with the system's ssh as PlumaCode will,
// installs plumacode-agent through the same connection if it is missing (shared/Bootstrap.h),
// and measures what opening a remote folder costs (R-NF-2…R-NF-7).
//
//   remote-probe [options] DESTINATION FOLDER
//
//   DESTINATION      what you would pass to ssh (alias or user@host); "local" runs this
//                    machine's agent (from --agents) directly, without ssh
//   FOLDER           remote folder to list and search
//   --agents DIR     folder with plumacode-agent-<os>-<arch> (linux/macos/freebsd, x86_64/arm64),
//                    or with plumacode-agent for "local"
//   -o OPTION        passed to ssh as -o OPTION (repeatable); -F FILE and -p PORT too. ssh
//                    compression is on unless -o Compression=no
//   --ssh PROGRAM    the ssh to run (default: ssh from PATH)
//   --find TEXT      text to search for in FOLDER (default: "hello")
//   --write FILE     remote file to write 1 MiB to (absolute; it is overwritten), then read
//
// When ssh needs a password, a passphrase or confirmation of a new host key, it runs this same
// program as SSH_ASKPASS, which shows a dialog (or answers $PLUMACODE_ASKPASS_ANSWER, for tests).

#include <QApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QHash>
#include <QInputDialog>
#include <QMessageBox>
#include <QProcess>
#include <QStringList>

#include <algorithm>
#include <cstdio>

#include "shared/Bootstrap.h"
#include "shared/Protocol.h"

namespace protocol = plumacode::shared::protocol;

namespace {

void out(const QString& s) { std::fprintf(stdout, "%s\n", qPrintable(s)); std::fflush(stdout); }
[[noreturn]] void fail(const QString& s) { std::fprintf(stderr, "remote-probe: %s\n", qPrintable(s)); std::exit(1); }

int askpass(int argc, char** argv) {
    const QString prompt = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QString();
    std::fprintf(stderr, "[askpass] %s\n", qPrintable(prompt.trimmed()));
    if (qEnvironmentVariableIsSet("PLUMACODE_ASKPASS_ANSWER")) {
        const QByteArray answer = qgetenv("PLUMACODE_ASKPASS_ANSWER");
        if (answer.isEmpty()) return 1;  // "cancel"
        std::fprintf(stdout, "%s\n", answer.constData());
        return 0;
    }
    QApplication app(argc, argv);
    if (prompt.contains(QLatin1String("(yes/no"))) {
        if (QMessageBox::question(nullptr, QStringLiteral("SSH"), prompt) != QMessageBox::Yes) return 1;
        std::fprintf(stdout, "yes\n");
        return 0;
    }
    bool ok = false;
    const QString text = QInputDialog::getText(nullptr, QStringLiteral("SSH"), prompt, QLineEdit::Password, {}, &ok);
    if (!ok) return 1;
    std::fprintf(stdout, "%s\n", qPrintable(text));
    return 0;
}

class Connection {
public:
    QProcess proc;
    QByteArray buf;
    quint32 lastId = 0;

    QByteArray readLine(int timeoutMs = 60000) {
        QElapsedTimer t;
        t.start();
        for (;;) {
            if (const qsizetype nl = buf.indexOf('\n'); nl >= 0) {
                const QByteArray line = buf.left(nl).trimmed();
                buf.remove(0, nl + 1);
                return line;
            }
            pump(timeoutMs - int(t.elapsed()));
        }
    }
    void pump(int timeoutMs) {
        if (timeoutMs <= 0) fail(QStringLiteral("timed out"));
        if (proc.bytesAvailable() == 0 && !proc.waitForReadyRead(timeoutMs)) {
            if (proc.state() != QProcess::Running) fail(QStringLiteral("connection closed (exit %1)").arg(proc.exitCode()));
            fail(QStringLiteral("timed out"));
        }
        buf += proc.readAllStandardOutput();
    }
    quint32 send(protocol::Type type, const std::string& payload = {}) {
        const std::string frame = protocol::Writer::frame(++lastId, type, payload);
        proc.write(frame.data(), qint64(frame.size()));
        return lastId;
    }
    struct Frame {
        quint32 id;
        protocol::Type type;
        std::string payload;
    };
    Frame frame() {
        auto size = [this] { return protocol::Reader({buf.constData(), size_t(buf.size())}).u32(); };
        while (buf.size() < 4 || quint32(buf.size()) < 4 + size()) pump(120000);
        const quint32 n = size();
        protocol::Reader head({buf.constData() + 4, 5});
        Frame f{head.u32(), protocol::Type(head.u8()), std::string(buf.constData() + 9, n - 5)};
        buf.remove(0, 4 + n);
        if (f.type == protocol::Error) {
            protocol::Reader r(f.payload);
            r.u32();
            fail(QStringLiteral("agent: %1").arg(QString::fromUtf8(r.str())));
        }
        return f;
    }
    // Frames of request `id` up to its last one, handed to `each`.
    template <typename Each>
    void until(quint32 id, protocol::Type last, Each each) {
        for (;;) {
            Frame f = frame();
            if (f.id != id) continue;
            each(f);
            if (f.type == last || f.type == protocol::SearchDone) return;
        }
    }
};

double ms(const QElapsedTimer& t) { return double(t.nsecsElapsed()) / 1e6; }

}  // namespace

int main(int argc, char** argv) {
    if (qEnvironmentVariableIsSet("PLUMACODE_ASKPASS")) return askpass(argc, argv);
    QCoreApplication app(argc, argv);

    QStringList args = app.arguments().mid(1), sshArgs, positional;
    QString agents, writePath, ssh = QStringLiteral("ssh"), find = QStringLiteral("hello");
    for (int i = 0; i < args.size(); ++i) {
        const QString& a = args[i];
        auto next = [&] { if (i + 1 >= args.size()) fail(a + QStringLiteral(" needs a value")); return args[++i]; };
        if (a == QLatin1String("--agents")) agents = next();
        else if (a == QLatin1String("--write")) writePath = next();
        else if (a == QLatin1String("--ssh")) ssh = next();
        else if (a == QLatin1String("--find")) find = next();
        else if (a == QLatin1String("-o") || a == QLatin1String("-F") || a == QLatin1String("-p")) sshArgs << a << next();
        else positional << a;
    }
    if (positional.size() != 2) fail(QStringLiteral("usage: remote-probe [options] DESTINATION FOLDER"));
    const QString dest = positional[0];
    const std::string folder = positional[1].toStdString();

    Connection c;
    c.proc.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    QElapsedTimer total;
    total.start();
    if (dest == QLatin1String("local")) {
        c.proc.start(QDir(agents).filePath(QStringLiteral("plumacode-agent")), {});
    } else {
        // The builds this client carries, by name.
        std::vector<plumacode::shared::AgentBuild> builds;
        QHash<QString, QByteArray> binaries;
        for (const QFileInfo& file : QDir(agents).entryInfoList({QStringLiteral("plumacode-agent-*")}, QDir::Files)) {
            QFile f(file.filePath());
            if (!f.open(QIODevice::ReadOnly)) continue;
            const QByteArray binary = f.readAll();
            const QString name = file.fileName().mid(16);
            binaries.insert(name, binary);
            builds.push_back({name.toStdString(), uint64_t(binary.size()),
                              QCryptographicHash::hash(binary, QCryptographicHash::Sha256).toHex().toStdString()});
        }
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("SSH_ASKPASS"), QCoreApplication::applicationFilePath());
        env.insert(QStringLiteral("SSH_ASKPASS_REQUIRE"), QStringLiteral("force"));
        env.insert(QStringLiteral("PLUMACODE_ASKPASS"), QStringLiteral("1"));
        if (!env.contains(QStringLiteral("DISPLAY"))) env.insert(QStringLiteral("DISPLAY"), QStringLiteral(":0"));
        c.proc.setProcessEnvironment(env);
        // The user's -o come first: for ssh, the first value of an option wins.
        c.proc.start(ssh, sshArgs + QStringList{QStringLiteral("-T"), QStringLiteral("-e"), QStringLiteral("none"),
                                                QStringLiteral("-o"), QStringLiteral("Compression=yes"),
                                                QStringLiteral("-o"), QStringLiteral("ServerAliveInterval=15"), dest,
                                                QStringLiteral("sh")});
        if (!c.proc.waitForStarted()) fail(QStringLiteral("cannot run ssh"));
        c.proc.write(plumacode::shared::bootstrapScript(PLUMACODE_AGENT_VERSION, builds).c_str());
        QByteArray line;
        do line = c.readLine(); while (!line.startsWith("PLUMA-"));
        bool uploaded = false;
        if (line.startsWith("PLUMA-SEND ")) {
            const QByteArray binary = binaries.value(QString::fromUtf8(line.mid(11)));
            c.proc.write(binary);
            uploaded = true;
            out(QStringLiteral("uploading      %1 KiB").arg(binary.size() / 1024));
            line = c.readLine(120000);
        }
        if (!line.startsWith("PLUMA-READY ")) fail(QString::fromUtf8(line));
        out(QStringLiteral("agent          %1 (%2)").arg(QString::fromUtf8(line.mid(12)),
                                                         uploaded ? QStringLiteral("installed now") : QStringLiteral("already installed")));
    }
    {
        const Connection::Frame hello = c.frame();  // said at once, with id 0
        protocol::Reader r(hello.payload);
        r.u32();
        const std::string_view version = r.str(), system = r.str(), machine = r.str();
        out(QStringLiteral("server         %1 %2, agent %3")
                .arg(QString::fromUtf8(system.data(), qsizetype(system.size())),
                     QString::fromUtf8(machine.data(), qsizetype(machine.size())),
                     QString::fromUtf8(version.data(), qsizetype(version.size()))));
        out(QStringLiteral("connected      %1 ms").arg(ms(total), 0, 'f', 0));
    }

    // The tree's first level, as soon as connected (R-NF-2, R-NF-5).
    {
        QElapsedTimer t;
        t.start();
        int entries = 0;
        c.until(c.send(protocol::ListDirectory, protocol::Writer().str(folder).payload()), protocol::Done,
                [&](const Connection::Frame& f) {
                    if (f.type == protocol::Entries) entries += int(protocol::Reader(f.payload).u32());
                });
        out(QStringLiteral("first level    %1 entries in %2 ms; tree visible at %3 ms")
                .arg(entries).arg(ms(t), 0, 'f', 0).arg(ms(total), 0, 'f', 0));
    }
    // Round trip: median of 20 stats. Then the index (R-NF-6).
    QList<double> rtts;
    for (int i = 0; i < 20; ++i) {
        QElapsedTimer t;
        t.start();
        c.until(c.send(protocol::Stat, protocol::Writer().str(folder).payload()), protocol::StatReply, [](auto&) {});
        rtts << ms(t);
    }
    std::sort(rtts.begin(), rtts.end());
    out(QStringLiteral("round trip     %1 ms (median of 20)").arg(rtts[10], 0, 'f', 1));

    plumacode::shared::FolderFilter filter;
    filter.folderExcludes = {".git", "node_modules"};
    {
        QElapsedTimer t;
        t.start();
        int files = 0;
        double first = -1;
        c.until(c.send(protocol::ListFiles, protocol::Writer().str(folder).filter(filter).payload()), protocol::Done,
                [&](const Connection::Frame& f) {
                    if (f.type != protocol::Paths) return;
                    if (first < 0) first = ms(t);
                    files += int(protocol::Reader(f.payload).u32());
                });
        out(QStringLiteral("index          %1 files, first at %2 ms, all in %3 ms")
                .arg(files).arg(first, 0, 'f', 0).arg(ms(t), 0, 'f', 0));
    }
    // Find in Files (R-NF-7).
    {
        QElapsedTimer t;
        t.start();
        double first = -1;
        quint32 searched = 0, matches = 0;
        protocol::Writer w;
        w.str(folder).filter(filter).str(find.toStdString()).u8(0).u8(0).u8(0).str("").u64(50 << 20).u32(10000);
        c.until(c.send(protocol::FindInFiles, w.payload()), protocol::SearchDone, [&](const Connection::Frame& f) {
            if (f.type == protocol::Hits && first < 0) first = ms(t);
            if (f.type == protocol::SearchDone) {
                protocol::Reader r(f.payload);
                searched = r.u32();
                matches = r.u32();
            }
        });
        out(QStringLiteral("find           %1 matches in %2 files, first at %3 ms, all in %4 ms")
                .arg(matches).arg(searched).arg(first, 0, 'f', 0).arg(ms(t), 0, 'f', 0));
    }
    // Save and open 1 MiB (R-NF-4).
    if (!writePath.isEmpty()) {
        std::string data(1 << 20, '\0');
        for (size_t i = 0; i < data.size(); ++i) data[i] = char('a' + i % 26);
        QElapsedTimer t;
        t.start();
        protocol::Writer w;
        w.str(writePath.toStdString()).u8(0).stat({}).raw(data);
        c.until(c.send(protocol::WriteFile, w.payload()), protocol::Done, [](auto&) {});
        out(QStringLiteral("save 1 MiB     %1 ms").arg(ms(t), 0, 'f', 0));
        t.restart();
        qint64 bytes = 0;
        c.until(c.send(protocol::ReadFile, protocol::Writer().str(writePath.toStdString()).payload()), protocol::Done,
                [&](const Connection::Frame& f) {
                    if (f.type == protocol::Data) bytes += qint64(f.payload.size());
                });
        out(QStringLiteral("open 1 MiB     %1 KiB in %2 ms").arg(bytes / 1024).arg(ms(t), 0, 'f', 0));
    }

    c.send(protocol::Quit);
    c.proc.closeWriteChannel();
    c.proc.waitForFinished(5000);
    out(QStringLiteral("total          %1 ms").arg(ms(total), 0, 'f', 0));
    return 0;
}

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD
//
// remote-probe (phase 7, block 0 spike): connects to a server with the system's ssh, installs
// plumacode-agent through the same connection if it is missing, and measures what "open a
// remote folder" costs.
//
//   remote-probe [options] DESTINATION FOLDER
//
//   DESTINATION      what you would pass to ssh (alias or user@host); "local" runs the agent
//                    of this machine directly, without ssh
//   FOLDER           remote folder to list
//   --agents DIR     folder with plumacode-agent-<os>-<arch> (linux/macos/freebsd, x86_64/arm64)
//   -o OPTION        passed to ssh as -o OPTION (repeatable); -F FILE and -p PORT too
//   --read FILE      remote file to read (absolute)
//   --write FILE     remote file to write 1 MiB to (absolute; it is overwritten)
//   --ssh PROGRAM    the ssh to run (default: ssh from PATH)
//
// When ssh needs a password, a passphrase or confirmation of a new host key, it runs this same
// program as SSH_ASKPASS, which shows a dialog (or answers $PLUMACODE_ASKPASS_ANSWER, for tests).

#include <QApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QInputDialog>
#include <QMessageBox>
#include <QProcess>
#include <QStringList>
#include <QtEndian>

#include <algorithm>
#include <cstdio>

namespace {

enum Type : quint8 {
    Hello = 1, ListTree = 2, Read = 3, Write = 4, Stat = 5, Quit = 6,
    HelloReply = 0x81, TreeChunk = 0x82, Done = 0x83, Data = 0x84, Error = 0x85, StatReply = 0x86,
};

// The remote side of the bootstrap. One compound command, so the shell has parsed all of it
// before it runs `read`, and nothing else is sent until it asks for it.
const char* kBoot = R"SH({
os=$(uname -s); arch=$(uname -m)
echo "PLUMA-BOOT $os $arch"
read -r cmd sub size sum || exit 1
dir="${XDG_CACHE_HOME:-$HOME/.cache}/plumacode/agent/$sub"; agent="$dir/plumacode-agent"
if [ ! -x "$agent" ]; then
  echo PLUMA-SEND
  mkdir -p "$dir" || { echo "PLUMA-FAIL cannot create $dir"; exit 1; }
  tmp="$dir/.upload.$$"
  head -c "$size" > "$tmp" || { echo "PLUMA-FAIL cannot write $tmp"; exit 1; }
  got=$( (sha256sum "$tmp" || shasum -a 256 "$tmp" || sha256 -q "$tmp") 2>/dev/null | cut -d' ' -f1)
  if [ "$got" != "$sum" ]; then rm -f "$tmp"; echo "PLUMA-FAIL checksum ($got)"; exit 1; fi
  chmod 700 "$tmp" && mv -f "$tmp" "$agent" || { echo "PLUMA-FAIL cannot install"; exit 1; }
fi
echo PLUMA-READY
exec "$agent"
}
)SH";

void out(const QString& s) { std::fprintf(stdout, "%s\n", qPrintable(s)); std::fflush(stdout); }
[[noreturn]] void fail(const QString& s) { std::fprintf(stderr, "remote-probe: %s\n", qPrintable(s)); std::exit(1); }

int askpass(int argc, char** argv)
{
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
        const auto b = QMessageBox::question(nullptr, QStringLiteral("SSH"), prompt);
        if (b != QMessageBox::Yes) return 1;
        std::fprintf(stdout, "yes\n");
        return 0;
    }
    bool ok = false;
    const QString text = QInputDialog::getText(nullptr, QStringLiteral("SSH"), prompt, QLineEdit::Password,
                                               {}, &ok);
    if (!ok) return 1;
    std::fprintf(stdout, "%s\n", qPrintable(text));
    return 0;
}

class Connection {
public:
    QProcess proc;
    QByteArray buf;

    QByteArray readLine(int timeoutMs = 30000)
    {
        QElapsedTimer t;
        t.start();
        for (;;) {
            if (const qsizetype nl = buf.indexOf('\n'); nl >= 0) {
                QByteArray line = buf.left(nl);
                buf.remove(0, nl + 1);
                return line.trimmed();
            }
            pump(timeoutMs - int(t.elapsed()));
        }
    }
    void pump(int timeoutMs)
    {
        if (timeoutMs <= 0) fail(QStringLiteral("timed out"));
        if (proc.bytesAvailable() == 0 && !proc.waitForReadyRead(timeoutMs)) {
            if (proc.state() != QProcess::Running)
                fail(QStringLiteral("connection closed (exit %1)").arg(proc.exitCode()));
            fail(QStringLiteral("timed out"));
        }
        buf += proc.readAllStandardOutput();
    }
    void send(quint32 id, Type type, const QByteArray& payload = {})
    {
        QByteArray f(9, '\0');
        qToLittleEndian<quint32>(quint32(5 + payload.size()), f.data());
        qToLittleEndian<quint32>(id, f.data() + 4);
        f[8] = char(type);
        proc.write(f + payload);
    }
    struct Frame { quint32 id; Type type; QByteArray payload; };
    Frame frame()
    {
        while (buf.size() < 4 || buf.size() < 4 + qFromLittleEndian<quint32>(buf.constData())) pump(60000);
        const quint32 size = qFromLittleEndian<quint32>(buf.constData());
        Frame f{qFromLittleEndian<quint32>(buf.constData() + 4), Type(quint8(buf[8])), buf.mid(9, size - 5)};
        buf.remove(0, 4 + size);
        if (f.type == Error) fail(QStringLiteral("agent: %1").arg(QString::fromUtf8(f.payload.mid(8))));
        return f;
    }
};

QByteArray str(const QByteArray& s)
{
    QByteArray o(4, '\0');
    qToLittleEndian<quint32>(quint32(s.size()), o.data());
    return o + s;
}

QString agentName(const QString& os, const QString& arch)
{
    const QString o = os == QLatin1String("Darwin") ? QStringLiteral("macos") : os.toLower();
    const QString a = (arch == QLatin1String("aarch64") || arch == QLatin1String("arm64")) ? QStringLiteral("arm64")
                    : (arch == QLatin1String("amd64") || arch == QLatin1String("x86_64")) ? QStringLiteral("x86_64")
                    : arch;
    return QStringLiteral("plumacode-agent-%1-%2").arg(o, a);
}

double ms(const QElapsedTimer& t) { return double(t.nsecsElapsed()) / 1e6; }

} // namespace

int main(int argc, char** argv)
{
    if (qEnvironmentVariableIsSet("PLUMACODE_ASKPASS")) return askpass(argc, argv);
    QCoreApplication app(argc, argv);

    QStringList args = app.arguments().mid(1), sshArgs, positional;
    QString agents, readPath, writePath, ssh = QStringLiteral("ssh");
    for (int i = 0; i < args.size(); ++i) {
        const QString& a = args[i];
        auto next = [&] { if (i + 1 >= args.size()) fail(a + QStringLiteral(" needs a value")); return args[++i]; };
        if (a == QLatin1String("--agents")) agents = next();
        else if (a == QLatin1String("--read")) readPath = next();
        else if (a == QLatin1String("--write")) writePath = next();
        else if (a == QLatin1String("--ssh")) ssh = next();
        else if (a == QLatin1String("-o") || a == QLatin1String("-F") || a == QLatin1String("-p")) sshArgs << a << next();
        else positional << a;
    }
    if (positional.size() != 2) fail(QStringLiteral("usage: remote-probe [options] DESTINATION FOLDER"));
    const QString dest = positional[0], folder = positional[1];

    Connection c;
    c.proc.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    QElapsedTimer total;
    total.start();
    if (dest == QLatin1String("local")) {
        c.proc.start(QDir(agents).filePath(QStringLiteral("plumacode-agent")), {});
    } else {
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("SSH_ASKPASS"), QCoreApplication::applicationFilePath());
        env.insert(QStringLiteral("SSH_ASKPASS_REQUIRE"), QStringLiteral("force"));
        env.insert(QStringLiteral("PLUMACODE_ASKPASS"), QStringLiteral("1"));
        if (!env.contains(QStringLiteral("DISPLAY"))) env.insert(QStringLiteral("DISPLAY"), QStringLiteral(":0"));
        c.proc.setProcessEnvironment(env);
        c.proc.start(ssh, sshArgs + QStringList{QStringLiteral("-T"), QStringLiteral("-e"), QStringLiteral("none"),
                                                     QStringLiteral("-o"), QStringLiteral("ServerAliveInterval=15"), dest, QStringLiteral("sh")});
        if (!c.proc.waitForStarted()) fail(QStringLiteral("cannot run ssh"));
        c.proc.write(kBoot);

        QByteArray line;
        do line = c.readLine(); while (!line.startsWith("PLUMA-BOOT "));
        const double boot = ms(total);
        const QList<QByteArray> parts = line.split(' ');
        if (parts.size() < 3) fail(QStringLiteral("bad boot line"));
        const QString name = agentName(QString::fromUtf8(parts[1]), QString::fromUtf8(parts[2]));
        QFile file(QDir(agents).filePath(name));
        if (!file.open(QIODevice::ReadOnly)) fail(QStringLiteral("no agent for this server: %1").arg(name));
        const QByteArray binary = file.readAll();
        const QByteArray sha = QCryptographicHash::hash(binary, QCryptographicHash::Sha256).toHex();
        c.proc.write("CHECK " + QByteArray(PLUMACODE_AGENT_VERSION) + '-' + sha.left(12) + ' '
                     + QByteArray::number(binary.size()) + ' ' + sha + '\n');
        line = c.readLine();
        bool uploaded = false;
        if (line == "PLUMA-SEND") {
            c.proc.write(binary);
            line = c.readLine(120000);
            uploaded = true;
        }
        if (line != "PLUMA-READY") fail(QString::fromUtf8(line));
        out(QStringLiteral("server         %1 %2 (%3)").arg(QString::fromUtf8(parts[1]), QString::fromUtf8(parts[2]), name));
        out(QStringLiteral("ssh + shell    %1 ms").arg(boot, 0, 'f', 0));
        out(QStringLiteral("agent ready    %1 ms%2").arg(ms(total), 0, 'f', 0)
                .arg(uploaded ? QStringLiteral(" (uploaded %1 KiB)").arg(binary.size() / 1024) : QStringLiteral(" (already installed)")));
    }

    quint32 id = 0;
    c.send(++id, Hello);
    const auto hello = c.frame();
    out(QStringLiteral("hello          %1 ms").arg(ms(total), 0, 'f', 0));
    Q_UNUSED(hello);

    // Round trip: median of 20 stats.
    QList<double> rtts;
    for (int i = 0; i < 20; ++i) {
        QElapsedTimer t;
        t.start();
        c.send(++id, Stat, str(folder.toUtf8()));
        c.frame();
        rtts << ms(t);
    }
    std::sort(rtts.begin(), rtts.end());
    out(QStringLiteral("round trip     %1 ms (median of 20)").arg(rtts[10], 0, 'f', 1));

    // The whole tree, streamed.
    {
        QElapsedTimer t;
        t.start();
        c.send(++id, ListTree, str(folder.toUtf8()));
        qint64 entries = 0, bytes = 0;
        double firstChunk = -1;
        for (;;) {
            const auto f = c.frame();
            if (f.type == Done) break;
            if (firstChunk < 0) firstChunk = ms(t);
            bytes += f.payload.size();
            for (qsizetype p = 0; p < f.payload.size();) {
                p += 17;
                p += 4 + qFromLittleEndian<quint32>(f.payload.constData() + p);
                ++entries;
            }
        }
        out(QStringLiteral("list tree      %1 entries, first chunk %2 ms, all %3 ms, %4 KiB")
                .arg(entries).arg(firstChunk, 0, 'f', 0).arg(ms(t), 0, 'f', 0).arg(bytes / 1024));
    }

    if (!writePath.isEmpty()) {
        QByteArray data(1 << 20, '\0');
        for (int i = 0; i < data.size(); ++i) data[i] = char('a' + i % 26);
        QElapsedTimer t;
        t.start();
        c.send(++id, Write, str(writePath.toUtf8()) + data);
        c.frame();
        out(QStringLiteral("write 1 MiB    %1 ms").arg(ms(t), 0, 'f', 0));
        if (readPath.isEmpty()) readPath = writePath;
    }
    if (!readPath.isEmpty()) {
        QElapsedTimer t;
        t.start();
        c.send(++id, Read, str(readPath.toUtf8()));
        qint64 bytes = 0;
        for (;;) {
            const auto f = c.frame();
            if (f.type == Done) break;
            bytes += f.payload.size();
        }
        out(QStringLiteral("read           %1 KiB in %2 ms").arg(bytes / 1024).arg(ms(t), 0, 'f', 0));
    }

    c.send(++id, Quit);
    c.proc.closeWriteChannel();
    c.proc.waitForFinished(5000);
    out(QStringLiteral("total          %1 ms").arg(ms(total), 0, 'f', 0));
    return 0;
}

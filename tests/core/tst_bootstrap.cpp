// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// R-06: the script that installs and starts plumacode-agent on a server (shared/Bootstrap.h),
// run here with this machine's sh and agent, in a home folder of its own.

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>
#include <QtEndian>

#include "shared/Bootstrap.h"
#include "shared/Protocol.h"

using plumacode::shared::AgentBuild;

namespace {

QByteArray agentBinary() {
    QFile f(QStringLiteral(PLUMACODE_AGENT_PATH));
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

// Every build name points at this machine's agent: the script picks the one for this system.
std::vector<AgentBuild> builds(const QByteArray& binary) {
    const std::string sha = QCryptographicHash::hash(binary, QCryptographicHash::Sha256).toHex().toStdString();
    std::vector<AgentBuild> list;
    for (const char* name : {"linux-x86_64", "linux-arm64", "macos-x86_64", "macos-arm64", "freebsd-x86_64", "freebsd-arm64"})
        list.push_back({name, uint64_t(binary.size()), sha});
    return list;
}

class Session {
public:
    explicit Session(const QString& home) {
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("HOME"), home);
        env.remove(QStringLiteral("XDG_CACHE_HOME"));
        proc.setProcessEnvironment(env);
        proc.start(QStringLiteral("/bin/sh"), {});
    }
    ~Session() {
        proc.closeWriteChannel();
        if (!proc.waitForFinished(5000)) proc.kill();
    }
    // The next "PLUMA-" line (lines before it are the shell's start-up noise).
    QByteArray line() {
        for (;;) {
            while (!proc.canReadLine())
                if (!proc.waitForReadyRead(10000)) return QByteArray("(nothing)");
            const QByteArray l = proc.readLine().trimmed();
            if (l.startsWith("PLUMA-")) return l;
        }
    }
    // The agent's greeting: a HelloReply frame with id 0.
    bool hello() {
        while (proc.bytesAvailable() < 9)
            if (!proc.waitForReadyRead(10000)) return false;
        const QByteArray head = proc.peek(9);
        return qFromLittleEndian<quint32>(head.constData() + 4) == 0 &&
               quint8(head[8]) == plumacode::shared::protocol::HelloReply;
    }
    QProcess proc;
};

}  // namespace

class TestBootstrap : public QObject {
    Q_OBJECT

private slots:
    void installsOnceThenStarts() {
        const QByteArray binary = agentBinary();
        QVERIFY(!binary.isEmpty());
        QTemporaryDir home;
        const std::string script = plumacode::shared::bootstrapScript("1.2.3", builds(binary));
        {
            Session s(home.path());
            s.proc.write("echo noise from a profile\n");
            s.proc.write(script.c_str());
            const QByteArray send = s.line();
            QVERIFY2(send.startsWith("PLUMA-SEND "), send.constData());
            s.proc.write(binary);
            const QByteArray ready = s.line();
            QCOMPARE(ready, "PLUMA-READY " + send.mid(11));
            QVERIFY(s.hello());
        }
        const QString sha = QString::fromLatin1(QCryptographicHash::hash(binary, QCryptographicHash::Sha256).toHex());
        const QString installed = home.filePath(QStringLiteral(".cache/plumacode/agent/1.2.3-%1/plumacode-agent").arg(sha.left(12)));
        QVERIFY(QFileInfo(installed).isExecutable());
        {
            Session s(home.path());  // installed: it starts without asking for the binary
            s.proc.write(script.c_str());
            QVERIFY(s.line().startsWith("PLUMA-READY "));
            QVERIFY(s.hello());
        }
    }

    void rejectsAnotherBinary() {
        QByteArray binary = agentBinary();
        QTemporaryDir home;
        const std::string script = plumacode::shared::bootstrapScript("1.2.3", builds(binary));
        binary[binary.size() / 2] = char(binary[binary.size() / 2] ^ 0x5A);  // not what the checksum says
        Session s(home.path());
        s.proc.write(script.c_str());
        QVERIFY(s.line().startsWith("PLUMA-SEND "));
        s.proc.write(binary);
        QCOMPARE(s.line(), QByteArray("PLUMA-FAIL checksum"));
        const QDir agents(home.filePath(QStringLiteral(".cache/plumacode/agent")));
        for (const QString& version : agents.entryList(QDir::Dirs | QDir::NoDotAndDotDot))  // nothing installed or left
            QVERIFY(QDir(agents.filePath(version)).entryList(QDir::Files | QDir::Hidden).isEmpty());
    }

    void customFolder() {
        const QByteArray binary = agentBinary();
        QTemporaryDir home;
        Session s(home.path());
        s.proc.write(plumacode::shared::bootstrapScript("1.2.3", builds(binary), "~/my agents").c_str());
        QVERIFY(s.line().startsWith("PLUMA-SEND "));
        s.proc.write(binary);
        QVERIFY(s.line().startsWith("PLUMA-READY "));
        QVERIFY(QDir(home.filePath(QStringLiteral("my agents"))).exists());
    }

    void unsupportedSystem() {
        QTemporaryDir home;
        Session s(home.path());
        s.proc.write(plumacode::shared::bootstrapScript("1.2.3", {{"plan9-mips", 1, "00"}}).c_str());
        QVERIFY(s.line().startsWith("PLUMA-FAIL unsupported "));
    }
};

QTEST_GUILESS_MAIN(TestBootstrap)
#include "tst_bootstrap.moc"

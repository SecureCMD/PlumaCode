// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Phase 7, block 4: the connection to a server and its file system (remote/), against this
// machine's agent. A fake ssh (fake-ssh.sh) runs `sh` here instead of on a server, so everything after ssh is
// the real thing: the bootstrap script, uploading the agent, the protocol, watching and
// reconnecting. Its destination picks what it pretends: "password-…" asks for a password
// through SSH_ASKPASS (this test program, in askpass mode), "unknown-…" and "changed-…" fail as
// ssh does for an unknown host or a changed host key.

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QSignalSpy>
#include <QTimer>
#include <QTemporaryDir>
#include <QScopeGuard>
#include <QTest>

#include <memory>
#include <sys/stat.h>
#include <optional>

#include "BenchFactor.h"
#include "fs/FileSystem.h"
#include "remote/Connection.h"
#include "remote/RemoteFileSystem.h"
#include "remote/RemotePath.h"
#include "fs/Paths.h"
#include "remote/Wsl.h"
#include "remote/SshConfig.h"
#include "search/FileIndexer.h"
#include "search/FindInFiles.h"

using plumacode::FileEntry;
using plumacode::FileInfo;
using plumacode::FileResult;
using plumacode::FileSystem;
using plumacode::remote::Connection;
using plumacode::remote::RemoteFileSystem;

namespace {

constexpr int kTimeout = 20000;

bool writeFile(const QString& path, const QByteArray& bytes) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
}

QByteArray readFile(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

// Runs the event loop until `done` is set.
template <typename T>
bool wait(const std::optional<T>& done) {
    return QTest::qWaitFor([&] { return done.has_value(); }, kTimeout);
}

}  // namespace

class TestRemote : public QObject {
    Q_OBJECT

    QTemporaryDir tmp_;
    QString root_;      // the "server's" files
    QString answer_;    // what the password question gets ("" cancels)
    QStringList answers_;  // answers to give first, one per question
    int retries_ = 0;      // questions asked again after a refused answer
    int questions_ = 0;

    QString path(const QString& destination, const QString& relative = {}) const {
        return plumacode::remote::join(destination, relative.isEmpty() ? root_ : root_ + u'/' + relative);
    }
    Connection* connected(const QString& destination) {
        Connection* c = Connection::to(destination);
        c->open();
        if (!QTest::qWaitFor([c] { return c->state() == Connection::State::Connected; }, kTimeout)) {
            qWarning() << "not connected:" << c->error();
            return nullptr;
        }
        return c;
    }
    QStringList sshCalls() const {
        return QString::fromUtf8(readFile(tmp_.filePath(QStringLiteral("ssh.log")))).split(u'\n', Qt::SkipEmptyParts);
    }

private slots:
    void initTestCase() {
        QVERIFY(tmp_.isValid());
        root_ = tmp_.filePath(QStringLiteral("server"));
        QVERIFY(QDir().mkpath(root_));

        // Every build is this machine's agent: the script picks the one for this system.
        const QByteArray agent = readFile(QStringLiteral(PLUMACODE_AGENT_PATH));
        QVERIFY(!agent.isEmpty());
        const QString agents = tmp_.filePath(QStringLiteral("agents"));
        for (const char* name : {"linux-x86_64", "linux-arm64", "macos-x86_64", "macos-arm64", "freebsd-x86_64", "freebsd-arm64"})
            QVERIFY(writeFile(agents + QStringLiteral("/plumacode-agent-") + QLatin1String(name), agent));

        const QString ssh = tmp_.filePath(QStringLiteral("fake-ssh"));
        QVERIFY(writeFile(ssh, readFile(QStringLiteral(FAKE_SSH_PATH))));
        QFile::setPermissions(ssh, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        qputenv("FAKE_SSH_LOG", tmp_.filePath(QStringLiteral("ssh.log")).toLocal8Bit());

        Connection::Options options;
        options.ssh = ssh;
        options.agentsDir = agents;
        options.agentDir = tmp_.filePath(QStringLiteral("installed"));
        options.connectTimeoutMs = kTimeout;
        Connection::setOptions(options);
        Connection::setAskHandler([this](const Connection::Question& q, const Connection::Answer& answer) {
            ++questions_;
            retries_ += q.retry ? 1 : 0;
            QVERIFY(q.secret);
            QVERIFY(q.prompt.contains(QLatin1String("password")));
            // Answered later, from the event loop, as a dialog would.
            QTimer::singleShot(10, [this, answer] {
                const QString reply = answers_.isEmpty() ? answer_ : answers_.takeFirst();
                answer(reply.isEmpty() ? std::nullopt : std::optional<QString>(reply));
            });
        });
    }

    void remotePaths() {
        using plumacode::remote::parse;
        using plumacode::remote::sshArguments;
        QCOMPARE(parse(QStringLiteral("ssh://dev/home/me/a.txt"))->destination, QStringLiteral("dev"));
        QCOMPARE(parse(QStringLiteral("ssh://dev/home/me/a.txt"))->path, QStringLiteral("/home/me/a.txt"));
        QCOMPARE(parse(QStringLiteral("ssh://me@dev:2222/"))->destination, QStringLiteral("me@dev:2222"));
        QCOMPARE(parse(QStringLiteral("ssh://[::1]:22/x"))->destination, QStringLiteral("[::1]:22"));
        QVERIFY(!parse(QStringLiteral("ssh://dev")));
        QVERIFY(!parse(QStringLiteral("/home/me")));
        QVERIFY(!parse(QStringLiteral("ssh://-oProxyCommand=x/")));  // never an ssh option
        QCOMPARE(plumacode::remote::join(QStringLiteral("dev"), QStringLiteral("/a")), QStringLiteral("ssh://dev/a"));

        QCOMPARE(*sshArguments(QStringLiteral("dev")), QStringList{QStringLiteral("dev")});
        QCOMPARE(*sshArguments(QStringLiteral("me@dev:2222")),
                 (QStringList{QStringLiteral("-p"), QStringLiteral("2222"), QStringLiteral("me@dev")}));
        QCOMPARE(*sshArguments(QStringLiteral("[fe80::1]:22")),
                 (QStringList{QStringLiteral("-p"), QStringLiteral("22"), QStringLiteral("fe80::1")}));
        QCOMPARE(*sshArguments(QStringLiteral("fe80::1")), QStringList{QStringLiteral("fe80::1")});
        QVERIFY(!sshArguments(QStringLiteral("dev:0")));
        QVERIFY(!sshArguments(QStringLiteral("dev:")));
        QVERIFY(!sshArguments(QStringLiteral("a b")));
        QVERIFY(!sshArguments(QString()));
        QVERIFY(FileSystem::forPath(QStringLiteral("ssh://dev/x")) == RemoteFileSystem::of(QStringLiteral("dev")));
        QVERIFY(FileSystem::forPath(QStringLiteral("/x")) == FileSystem::local());
    }

    // R-30: a WSL distribution's files, "wsl://NAME/path", destination "wsl+NAME".
    void wslPaths() {
        using namespace plumacode::remote;
        const auto p = parse(QStringLiteral("wsl://Ubuntu-22.04/home/me/a.txt"));
        QVERIFY(p);
        QCOMPARE(p->destination, QStringLiteral("wsl+Ubuntu-22.04"));
        QCOMPARE(p->path, QStringLiteral("/home/me/a.txt"));
        QCOMPARE(join(p->destination, p->path), QStringLiteral("wsl://Ubuntu-22.04/home/me/a.txt"));
        QVERIFY(isRemote(QStringLiteral("wsl://Ubuntu/")));
        QVERIFY(!parse(QStringLiteral("wsl://Ubuntu")));
        QVERIFY(!parse(QStringLiteral("wsl://Ub untu/x")));
        QVERIFY(!parse(QStringLiteral("wsl:///x")));
        QCOMPARE(*wslDistribution(QStringLiteral("wsl+Debian")), QStringLiteral("Debian"));
        QVERIFY(!wslDistribution(QStringLiteral("dev")));
        QVERIFY(!wslDistribution(QStringLiteral("wsl+a;b")));
        QCOMPARE(displayName(QStringLiteral("wsl+Debian")), QStringLiteral("Debian (WSL)"));
        QCOMPARE(displayName(QStringLiteral("dev")), QStringLiteral("dev"));
        QCOMPARE(plumacode::paths::display(QStringLiteral("wsl://Debian/home/me")), QStringLiteral("Debian (WSL):/home/me"));
        // Windows' share of its files: inside the distribution.
        QCOMPARE(*fromWslShare(QStringLiteral("\\\\wsl.localhost\\Ubuntu\\home\\me")), QStringLiteral("wsl://Ubuntu/home/me"));
        QCOMPARE(*fromWslShare(QStringLiteral("//wsl$/Ubuntu/home/me/a.txt")), QStringLiteral("wsl://Ubuntu/home/me/a.txt"));
        QCOMPARE(*fromWslShare(QStringLiteral("//WSL.LOCALHOST/Ubuntu")), QStringLiteral("wsl://Ubuntu/"));
        QVERIFY(!fromWslShare(QStringLiteral("//server/share/x")));
        QVERIFY(!fromWslShare(QStringLiteral("C:/Users/me")));
        QCOMPARE(plumacode::paths::absolute(QStringLiteral("//wsl.localhost/Ubuntu/home/me/../me/x")),
                 QStringLiteral("wsl://Ubuntu/home/me/x"));
        QVERIFY(FileSystem::forPath(QStringLiteral("wsl://Ubuntu/x")) == RemoteFileSystem::of(QStringLiteral("wsl+Ubuntu")));

        // Reached with wsl.exe, as the default user, with no network.
        Connection::Options o;
        const auto ssh = Connection::command(QStringLiteral("dev"), o);
        QVERIFY(ssh && ssh->first == QStringLiteral("ssh") && ssh->second.endsWith(QStringLiteral("sh")));
        const auto wsl = Connection::command(QStringLiteral("wsl+Ubuntu"), o);
        QVERIFY(wsl);
        QCOMPARE(wsl->first, QStringLiteral("wsl.exe"));
        QCOMPARE(wsl->second, (QStringList{QStringLiteral("-d"), QStringLiteral("Ubuntu"), QStringLiteral("--exec"), QStringLiteral("sh")}));
        QVERIFY(!Connection::command(QStringLiteral("wsl+"), o));
    }

    // R-30: `wsl -l -q`: UTF-16 (with or without a BOM) or UTF-8, Docker Desktop's left out.
    void wslDistributions() {
        using plumacode::remote::wsl::parseDistributions;
        const QString names = QStringLiteral("Ubuntu\r\nDebian\r\ndocker-desktop\r\ndocker-desktop-data\r\n\r\n");
        QByteArray utf16(reinterpret_cast<const char*>(names.utf16()), names.size() * 2);
        const QStringList expected{QStringLiteral("Ubuntu"), QStringLiteral("Debian")};
        QCOMPARE(parseDistributions(utf16), expected);
        QCOMPARE(parseDistributions(QByteArray("\xFF\xFE") + utf16), expected);
        QCOMPARE(parseDistributions(names.toUtf8()), expected);
        QVERIFY(parseDistributions(QByteArray()).isEmpty());
    }

    // R-30: a folder in WSL works as a server's: the agent, installed and run through wsl.exe.
    void wslConnection() {
        Connection::Options options = Connection::options();
        const Connection::Options saved = options;
        options.wsl = options.ssh;  // the fake one: runs sh here, whatever it is given
        Connection::setOptions(options);
        Connection* c = connected(QStringLiteral("wsl+Ubuntu"));
        QVERIFY(c);
        QVERIFY(sshCalls().constLast().endsWith(QLatin1String("-d Ubuntu --exec sh")));
        QVERIFY(writeFile(root_ + QStringLiteral("/in-wsl.txt"), "x"));
        std::optional<QString> listError;
        QStringList names;
        RemoteFileSystem::of(QStringLiteral("wsl+Ubuntu"))->listDirectory(path(QStringLiteral("wsl+Ubuntu")), this,
                                                                          [&](QList<FileEntry> entries, const QString& error) {
            for (const FileEntry& e : entries) names << e.name;
            listError = error;
        });
        QVERIFY(wait(listError));
        QVERIFY2(listError->isEmpty(), qPrintable(*listError));
        QVERIFY(names.contains(QStringLiteral("in-wsl.txt")));
        QVERIFY(QFile::remove(root_ + QStringLiteral("/in-wsl.txt")));  // the other tests' "server"
        QVERIFY(path(QStringLiteral("wsl+Ubuntu")).startsWith(QLatin1String("wsl://Ubuntu/")));
        c->close();

        options.wsl = tmp_.filePath(QStringLiteral("no-such-wsl"));
        Connection::setOptions(options);
        Connection* d = Connection::to(QStringLiteral("wsl+Debian"));
        d->open();
        QVERIFY(QTest::qWaitFor([d] { return d->state() == Connection::State::Disconnected; }, kTimeout));
        QVERIFY2(d->error().contains(QLatin1String("Cannot run WSL")), qPrintable(d->error()));
        Connection::setOptions(saved);
    }

    // R-01: the hosts of ~/.ssh/config, without patterns, following Include.
    void sshConfig() {
        const QString dir = tmp_.filePath(QStringLiteral("sshconfig"));
        QVERIFY(writeFile(dir + QStringLiteral("/config"),
                          "# comment\n"
                          "Host dev prod *.internal !bad\n"
                          "    HostName 10.0.0.1\n"
                          "host=\"quoted one\"\n"
                          "Include " + dir.toUtf8() + "/conf.d/*.conf\n"
                          "Host dev\n"
                          "Host *\n"));
        QVERIFY(writeFile(dir + QStringLiteral("/conf.d/a.conf"), "Host from-include\n"));
        QVERIFY(writeFile(dir + QStringLiteral("/conf.d/b.txt"), "Host not-included\n"));
        QCOMPARE(plumacode::remote::sshConfigHosts(dir + QStringLiteral("/config")),
                 (QStringList{QStringLiteral("dev"), QStringLiteral("prod"), QStringLiteral("quoted one"),
                              QStringLiteral("from-include")}));
        QCOMPARE(plumacode::remote::sshConfigHosts(dir + QStringLiteral("/missing")), QStringList());
    }

    // R-06: the first connection installs the agent; the agent then answers.
    void connectsAndInstalls() {
        Connection* c = connected(QStringLiteral("server-a"));
        QVERIFY(c);
        QVERIFY(!c->server().os.isEmpty());
        QVERIFY(!c->server().home.isEmpty());
        QVERIFY(c->error().isEmpty());
        QVERIFY(QDir(tmp_.filePath(QStringLiteral("installed"))).entryList(QDir::Dirs | QDir::NoDotAndDotDot).size() == 1);
        // ssh is asked to compress, keep the connection alive and run sh.
        const QString call = sshCalls().constLast();
        QVERIFY(call.contains(QLatin1String("Compression=yes")));
        QVERIFY(call.contains(QLatin1String("ServerAliveInterval=15")));
        QVERIFY(call.endsWith(QLatin1String("server-a sh")));
    }

    void fileOperations() {
        RemoteFileSystem* fs = RemoteFileSystem::of(QStringLiteral("server-a"));
        QVERIFY(writeFile(root_ + QStringLiteral("/src/main.cpp"), "int main() {}\n"));
        QVERIFY(writeFile(root_ + QStringLiteral("/README.md"), "# Hi\n"));
        QVERIFY(writeFile(root_ + QStringLiteral("/build/out.o"), "x"));
        const QString d = QStringLiteral("server-a");

        std::optional<QList<FileEntry>> entries;
        fs->listDirectory(path(d), this, [&](QList<FileEntry> e, const QString& error) {
            QVERIFY2(error.isEmpty(), qPrintable(error));
            entries = e;
        });
        QVERIFY(wait(entries));
        std::sort(entries->begin(), entries->end(), [](auto& a, auto& b) { return a.name < b.name; });
        QCOMPARE(*entries, (QList<FileEntry>{{QStringLiteral("README.md"), false}, {QStringLiteral("build"), true},
                                             {QStringLiteral("src"), true}}));

        std::optional<QString> listError;
        fs->listDirectory(path(d, QStringLiteral("missing")), this, [&](QList<FileEntry>, const QString& error) { listError = error; });
        QVERIFY(wait(listError));
        QVERIFY(!listError->isEmpty());

        std::optional<QStringList> files;
        plumacode::FolderFilter filter;
        filter.folderExcludes = {QStringLiteral("build")};
        fs->listFiles(path(d), filter, std::make_shared<std::atomic<bool>>(false), this, {}, [&](QStringList f) { files = f; });
        QVERIFY(wait(files));
        QCOMPARE(*files, (QStringList{QStringLiteral("README.md"), QStringLiteral("src/main.cpp")}));

        // Stat: a file, a folder, nothing.
        std::optional<FileInfo> info;
        fs->stat(path(d, QStringLiteral("README.md")), this, [&](FileInfo i, const FileResult& r) {
            QVERIFY(r.ok());
            info = i;
        });
        QVERIFY(wait(info));
        QVERIFY(info->exists && !info->isDir && info->size == 5 && info->modified > 0);
        info.reset();
        fs->stat(path(d, QStringLiteral("src")), this, [&](FileInfo i, const FileResult&) { info = i; });
        QVERIFY(wait(info));
        QVERIFY(info->exists && info->isDir);
        info.reset();
        fs->stat(path(d, QStringLiteral("nothing")), this, [&](FileInfo i, const FileResult& r) {
            QVERIFY(r.ok());
            info = i;
        });
        QVERIFY(wait(info));
        QVERIFY(!info->exists);

        // Read, with progress, a file larger than one Data frame.
        QByteArray big(700 * 1024, 'a');
        for (qsizetype i = 0; i < big.size(); i += 1000) big[i] = char('0' + i % 10);
        QVERIFY(writeFile(root_ + QStringLiteral("/big.txt"), big));
        std::optional<QByteArray> read;
        FileInfo readInfo;
        QList<qint64> progress;
        fs->readFile(path(d, QStringLiteral("big.txt")), this,
                     [&](qint64 received, qint64 total) {
                         QCOMPARE(total, big.size());
                         progress.append(received);
                     },
                     [&](QByteArray bytes, FileInfo i, const FileResult& r) {
                         QVERIFY(r.ok());
                         readInfo = i;
                         read = bytes;
                     });
        QVERIFY(wait(read));
        QCOMPARE(*read, big);
        QCOMPARE(readInfo.size, big.size());
        QVERIFY(progress.size() >= 3);
        QCOMPARE(progress.constLast(), big.size());

        std::optional<FileResult> failure;
        fs->readFile(path(d, QStringLiteral("nothing")), this, {}, [&](QByteArray, FileInfo, FileResult r) { failure = r; });
        QVERIFY(wait(failure));
        QCOMPARE(failure->code, FileResult::NotFound);

        // QA-02: only regular files are read: a device has no end, and a FIFO would block one of
        // the agent's threads until something wrote to it.
        const QString fifo = root_ + QStringLiteral("/pipe");
        QCOMPARE(::mkfifo(fifo.toLocal8Bit().constData(), 0600), 0);
        for (const QString& special : {QStringLiteral("/dev/zero"), fifo}) {
            std::optional<FileResult> refused;
            const QString where = plumacode::remote::join(d, special);
            fs->readFile(where, this, {}, [&](QByteArray, FileInfo, FileResult r) { refused = r; });
            QVERIFY2(wait(refused), qPrintable(where));
            QVERIFY(!refused->ok());
            QVERIFY2(refused->message.contains(QLatin1String("not a regular file")), qPrintable(refused->message));
            refused.reset();
            fs->readRange(where, 0, 1024, this, [&](QByteArray, FileInfo, FileResult r) { refused = r; });
            QVERIFY(wait(refused));
            QVERIFY(!refused->ok());
        }
        QFile::remove(fifo);

        // Write, checking that the file is still what was read; then a conflict.
        std::optional<FileResult> written;
        FileInfo after;
        fs->writeFile(path(d, QStringLiteral("big.txt")), "new", readInfo, this, [&](FileInfo i, FileResult r) {
            after = i;
            written = r;
        });
        QVERIFY(wait(written));
        QVERIFY2(written->ok(), qPrintable(written->message));
        QCOMPARE(readFile(root_ + QStringLiteral("/big.txt")), QByteArray("new"));
        QCOMPARE(after.size, 3);
        written.reset();
        fs->writeFile(path(d, QStringLiteral("big.txt")), "stale", readInfo, this, [&](FileInfo, FileResult r) { written = r; });
        QVERIFY(wait(written));
        QCOMPARE(written->code, FileResult::Conflict);
        QCOMPARE(readFile(root_ + QStringLiteral("/big.txt")), QByteArray("new"));
        // A new file: expected to be missing still.
        written.reset();
        fs->writeFile(path(d, QStringLiteral("fresh.txt")), "hello", FileInfo{}, this, [&](FileInfo, FileResult r) { written = r; });
        QVERIFY(wait(written));
        QVERIFY(written->ok());
        written.reset();
        fs->writeFile(path(d, QStringLiteral("fresh.txt")), "again", FileInfo{}, this, [&](FileInfo, FileResult r) { written = r; });
        QVERIFY(wait(written));
        QCOMPARE(written->code, FileResult::Conflict);

        // Create.
        std::optional<FileResult> created;
        fs->createFile(path(d, QStringLiteral("src/new.h")), this, [&](FileResult r) { created = r; });
        QVERIFY(wait(created));
        QVERIFY(created->ok());
        QVERIFY(QFileInfo::exists(root_ + QStringLiteral("/src/new.h")));
        created.reset();
        fs->createFile(path(d, QStringLiteral("src/new.h")), this, [&](FileResult r) { created = r; });
        QVERIFY(wait(created));
        QCOMPARE(created->code, FileResult::Exists);

        // FT-01: a folder; renaming, never over something; deleting a folder with all it has.
        auto run = [&](auto op) {
            std::optional<FileResult> result;
            op([&](FileResult r) { result = r; });
            return wait(result) ? *result : FileResult::failed(FileResult::Other, QStringLiteral("no answer"));
        };
        QVERIFY(run([&](auto done) { fs->makeFolder(path(d, QStringLiteral("lib")), this, done); }).ok());
        QVERIFY(QFileInfo(root_ + QStringLiteral("/lib")).isDir());
        QCOMPARE(run([&](auto done) { fs->makeFolder(path(d, QStringLiteral("lib")), this, done); }).code, FileResult::Exists);
        QVERIFY(run([&](auto done) { fs->rename(path(d, QStringLiteral("src/new.h")), path(d, QStringLiteral("lib/old.h")), this, done); }).ok());
        QVERIFY(QFileInfo::exists(root_ + QStringLiteral("/lib/old.h")));
        QVERIFY(!QFileInfo::exists(root_ + QStringLiteral("/src/new.h")));
        QCOMPARE(run([&](auto done) { fs->rename(path(d, QStringLiteral("README.md")), path(d, QStringLiteral("fresh.txt")), this, done); }).code,
                 FileResult::Exists);
        QVERIFY(QFileInfo::exists(root_ + QStringLiteral("/README.md")));
        QVERIFY(writeFile(root_ + QStringLiteral("/lib/deep/er/x.txt"), "x"));
        QVERIFY(QFile::link(root_ + QStringLiteral("/src"), root_ + QStringLiteral("/lib/link")));
        QVERIFY(run([&](auto done) { fs->remove(path(d, QStringLiteral("lib")), this, done); }).ok());
        QVERIFY(!QFileInfo::exists(root_ + QStringLiteral("/lib")));
        QVERIFY(QFileInfo::exists(root_ + QStringLiteral("/src/main.cpp")));  // the link's target stays
        QCOMPARE(run([&](auto done) { fs->remove(path(d, QStringLiteral("lib")), this, done); }).code, FileResult::NotFound);
        QVERIFY(!fs->canTrash());
        // FT-02: a copy, of a file and of a folder; never over something, never into itself.
        QVERIFY(writeFile(root_ + QStringLiteral("/tree/a/b.txt"), "b"));
        QVERIFY(run([&](auto done) { fs->copy(path(d, QStringLiteral("tree")), path(d, QStringLiteral("tree2")), this, done); }).ok());
        QVERIFY(QFileInfo::exists(root_ + QStringLiteral("/tree2/a/b.txt")));
        QVERIFY(QFileInfo::exists(root_ + QStringLiteral("/tree/a/b.txt")));
        QCOMPARE(run([&](auto done) { fs->copy(path(d, QStringLiteral("README.md")), path(d, QStringLiteral("fresh.txt")), this, done); }).code,
                 FileResult::Exists);
        QVERIFY(!run([&](auto done) { fs->copy(path(d, QStringLiteral("tree")), path(d, QStringLiteral("tree/in")), this, done); }).ok());
        QVERIFY(!QFileInfo::exists(root_ + QStringLiteral("/tree/in")));

        // A path of another server is refused.
        created.reset();
        fs->createFile(path(QStringLiteral("server-b"), QStringLiteral("x")), this, [&](FileResult r) { created = r; });
        QVERIFY(wait(created));
        QCOMPARE(created->code, FileResult::Other);
    }

    // A callback whose context is gone is not called.
    void droppedWithContext() {
        RemoteFileSystem* fs = RemoteFileSystem::of(QStringLiteral("server-a"));
        bool called = false;
        auto context = std::make_unique<QObject>();
        fs->stat(path(QStringLiteral("server-a")), context.get(), [&](FileInfo, FileResult) { called = true; });
        context.reset();
        std::optional<bool> after;
        fs->stat(path(QStringLiteral("server-a")), this, [&](FileInfo, FileResult) { after = true; });
        QVERIFY(wait(after));
        QVERIFY(!called);
    }

    // QA-02: a file still coming when its context goes (a tab closed) is cancelled on the
    // server: not all of it comes.
    void readCancelledWithContext() {
        const QString d = QStringLiteral("server-a");
        RemoteFileSystem* fs = RemoteFileSystem::of(d);
        Connection* c = Connection::to(d);
        {
            QFile big(root_ + QStringLiteral("/huge.bin"));
            QVERIFY(big.open(QIODevice::WriteOnly));
            QVERIFY(big.resize(qint64(512) << 20));  // 512 MiB, sparse
        }
        auto context = std::make_unique<QObject>();
        bool started = false, called = false;
        const qint64 before = c->receivedForTesting();
        fs->readFile(path(d, QStringLiteral("huge.bin")), context.get(), [&](qint64 received, qint64) {
            if (received > 0) started = true;
        }, [&](QByteArray, FileInfo, const FileResult&) { called = true; });
        QTRY_VERIFY(started);
        context.reset();
        QTRY_VERIFY_WITH_TIMEOUT(c->pendingForTesting() == 0, 20000);
        QVERIFY(!called);
        const qint64 got = c->receivedForTesting() - before;
        QVERIFY2(got < (qint64(256) << 20), qPrintable(QStringLiteral("%1 MiB came").arg(got >> 20)));
        QFile::remove(root_ + QStringLiteral("/huge.bin"));
        // And the connection goes on.
        std::optional<bool> after;
        fs->stat(path(d), this, [&](FileInfo, FileResult r) { after = r.ok(); });
        QVERIFY(wait(after));
    }

    // R-15: changes on the server are told.
    void watching() {
        RemoteFileSystem* fs = RemoteFileSystem::of(QStringLiteral("server-a"));
        const QString d = QStringLiteral("server-a");
        QVERIFY(writeFile(root_ + QStringLiteral("/watched.txt"), "1"));
        plumacode::FileWatcher* watcher = fs->createWatcher(this);
        QSignalSpy files(watcher, &plumacode::FileWatcher::fileChanged);
        QSignalSpy dirs(watcher, &plumacode::FileWatcher::directoryChanged);
        watcher->setFiles({path(d, QStringLiteral("watched.txt"))});
        watcher->addDirectory(path(d, QStringLiteral("src")));
        // The watches are requests: let them reach the agent first.
        std::optional<bool> ready;
        fs->stat(path(d), this, [&](FileInfo, FileResult) { ready = true; });
        QVERIFY(wait(ready));

        QVERIFY(writeFile(root_ + QStringLiteral("/watched.txt"), "22"));
        QTRY_VERIFY_WITH_TIMEOUT(!files.isEmpty(), kTimeout);
        QCOMPARE(files.constFirst().constFirst().toString(), path(d, QStringLiteral("watched.txt")));
        QVERIFY(writeFile(root_ + QStringLiteral("/src/added.cpp"), ""));
        QTRY_VERIFY_WITH_TIMEOUT(!dirs.isEmpty(), kTimeout);
        QCOMPARE(dirs.constFirst().constFirst().toString(), path(d, QStringLiteral("src")));

        // R-05: after a drop it reconnects by itself, watches again and reports the watched
        // paths as changed (they may have changed meanwhile).
        Connection* c = Connection::to(d);
        files.clear();
        dirs.clear();
        QSignalSpy states(c, &Connection::stateChanged);
        c->dropForTesting();
        QTRY_VERIFY_WITH_TIMEOUT(c->reconnecting(), kTimeout);
        QVERIFY(!c->error().isEmpty());
        // A request made meanwhile waits for the connection.
        std::optional<FileInfo> info;
        fs->stat(path(d, QStringLiteral("watched.txt")), this, [&](FileInfo i, FileResult r) {
            QVERIFY2(r.ok(), qPrintable(r.message));
            info = i;
        });
        QTRY_VERIFY_WITH_TIMEOUT(c->state() == Connection::State::Connected, kTimeout);
        QVERIFY(wait(info));
        QCOMPARE(info->size, 2);
        QTRY_VERIFY_WITH_TIMEOUT(!files.isEmpty() && !dirs.isEmpty(), kTimeout);
        files.clear();
        std::optional<bool> again;
        fs->stat(path(d), this, [&](FileInfo, FileResult) { again = true; });
        QVERIFY(wait(again));
        QVERIFY(writeFile(root_ + QStringLiteral("/watched.txt"), "333"));
        QTRY_VERIFY_WITH_TIMEOUT(!files.isEmpty(), kTimeout);
        delete watcher;
    }

    // close() fails what is in flight and what comes after, with Disconnected.
    void closing() {
        Connection* c = connected(QStringLiteral("server-c"));
        QVERIFY(c);
        RemoteFileSystem* fs = RemoteFileSystem::of(QStringLiteral("server-c"));
        c->close();
        QCOMPARE(c->state(), Connection::State::Disconnected);
        std::optional<FileResult> result;
        fs->stat(path(QStringLiteral("server-c")), this, [&](FileInfo, FileResult r) { result = r; });
        QVERIFY(wait(result));
        QCOMPARE(result->code, FileResult::Disconnected);
        QVERIFY(connected(QStringLiteral("server-c")));
        c->close();
    }

    // R-03: ssh's questions go to the handler; a wrong or cancelled answer is final.
    void password() {
        answer_ = QStringLiteral("secret");
        questions_ = 0;
        Connection* c = connected(QStringLiteral("password-ok"));
        QVERIFY(c);
        QCOMPARE(questions_, 1);
        QCOMPARE(retries_, 0);
        c->close();

        // A wrong answer: ssh asks again, and the question says the last one was refused.
        answers_ = {QStringLiteral("wrong")};
        questions_ = 0;
        Connection* again = connected(QStringLiteral("password-again"));
        QVERIFY(again);
        QCOMPARE(questions_, 2);
        QCOMPARE(retries_, 1);
        again->close();

        answer_.clear();  // cancelled
        Connection* refused = Connection::to(QStringLiteral("password-cancelled"));
        refused->open();
        QTRY_VERIFY_WITH_TIMEOUT(refused->state() == Connection::State::Disconnected, kTimeout);
        QVERIFY2(refused->error().contains(QLatin1String("did not accept the login")), qPrintable(refused->error()));
    }

    // R-04: what went wrong, in words that say what to do.
    void errors() {
        auto failure = [](const QString& destination) {
            Connection* c = Connection::to(destination);
            c->open();
            if (!QTest::qWaitFor([c] { return c->state() == Connection::State::Disconnected; }, kTimeout)) return QString();
            return c->error();
        };
        QVERIFY(failure(QStringLiteral("unknown-host")).contains(QLatin1String("Cannot find the server")));
        const QString changed = failure(QStringLiteral("changed-host"));
        QVERIFY2(changed.contains(QLatin1String("identity of changed-host has changed")), qPrintable(changed));
        QVERIFY(failure(QStringLiteral("-oProxyCommand=x")).contains(QLatin1String("not a valid server name")));

        Connection::Options options = Connection::options();
        const Connection::Options saved = options;
        options.ssh = tmp_.filePath(QStringLiteral("no-such-ssh"));
        Connection::setOptions(options);
        QVERIFY(failure(QStringLiteral("server-d")).contains(QLatin1String("Cannot run ssh")));
        options = saved;
        options.agentsDir = tmp_.filePath(QStringLiteral("no-agents"));
        Connection::setOptions(options);
        QVERIFY(failure(QStringLiteral("server-d")).contains(QLatin1String("does not include the remote agent")));
        Connection::setOptions(saved);
    }

    // R-18: Find in Files on a server gives what it gives here, match for match: the agent
    // and the app share the search, the listing and the cutting of long lines.
    void searching() {
        const QString base = root_ + QStringLiteral("/find");
        QVERIFY(writeFile(base + QStringLiteral("/a.cpp"), "int main() {\n    return value_1 + Value_2;\n}\n"));
        QVERIFY(writeFile(base + QStringLiteral("/b.txt"), "no match here\n\tvalue_3\r\n"));
        QVERIFY(writeFile(base + QStringLiteral("/sub/c.cpp"),
                          "café value_4\n" + QByteArray(500, 'x') + "value_5" + QByteArray(500, 'y') + "\n" +
                              QByteArray(30, 'z') + " value_6 ñ" + QByteArray(400, 'w') + "\n"));
        QVERIFY(writeFile(base + QStringLiteral("/sub/d.min.js"), "value_7\n"));
        QVERIFY(writeFile(base + QStringLiteral("/bin.dat"), QByteArray("value_8\0\0binary", 15)));
        QVERIFY(writeFile(base + QStringLiteral("/ignored.log"), "value_9\n"));
        QVERIFY(writeFile(base + QStringLiteral("/build/e.cpp"), "value_10\n"));
        QVERIFY(writeFile(base + QStringLiteral("/.gitignore"), "*.log\n"));
        plumacode::FolderFilter filter = plumacode::FolderFilter::defaults();
        filter.folderExcludes.append(QStringLiteral("build"));

        struct Outcome {
            QList<plumacode::FileMatches> files;
            int searched = -1;
            bool complete = false;
            QString error;
        };
        auto search = [&](const QString& root, const QString& pattern, plumacode::SearchOptions options,
                          const QString& where = {}, int maxMatches = 10000) {
            plumacode::FindInFiles finder;
            plumacode::FindInFilesRequest request;
            request.root = root;
            if (!plumacode::remote::isRemote(root)) request.files = plumacode::listFiles(root, filter);
            request.filter = filter;
            request.pattern = pattern;
            request.options = options;
            request.where = where;
            request.maxMatches = maxMatches;
            Outcome out;
            bool done = false;
            connect(&finder, &plumacode::FindInFiles::found, &finder,
                    [&](const QList<plumacode::FileMatches>& files) { out.files.append(files); });
            connect(&finder, &plumacode::FindInFiles::finished, &finder, [&](int searched, int, bool complete) {
                out.searched = searched;
                out.complete = complete;
                done = true;
            });
            connect(&finder, &plumacode::FindInFiles::failed, &finder, [&](const QString& error) {
                out.error = error;
                done = true;
            });
            if (!finder.start(request)) return out;
            if (!QTest::qWaitFor([&] { return done; }, kTimeout)) out.error = QStringLiteral("timed out");
            std::sort(out.files.begin(), out.files.end(), [](auto& a, auto& b) { return a.order < b.order; });
            return out;
        };
        auto describe = [](const QList<plumacode::FileMatches>& files) {
            QStringList out;
            for (const plumacode::FileMatches& f : files)
                for (const plumacode::LineMatch& m : f.matches)
                    out.append(QStringLiteral("%1 %2:%3 %4+%5 [%6] %7+%8")
                                   .arg(f.order)
                                   .arg(f.path)
                                   .arg(m.line)
                                   .arg(m.column)
                                   .arg(m.bytes)
                                   .arg(m.text)
                                   .arg(m.start)
                                   .arg(m.length));
            return out;
        };

        QVERIFY(connected(QStringLiteral("server-search")));  // as the window does for its folder
        const QString remoteBase = plumacode::remote::join(QStringLiteral("server-search"), base);
        const struct {
            QString pattern;
            plumacode::SearchOptions options;
            QString where;
        } cases[] = {
            {QStringLiteral("value_\\d+"), {true, true, false}, {}},
            {QStringLiteral("value_"), {}, {}},
            {QStringLiteral("return"), {false, false, true}, {}},
            {QStringLiteral("value_"), {}, QStringLiteral("*.cpp")},
            {QStringLiteral("value_"), {}, QStringLiteral("-sub/")},
            {QStringLiteral("café|ñ"), {true, false, false}, {}},
        };
        for (const auto& c : cases) {
            const Outcome local = search(base, c.pattern, c.options, c.where);
            const Outcome remote = search(remoteBase, c.pattern, c.options, c.where);
            QVERIFY2(remote.error.isEmpty(), qPrintable(remote.error));
            QVERIFY2(!local.files.isEmpty(), qPrintable(c.pattern));
            QCOMPARE(describe(remote.files), describe(local.files));
            QCOMPARE(remote.searched, local.searched);
            QVERIFY(remote.complete && local.complete);
        }
        // The long lines are cut, at both ends when the line goes on.
        const QStringList all = describe(search(remoteBase, QStringLiteral("value_[56]"), {true, false, false}).files);
        QCOMPARE(all.size(), 2);
        QVERIFY2(all[0].contains(QStringLiteral("[…x")) && all[0].contains(QStringLiteral("y…]")), qPrintable(all[0]));
        QVERIFY2(!all[1].contains(QStringLiteral("[…")) && all[1].contains(QStringLiteral("w…]")), qPrintable(all[1]));

        // At the limit, as many matches as here, and not complete.
        const Outcome limited = search(remoteBase, QStringLiteral("value_"), {}, {}, 2);
        int matches = 0;
        for (const plumacode::FileMatches& f : limited.files) matches += int(f.matches.size());
        QCOMPARE(matches, 2);
        QVERIFY(!limited.complete);

        // An invalid expression is refused before asking the server; a server not connected
        // says so.
        plumacode::FindInFiles finder;
        plumacode::FindInFilesRequest invalid;
        invalid.root = remoteBase;
        invalid.pattern = QStringLiteral("(");
        invalid.options.regex = true;
        QString error;
        QVERIFY(!finder.start(invalid, &error));
        QVERIFY(!error.isEmpty());
        const Outcome unreachable =
            search(plumacode::remote::join(QStringLiteral("unknown-search"), base), QStringLiteral("value"), {});
        QVERIFY2(unreachable.error.contains(QLatin1String("unknown-search")), qPrintable(unreachable.error));

        // Cancelling stops it on the server: nothing more comes.
        plumacode::FindInFiles cancelled;
        int after = 0;
        plumacode::FindInFilesRequest request;
        request.root = remoteBase;
        request.filter = filter;
        request.pattern = QStringLiteral("value");
        QVERIFY(cancelled.start(request));
        cancelled.cancel();
        connect(&cancelled, &plumacode::FindInFiles::found, this, [&] { ++after; });
        QTest::qWait(300);
        QCOMPARE(after, 0);
        QVERIFY(!cancelled.isRunning());
    }

    // R-17, R-NF-6: a server's index shows its first files before the listing ends, then
    // keeps the old list on a new listing until that one is complete.
    void indexArrivesInBatches() {
        const QString base = root_ + QStringLiteral("/many");
        for (int d = 0; d < 20; ++d)
            for (int f = 0; f < 500; ++f)
                QVERIFY(writeFile(base + QStringLiteral("/dir%1/file%2.txt").arg(d).arg(f), "x"));
        QVERIFY(connected(QStringLiteral("server-index")));

        plumacode::FileIndexer indexer;
        QList<qsizetype> seen;
        connect(&indexer, &plumacode::FileIndexer::filesChanged, this, [&] { seen.append(indexer.files().size()); });
        QSignalSpy listed(&indexer, &plumacode::FileIndexer::listed);
        indexer.setRoot(plumacode::remote::join(QStringLiteral("server-index"), base));
        QVERIFY(listed.wait(kTimeout));
        QCOMPARE(indexer.files().size(), 10000);
        QVERIFY2(seen.size() >= 2 && seen.first() < 10000, qPrintable(QStringLiteral("%1 announcements").arg(seen.size())));
        QCOMPARE(seen.last(), 10000);
        QCOMPARE(indexer.files(), plumacode::listFiles(base, indexer.filter()));

        // Listing again: no partial lists meanwhile.
        seen.clear();
        QVERIFY(QFile::remove(base + QStringLiteral("/dir0/file0.txt")));
        indexer.refresh();
        QVERIFY(listed.wait(kTimeout));
        QCOMPARE(seen, (QList<qsizetype>{9999}));

        // Reconnecting lists the folder again (files may have changed meanwhile).
        Connection* c = Connection::to(QStringLiteral("server-index"));
        QVERIFY(writeFile(base + QStringLiteral("/dir0/file0.txt"), "x"));
        c->close();
        c->open();
        QVERIFY(listed.wait(kTimeout));
        QCOMPARE(indexer.files().size(), 10000);
    }

    // Against a real ssh server, when asked (the CI's end-to-end test, or by hand):
    //   PLUMACODE_TEST_SSH          destination (user@host:port)
    //   PLUMACODE_TEST_AGENTS       folder with the agents for the server's system
    //   PLUMACODE_TEST_SSH_OPTIONS  extra ssh arguments, separated by spaces (-i key, -o …)
    //   PLUMACODE_TEST_SSH_PASSWORD answer to a password question, if one comes
    //   PLUMACODE_TEST_BIG_FOLDER   a folder in the home folder to index, if any
    void realServer() {
        const QString destination = qEnvironmentVariable("PLUMACODE_TEST_SSH");
        if (destination.isEmpty()) QSKIP("PLUMACODE_TEST_SSH is not set");
        const Connection::Options saved = Connection::options();
        Connection::Options options;
        options.ssh = QStringLiteral("ssh");
        options.sshOptions = qEnvironmentVariable("PLUMACODE_TEST_SSH_OPTIONS").split(u' ', Qt::SkipEmptyParts);
        options.agentsDir = qEnvironmentVariable("PLUMACODE_TEST_AGENTS");
        options.agentDir = QStringLiteral("~/.cache/plumacode-test/agent");
        options.connectTimeoutMs = kTimeout;
        Connection::setOptions(options);
        answer_ = qEnvironmentVariable("PLUMACODE_TEST_SSH_PASSWORD");
        questions_ = 0;
        auto restore = qScopeGuard([saved] { Connection::setOptions(saved); });

        Connection* c = connected(destination);
        QVERIFY(c);
        qInfo() << "server:" << c->server().os << c->server().arch << "home" << c->server().home << "questions" << questions_;
        RemoteFileSystem* fs = RemoteFileSystem::of(destination);
        const QString home = plumacode::remote::join(destination, c->server().home);
        const QString file = home + QStringLiteral("/plumacode-test.txt");

        std::optional<FileResult> written;
        fs->writeFile(file, "hello from the test\n", std::nullopt, this, [&](FileInfo, FileResult r) { written = r; });
        QVERIFY(wait(written));
        QVERIFY2(written->ok(), qPrintable(written->message));
        std::optional<QByteArray> read;
        fs->readFile(file, this, {}, [&](QByteArray bytes, FileInfo, FileResult r) {
            QVERIFY(r.ok());
            read = bytes;
        });
        QVERIFY(wait(read));
        QCOMPARE(*read, QByteArray("hello from the test\n"));
        std::optional<QList<FileEntry>> entries;
        fs->listDirectory(home, this, [&](QList<FileEntry> e, const QString&) { entries = e; });
        QVERIFY(wait(entries));
        QVERIFY(entries->contains(FileEntry{QStringLiteral("plumacode-test.txt"), false}));

        // R-18, R-NF-7: Find in Files, run by the agent (only that file, through Where: the
        // home folder may hold many more).
        {
            plumacode::FindInFiles finder;
            plumacode::FindInFilesRequest request;
            request.root = home;
            request.filter = plumacode::FolderFilter::defaults();
            request.pattern = QStringLiteral("from the");
            request.where = QStringLiteral("plumacode-test.txt");
            QList<plumacode::FileMatches> found;
            qint64 firstMs = -1;
            bool done = false;
            QElapsedTimer timer;
            connect(&finder, &plumacode::FindInFiles::found, this, [&](const QList<plumacode::FileMatches>& files) {
                if (firstMs < 0) firstMs = timer.elapsed();
                found.append(files);
            });
            connect(&finder, &plumacode::FindInFiles::finished, this, [&] { done = true; });
            connect(&finder, &plumacode::FindInFiles::failed, this, [&](const QString& error) {
                qWarning() << error;
                done = true;
            });
            timer.start();
            QVERIFY(finder.start(request));
            QVERIFY(QTest::qWaitFor([&] { return done; }, 3 * kTimeout));
            qInfo() << "find in files: first results" << firstMs << "ms, all" << timer.elapsed() << "ms";
            QCOMPARE(found.size(), 1);
            QCOMPARE(found[0].path, QStringLiteral("plumacode-test.txt"));
            QCOMPARE(found[0].matches.size(), 1);
            QCOMPARE(found[0].matches[0].text, QStringLiteral("hello from the test"));
        }

        // R-17, R-NF-6: Goto Anything's index of a big folder, if the server has one
        // ($PLUMACODE_TEST_BIG_FOLDER, relative to the home folder: the CI's has 50 000 files).
        if (const QString big = qEnvironmentVariable("PLUMACODE_TEST_BIG_FOLDER"); !big.isEmpty()) {
            plumacode::FileIndexer indexer;
            qint64 firstMs = -1;
            QElapsedTimer timer;
            connect(&indexer, &plumacode::FileIndexer::filesChanged, this, [&] {
                if (firstMs < 0 && !indexer.files().isEmpty()) firstMs = timer.elapsed();
            });
            QSignalSpy listed(&indexer, &plumacode::FileIndexer::listed);
            timer.start();
            indexer.setRoot(home + u'/' + big);
            QVERIFY(listed.wait(3 * kTimeout));
            qInfo() << "index:" << indexer.files().size() << "files, first" << firstMs << "ms, all" << timer.elapsed() << "ms";
            QVERIFY(!indexer.files().isEmpty());
            QVERIFY2(firstMs >= 0 && firstMs < 1000 * benchFactor(), "R-NF-6: the first files in less than a second");
        }

        // Watching, then a drop and the reconnection.
        plumacode::FileWatcher* watcher = fs->createWatcher(this);
        QSignalSpy changes(watcher, &plumacode::FileWatcher::fileChanged);
        watcher->setFiles({file});
        std::optional<bool> ready;
        fs->stat(home, this, [&](FileInfo, FileResult) { ready = true; });
        QVERIFY(wait(ready));
        written.reset();
        fs->writeFile(file, "changed\n", std::nullopt, this, [&](FileInfo, FileResult r) { written = r; });
        QVERIFY(wait(written));
        QTRY_VERIFY_WITH_TIMEOUT(!changes.isEmpty(), kTimeout);
        c->dropForTesting();
        QTRY_VERIFY_WITH_TIMEOUT(c->reconnecting(), kTimeout);
        QTRY_VERIFY_WITH_TIMEOUT(c->state() == Connection::State::Connected, 3 * kTimeout);
        delete watcher;
        std::optional<FileResult> removed;
        fs->writeFile(file, "", std::nullopt, this, [&](FileInfo, FileResult r) { removed = r; });
        QVERIFY(wait(removed));
        c->close();
    }

    void cleanupTestCase() {
        for (Connection* c : Connection::all()) c->close();
    }
};

int main(int argc, char** argv) {
    // The fake ssh runs this program as SSH_ASKPASS.
    if (const std::optional<int> askpass = plumacode::remote::askpassMain(argc, argv)) return *askpass;
    QCoreApplication app(argc, argv);
    TestRemote test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_remote.moc"

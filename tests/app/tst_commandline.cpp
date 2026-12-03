// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// MAC-05: the plumacode command. Its arguments, the requests it sends to the PlumaCode that is
// running, waiting for the files to be closed (-w), one instance at a time, and installing the
// command in a folder of the PATH.

#include <QDir>
#include <QFile>
#include <QLocalSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>

#include <atomic>

#include "app/CommandLine.h"
#include "app/FileOpenHandler.h"
#include "app/SingleInstance.h"
#include "app/WindowManager.h"
#include "ui/DocumentTab.h"
#include "ui/MainWindow.h"

namespace {

bool writeFile(const QString& path, const QByteArray& bytes = "x\n") {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
}

// The client blocks, so it runs on a thread while the server answers on this one.
class Client : public QThread {
public:
    Client(OpenRequest request, QString name) : request_(std::move(request)), name_(std::move(name)) {}
    std::atomic<int> result{-1};

protected:
    void run() override { result = int(instance::send(request_, name_)); }

private:
    OpenRequest request_;
    QString name_;
};

}  // namespace

class TestCommandLine : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(dir_.isValid());
        // Short: Unix socket paths are limited to ~100 bytes.
        name_ = QStringLiteral("pc-test-%1").arg(QCoreApplication::applicationPid());
    }

    void arguments() {
        const QString cwd = dir_.path();
        const QString absolute = QDir::rootPath() + QStringLiteral("abs/c.cpp");  // "C:/abs/c.cpp" on Windows
        cli::Options o = cli::parse({QStringLiteral("a.txt"), QStringLiteral("."), QStringLiteral("../b.md"), absolute},
                                    cwd);
        QVERIFY(o.error.isEmpty());
        QCOMPARE(o.request.paths, QStringList({QDir(cwd).filePath(QStringLiteral("a.txt")), QDir::cleanPath(cwd),
                                                QDir::cleanPath(cwd + QStringLiteral("/../b.md")),
                                                absolute}));
        QVERIFY(!o.request.wait && !o.request.newWindow);
        o = cli::parse({QStringLiteral("-w"), QStringLiteral("--new-window"), QStringLiteral("x")}, cwd);
        QVERIFY(o.request.wait && o.request.newWindow);
        QCOMPARE(o.request.paths.size(), 1);
        QVERIFY(cli::parse({QStringLiteral("--help")}, cwd).help);
        QVERIFY(cli::parse({QStringLiteral("-v")}, cwd).version);
        // After "--", names that start with "-" are files.
        o = cli::parse({QStringLiteral("--"), QStringLiteral("-w")}, cwd);
        QVERIFY(!o.request.wait);
        QCOMPARE(o.request.paths, QStringList({QDir(cwd).filePath(QStringLiteral("-w"))}));
        QVERIFY(cli::parse({QStringLiteral("--frobnicate")}, cwd).error.contains(QStringLiteral("--frobnicate")));
        // R-22: a folder or file on a server, kept as it is (cleaned).
        o = cli::parse({QStringLiteral("ssh://me@dev:2222/home/me/./project/")}, cwd);
        QCOMPARE(o.request.paths, QStringList{QStringLiteral("ssh://me@dev:2222/home/me/project")});
        // R-30: in a WSL distribution, as the plumacode command there gives them, or Windows' share.
        o = cli::parse({QStringLiteral("wsl://Ubuntu/home/me/./project"), QStringLiteral("//wsl.localhost/Ubuntu/home/me/a.txt")}, cwd);
        QCOMPARE(o.request.paths, (QStringList{QStringLiteral("wsl://Ubuntu/home/me/project"), QStringLiteral("wsl://Ubuntu/home/me/a.txt")}));
        QVERIFY(cli::usage().contains(QStringLiteral("--wait")));
    }

    void requests() {
        OpenRequest r;
        r.paths = {QStringLiteral("/a/b.txt"), QStringLiteral("/c d/é.md"), QStringLiteral("ssh://dev/home/x.cpp")};
        r.wait = true;
        const std::optional<OpenRequest> back = OpenRequest::fromLine(r.toLine());
        QVERIFY(back);
        QCOMPARE(back->paths, r.paths);
        QVERIFY(back->wait);
        QVERIFY(!back->newWindow);
        QVERIFY(r.toLine().endsWith('\n'));
        QVERIFY(r.toLine().count('\n') == 1);
        // Not valid.
        QVERIFY(!OpenRequest::fromLine("nope\n"));
        QVERIFY(!OpenRequest::fromLine(R"({"version":2,"paths":[]})"));
        QVERIFY(!OpenRequest::fromLine(R"({"version":1,"paths":["relative.txt"]})"));
        QVERIFY(!OpenRequest::fromLine(QByteArray(OpenRequest::maxLineBytes + 1, ' ')));
        QVERIFY(OpenRequest::fromLine(R"({"version":1})"));  // nothing to open: brings it to the front
    }

    void oneInstanceAtATime() {
        QCOMPARE(instance::send(OpenRequest(), name_, 100), instance::Result::NotRunning);
        int handled = 0;
        auto first = std::make_unique<InstanceServer>([&handled](const OpenRequest&) {
            ++handled;
            return QList<QPointer<QObject>>();
        });
        QVERIFY(first->listen(name_));
        // Another one cannot listen while the first does.
        InstanceServer second([](const OpenRequest&) { return QList<QPointer<QObject>>(); });
        QVERIFY(!second.listen(name_));
        Client client(OpenRequest(), name_);
        client.start();
        QTRY_VERIFY(client.isFinished());
        QCOMPARE(client.result.load(), int(instance::Result::Opened));
        QCOMPARE(handled, 1);
        // The first one quits: the second one can take over.
        first.reset();
        QVERIFY(second.listen(name_));
    }

    void invalidRequestsAreRefused() {
        int handled = 0;
        InstanceServer server([&handled](const OpenRequest&) {
            ++handled;
            return QList<QPointer<QObject>>();
        });
        QVERIFY(server.listen(name_));
        QLocalSocket socket;
        socket.connectToServer(name_);
        QVERIFY(socket.waitForConnected(1000));
        socket.write(R"({"version":1,"paths":["relative"]})" "\n");
        QTRY_VERIFY(socket.canReadLine());
        QCOMPARE(socket.readLine(), QByteArray(R"({"event":"error"})" "\n"));
        QCOMPARE(handled, 0);
    }

    // `plumacode -w file`: the command returns when the file's tab is closed.
    void waitsUntilClosed() {
        WindowManager manager;
        FileOpenHandler handler;
        handler.setManager(&manager);
        MainWindow* window = manager.newWindow();
        InstanceServer server([&handler](const OpenRequest& r) { return handler.openRequest(r); });
        QVERIFY(server.listen(name_));
        const QString file = dir_.filePath(QStringLiteral("COMMIT_EDITMSG"));
        QVERIFY(writeFile(file, "message\n"));
        OpenRequest request;
        request.paths = {file};
        request.wait = true;
        Client client(request, name_);
        client.start();
        QTRY_COMPARE(window->currentDocument()->path(), file);
        QTest::qWait(100);
        QVERIFY(!client.isFinished());
        QVERIFY(window->closeTab(window->currentDocument()));
        QTRY_VERIFY(client.isFinished());
        QCOMPARE(client.result.load(), int(instance::Result::Opened));

        // Nothing to wait for (a folder): it returns at once.
        request.paths = {dir_.path()};
        Client folder(request, name_);
        folder.start();
        QTRY_VERIFY(folder.isFinished());
        QCOMPARE(folder.result.load(), int(instance::Result::Opened));
        QCOMPARE(QDir(window->folder()), QDir(dir_.path()));

        // A new file and a new window.
        request.paths = {dir_.filePath(QStringLiteral("new.md"))};
        request.wait = false;
        request.newWindow = true;
        Client fresh(request, name_);
        fresh.start();
        QTRY_VERIFY(fresh.isFinished());
        QCOMPARE(manager.windows().size(), 2);
        QCOMPARE(manager.activeWindow()->currentDocument()->path(), request.paths[0]);
        QVERIFY(!QFileInfo::exists(request.paths[0]));  // saved there when the user saves
        for (MainWindow* w : manager.windows()) w->setClosingForQuit();
    }

    void installTheCommand() {
#ifdef Q_OS_WIN
        QSKIP("The command is installed on macOS (QFile::link makes .lnk shortcuts on Windows).");
#endif
        const QString script = dir_.filePath(QStringLiteral("app/bin/plumacode"));
        QVERIFY(writeFile(script, "#!/bin/sh\n"));
        const QString link = dir_.filePath(QStringLiteral("usr/local/bin/plumacode"));
        QString error;
        QCOMPARE(cli::install(script, link, &error), cli::Install::Installed);
        QCOMPARE(QFileInfo(link).symLinkTarget(), QFileInfo(script).absoluteFilePath());
        QCOMPARE(cli::install(script, link, &error), cli::Install::Installed);  // again: nothing to do
        // A link to another copy of PlumaCode is replaced.
        const QString other = dir_.filePath(QStringLiteral("old/bin/plumacode"));
        QVERIFY(writeFile(other, "#!/bin/sh\n"));
        QVERIFY(QFile::remove(link));
        QVERIFY(QFile::link(other, link));
        QCOMPARE(cli::install(script, link, &error), cli::Install::Installed);
        QCOMPARE(QFileInfo(link).symLinkTarget(), QFileInfo(script).absoluteFilePath());
        // A file that is not a link is left alone.
        QVERIFY(QFile::remove(link));
        QVERIFY(writeFile(link, "someone else's\n"));
        QCOMPARE(cli::install(script, link, &error), cli::Install::Failed);
        QVERIFY(error.contains(QStringLiteral("not a link")));
        // A folder that cannot be written needs an administrator.
        const QString locked = dir_.filePath(QStringLiteral("locked"));
        QVERIFY(QDir().mkpath(locked));
        QFile::setPermissions(locked, QFileDevice::ReadOwner | QFileDevice::ExeOwner);
        if (!QFileInfo(locked).isWritable())
            QCOMPARE(cli::install(script, locked + QStringLiteral("/plumacode"), &error), cli::Install::NeedsAdmin);
        QFile::setPermissions(locked, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        // Tests are not in an app bundle.
        QVERIFY(cli::scriptPath().isEmpty());
    }

private:
    QTemporaryDir dir_;
    QString name_;
};

QTEST_MAIN(TestCommandLine)
#include "tst_commandline.moc"

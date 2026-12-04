// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// R-30: a folder in a real WSL distribution, through wsl.exe and the real agent. Runs where
// PLUMACODE_TEST_WSL is set (the WSL workflow, on Windows), with the agents built for Linux in
// PLUMACODE_TEST_AGENTS; skipped elsewhere (tst_remote covers the rest with a fake wsl.exe).

#include <QTest>

#include <optional>

#include "fs/FileSystem.h"
#include "remote/Connection.h"
#include "remote/RemoteFileSystem.h"
#include "remote/RemotePath.h"
#include "remote/Wsl.h"

using plumacode::FileEntry;
using plumacode::FileInfo;
using plumacode::FileResult;
using plumacode::remote::Connection;
using plumacode::remote::RemoteFileSystem;

namespace {

constexpr int kTimeout = 120000;  // the first start of a distribution is slow

template <typename T>
bool wait(const std::optional<T>& done) {
    return QTest::qWaitFor([&] { return done.has_value(); }, kTimeout);
}

}  // namespace

class TestWsl : public QObject {
    Q_OBJECT

private slots:
    void realDistribution() {
        if (qEnvironmentVariableIsEmpty("PLUMACODE_TEST_WSL")) QSKIP("PLUMACODE_TEST_WSL is not set");
        QVERIFY(plumacode::remote::wsl::available());
        const QStringList names = plumacode::remote::wsl::distributions();
        qInfo() << "distributions:" << names;
        QVERIFY(!names.isEmpty());
        const QString destination = plumacode::remote::kWslPrefix.toString() + names.first();

        Connection::Options options;
        options.agentsDir = qEnvironmentVariable("PLUMACODE_TEST_AGENTS");
        options.connectTimeoutMs = kTimeout;
        Connection::setOptions(options);
        Connection* c = Connection::to(destination);
        c->open();
        QVERIFY2(QTest::qWaitFor([c] { return c->state() != Connection::State::Connecting; }, kTimeout), "still connecting");
        QVERIFY2(c->state() == Connection::State::Connected, qPrintable(c->error()));
        qInfo() << "server:" << c->server().os << c->server().arch << "home" << c->server().home;
        QCOMPARE(c->server().os, QStringLiteral("Linux"));
        QVERIFY(!c->server().home.isEmpty());

        RemoteFileSystem* fs = RemoteFileSystem::of(destination);
        const QString home = plumacode::remote::join(destination, c->server().home);
        QVERIFY(home.startsWith(QStringLiteral("wsl://") + names.first() + u'/'));
        const QString file = home + QStringLiteral("/plumacode-wsl-test.txt");
        std::optional<FileResult> written;
        fs->writeFile(file, "hello from Windows\n", std::nullopt, this, [&](FileInfo, FileResult r) { written = r; });
        QVERIFY(wait(written));
        QVERIFY2(written->ok(), qPrintable(written->message));

        std::optional<QByteArray> read;
        fs->readFile(file, this, {}, [&](QByteArray bytes, FileInfo, FileResult r) {
            QVERIFY2(r.ok(), qPrintable(r.message));
            read = bytes;
        });
        QVERIFY(wait(read));
        QCOMPARE(*read, QByteArray("hello from Windows\n"));

        std::optional<QString> listError;
        QStringList listed;
        fs->listDirectory(home, this, [&](QList<FileEntry> entries, const QString& error) {
            for (const FileEntry& e : entries) listed << e.name;
            listError = error;
        });
        QVERIFY(wait(listError));
        QVERIFY2(listError->isEmpty(), qPrintable(*listError));
        QVERIFY(listed.contains(QStringLiteral("plumacode-wsl-test.txt")));

        c->close();
    }
};

QTEST_GUILESS_MAIN(TestWsl)
#include "tst_wsl.moc"

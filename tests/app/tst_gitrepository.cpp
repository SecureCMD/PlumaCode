// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD
//
// GT-02..GT-04, GT-07: a repository read with the system's git (status, branches, remote
// branches, tags, stashes), switching branches with and without changes in the way, a remote
// branch checked out as a local one, and a file's changes.

#include <QSignalSpy>
#include <QTest>

#include "GitTestRepo.h"
#include "git/GitRepository.h"
#include "git/GitRunner.h"

using namespace plumacode;

class TestGitRepository : public QObject {
    Q_OBJECT

    GitRepository* open(const QString& folder) {
        GitRepository* found = nullptr;
        QString error;
        bool done = false;
        GitRepository::find(folder, {}, this, [&](GitRepository* r, const QString& e) {
            found = r;
            error = e;
            done = true;
        });
        [&] { QTRY_VERIFY_WITH_TIMEOUT(done, 10000); }();
        if (found) [&] { QTRY_VERIFY_WITH_TIMEOUT(found->loaded(), 10000); }();
        return found;
    }

    // Waits until the repository has been read again after a change of ours.
    void settle(GitRepository* repo) {
        QSignalSpy spy(repo, &GitRepository::changed);
        repo->refreshNow();
        QTRY_VERIFY_WITH_TIMEOUT(!spy.isEmpty(), 10000);
    }

    GitRepository::Outcome run(std::function<void(GitRepository::OutcomeDone)> action) {
        GitRepository::Outcome outcome;
        bool done = false;
        action([&](const GitRepository::Outcome& o) {
            outcome = o;
            done = true;
        });
        [&] { QTRY_VERIFY_WITH_TIMEOUT(done, 20000); }();
        return outcome;
    }

private slots:
    void initTestCase() {
        if (!GitTestRepo::available()) QSKIP("git is not installed");
    }
    void cleanup() { GitRepository::forgetAllForTesting(); }

    void notARepository() {
        QTemporaryDir dir;
        bool done = false;
        GitRepository* found = reinterpret_cast<GitRepository*>(1);
        QString error;
        GitRepository::find(dir.path(), {}, this, [&](GitRepository* r, const QString& e) {
            found = r;
            error = e;
            done = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(done, 10000);
        QVERIFY(!found);
        QVERIFY(!error.isEmpty());
        // git that is not there.
        done = false;
        GitRepository::find(dir.path(), dir.filePath(QStringLiteral("no-git")), this, [&](GitRepository* r, const QString& e) {
            found = r;
            error = e;
            done = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(done, 10000);
        QVERIFY(!found);
        QVERIFY(error.contains(QStringLiteral("installed")));
    }

    void readsTheRepository() {
        GitTestRepo t;
        t.commit(QStringLiteral("a.txt"), "one\ntwo\nthree\n", QStringLiteral("First"));
        t.git({"branch", "feature/tabs"});
        t.git({"tag", "-a", "v1.0", "-m", "Release"});
        t.addRemote({QStringLiteral("main")});
        t.commit(QStringLiteral("b.txt"), "b\n", QStringLiteral("Second"));  // one ahead of origin
        t.write(QStringLiteral("a.txt"), "one\nTWO\nthree\n");
        t.write(QStringLiteral("sub/new file.txt"), "new\n");
        t.write(QStringLiteral("stashed.txt"), "s\n");
        t.git({"stash", "push", "-u", "-m", "kept", "--", "stashed.txt"});

        // Found from a folder inside it, and the same object from the root.
        QDir().mkpath(t.file(QStringLiteral("sub")));
        GitRepository* repo = open(t.file(QStringLiteral("sub")));
        QVERIFY(repo);
        QCOMPARE(repo, open(t.path()));
        QCOMPARE(QFileInfo(repo->root()).canonicalFilePath(), QFileInfo(t.path()).canonicalFilePath());
        QCOMPARE(repo->name(), QStringLiteral("work"));

        QCOMPARE(repo->branch(), QStringLiteral("main"));
        QCOMPARE(repo->status().upstream, QStringLiteral("origin/main"));
        QCOMPARE(repo->status().ahead, 1);
        QCOMPARE(repo->status().files.size(), 2);
        QCOMPARE(repo->status().files[0].path, QStringLiteral("a.txt"));
        QCOMPARE(repo->status().files[1].path, QStringLiteral("sub/new file.txt"));
        QVERIFY(repo->status().files[1].untracked);

        QStringList names;
        for (const gitparse::Ref& r : repo->refs()) names << r.name;
        QCOMPARE(names, (QStringList{"feature/tabs", "main", "origin/main", "v1.0"}));
        QCOMPARE(repo->stashes().size(), 1);
        QVERIFY(repo->stashes()[0].message.contains(QStringLiteral("kept")));

        // A change from outside (the terminal) is seen without asking.
        QSignalSpy spy(repo, &GitRepository::changed);
        t.git({"branch", "feature/more"});
        QTRY_VERIFY_WITH_TIMEOUT(!spy.isEmpty(), 10000);
        names.clear();
        for (const gitparse::Ref& r : repo->refs()) names << r.name;
        QVERIFY(names.contains(QStringLiteral("feature/more")));
    }

    void switchesBranches() {
        GitTestRepo t;
        t.commit(QStringLiteral("a.txt"), "main\n", QStringLiteral("First"));
        t.git({"switch", "-q", "-c", "develop"});
        t.commit(QStringLiteral("a.txt"), "develop\n", QStringLiteral("On develop"));
        t.git({"switch", "-q", "main"});
        GitRepository* repo = open(t.path());
        QVERIFY(repo);

        auto outcome = run([&](auto done) { repo->switchBranch(QStringLiteral("develop"), false, done); });
        QVERIFY2(outcome.ok, qPrintable(outcome.message));
        settle(repo);
        QCOMPARE(repo->branch(), QStringLiteral("develop"));
        QCOMPARE(t.read(QStringLiteral("a.txt")), QByteArray("develop\n"));

        // A change in the way: refused without a stash, nothing changes.
        t.write(QStringLiteral("a.txt"), "mine\n");
        outcome = run([&](auto done) { repo->switchBranch(QStringLiteral("main"), false, done); });
        QVERIFY(!outcome.ok);
        QVERIFY(outcome.blockedByChanges);
        settle(repo);
        QCOMPARE(repo->branch(), QStringLiteral("develop"));
        QCOMPARE(t.read(QStringLiteral("a.txt")), QByteArray("mine\n"));

        // With a stash: it moves, and the change comes along (here it conflicts: kept in the
        // stash, said so).
        outcome = run([&](auto done) { repo->switchBranch(QStringLiteral("main"), true, done); });
        QVERIFY(outcome.ok);
        QVERIFY(!outcome.message.isEmpty());
        settle(repo);
        QCOMPARE(repo->branch(), QStringLiteral("main"));
        QCOMPARE(repo->stashes().size(), 1);
        QVERIFY(std::any_of(repo->status().files.begin(), repo->status().files.end(),
                            [](const gitparse::FileChange& f) { return f.conflicted; }));
    }

    void stashWhenBlocked() {
        GitTestRepo t;
        t.commit(QStringLiteral("a.txt"), "1\n2\n3\n4\n5\n6\n7\n8\n", QStringLiteral("First"));
        t.git({"switch", "-q", "-c", "develop"});
        t.commit(QStringLiteral("a.txt"), "1 develop\n2\n3\n4\n5\n6\n7\n8\n", QStringLiteral("On develop"));
        t.git({"switch", "-q", "main"});
        GitRepository* repo = open(t.path());
        QVERIFY(repo);
        // a.txt changed at its end; develop changed its start: git refuses to switch, but the
        // change applies on develop.
        t.write(QStringLiteral("a.txt"), "1\n2\n3\n4\n5\n6\n7\n8 mine\n");
        t.write(QStringLiteral("new.txt"), "untracked\n");
        auto outcome = run([&](auto done) { repo->switchBranch(QStringLiteral("develop"), false, done); });
        QVERIFY(outcome.blockedByChanges);
        outcome = run([&](auto done) { repo->switchBranch(QStringLiteral("develop"), true, done); });
        QVERIFY2(outcome.ok, qPrintable(outcome.message));
        QVERIFY2(outcome.message.isEmpty(), qPrintable(outcome.message));
        settle(repo);
        QCOMPARE(repo->branch(), QStringLiteral("develop"));
        QCOMPARE(t.read(QStringLiteral("a.txt")), QByteArray("1 develop\n2\n3\n4\n5\n6\n7\n8 mine\n"));
        QCOMPARE(t.read(QStringLiteral("new.txt")), QByteArray("untracked\n"));
        QCOMPARE(repo->stashes().size(), 0);
    }

    void remoteBranches() {
        GitTestRepo t;
        t.commit(QStringLiteral("a.txt"), "a\n", QStringLiteral("First"));
        t.git({"switch", "-q", "-c", "feature/remote"});
        t.commit(QStringLiteral("r.txt"), "r\n", QStringLiteral("Remote work"));
        t.addRemote({QStringLiteral("main"), QStringLiteral("feature/remote")});
        t.git({"switch", "-q", "main"});
        t.git({"branch", "-q", "-D", "feature/remote"});
        GitRepository* repo = open(t.path());
        QVERIFY(repo);
        QVERIFY(repo->localFor(QStringLiteral("origin/feature/remote")).isEmpty());
        QCOMPARE(repo->localFor(QStringLiteral("origin/main")), QStringLiteral("main"));

        auto outcome = run([&](auto done) { repo->checkoutRemote(QStringLiteral("origin/feature/remote"), false, done); });
        QVERIFY2(outcome.ok, qPrintable(outcome.message));
        settle(repo);
        QCOMPARE(repo->branch(), QStringLiteral("feature/remote"));
        QCOMPARE(repo->status().upstream, QStringLiteral("origin/feature/remote"));
        QVERIFY(QFile::exists(t.file(QStringLiteral("r.txt"))));
        // Again from main: the local one that follows it.
        t.git({"switch", "-q", "main"});
        settle(repo);
        QCOMPARE(repo->localFor(QStringLiteral("origin/feature/remote")), QStringLiteral("feature/remote"));
        outcome = run([&](auto done) { repo->checkoutRemote(QStringLiteral("origin/feature/remote"), false, done); });
        QVERIFY(outcome.ok);
        settle(repo);
        QCOMPARE(repo->branch(), QStringLiteral("feature/remote"));
    }

    void fileDiffs() {
        GitTestRepo t;
        t.commit(QStringLiteral("a.txt"), "one\ntwo\nthree\n", QStringLiteral("First"));
        t.commit(QStringLiteral("old name.txt"), "same\ncontent\nhere\n", QStringLiteral("Second"));
        t.write(QStringLiteral("a.txt"), "one\nTWO\nthree\n");
        t.git({"mv", "old name.txt", "new name.txt"});
        t.write(QStringLiteral("new.txt"), "fresh\n");
        GitRepository* repo = open(t.path());
        QVERIFY(repo);
        QCOMPARE(repo->status().files.size(), 3);

        auto diffOf = [&](const gitparse::FileChange& file, GitRepository::DiffOptions options = {}) {
            QList<gitparse::FileDiff> result;
            bool done = false;
            repo->diff(file, options, [&](const QList<gitparse::FileDiff>& d, bool, const QString& error) {
                QVERIFY2(error.isEmpty(), qPrintable(error));
                result = d;
                done = true;
            });
            [&] { QTRY_VERIFY_WITH_TIMEOUT(done, 10000); }();
            return result;
        };
        for (const gitparse::FileChange& f : repo->status().files) {
            const QList<gitparse::FileDiff> d = diffOf(f);
            QCOMPARE(d.size(), 1);
            if (f.path == u"a.txt") {
                QCOMPARE(d[0].hunks.size(), 1);
                QCOMPARE(d[0].hunks[0].lines.size(), 4);
                QCOMPARE(d[0].hunks[0].lines[1].text, QByteArray("two"));
                QCOMPARE(d[0].hunks[0].lines[2].text, QByteArray("TWO"));
                // No context.
                const QList<gitparse::FileDiff> tight = diffOf(f, {0, false});
                QCOMPARE(tight[0].hunks[0].lines.size(), 2);
            } else if (f.path == u"new name.txt") {
                QVERIFY(d[0].renamed);
                QCOMPARE(d[0].oldPath, QStringLiteral("old name.txt"));
            } else {
                QCOMPARE(f.path, QStringLiteral("new.txt"));
                QVERIFY(d[0].added());
                QCOMPARE(d[0].newPath, QStringLiteral("new.txt"));
                QCOMPARE(d[0].hunks[0].lines[0].text, QByteArray("fresh"));
            }
        }

        QByteArray head;
        bool found = false;
        bool done = false;
        repo->headVersion(QStringLiteral("a.txt"), [&](const QByteArray& b, bool f) {
            head = b;
            found = f;
            done = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(done, 10000);
        QVERIFY(found);
        QCOMPARE(head, QByteArray("one\ntwo\nthree\n"));
    }

    void firstCommitNotYetMade() {
        GitTestRepo t;
        t.write(QStringLiteral("a.txt"), "a\n");
        t.git({"add", "a.txt"});
        GitRepository* repo = open(t.path());
        QVERIFY(repo);
        QVERIFY(repo->status().oid.isEmpty());
        QCOMPARE(repo->status().files.size(), 1);
        bool done = false;
        repo->diff(repo->status().files[0], {}, [&](const QList<gitparse::FileDiff>& d, bool, const QString& error) {
            QVERIFY2(error.isEmpty(), qPrintable(error));
            QCOMPARE(d.size(), 1);
            QVERIFY(d[0].added());
            done = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(done, 10000);
    }
};

QTEST_MAIN(TestGitRepository)
#include "tst_gitrepository.moc"

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// GT-02..GT-04, GT-07: a repository read with the system's git (status, branches, remote
// branches, tags, stashes), switching branches with and without changes in the way, a remote
// branch checked out as a local one, and a file's changes.

#include <QApplication>
#include <QSignalSpy>
#include <QTest>

#include "GitTestRepo.h"
#include "git/GitRepository.h"
#include "git/GitRunner.h"
#include "remote/Connection.h"

using namespace plumacode;
using namespace Qt::StringLiterals;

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

    // Waits until the repository has been read again after a change of ours. Twice: a read
    // already running when it is called may have started before the change; the second one
    // starts after the first has ended.
    void settle(GitRepository* repo) {
        for (int i = 0; i < 2; ++i) {
            QSignalSpy spy(repo, &GitRepository::changed);
            repo->refreshNow();
            QTRY_VERIFY_WITH_TIMEOUT(!spy.isEmpty(), 10000);
        }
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

    // Runs a command that answers with GitRepository::Done; its error, empty when it went well.
    QString act(std::function<void(GitRepository::Done)> action) {
        QString error = QStringLiteral("(not done)");
        bool done = false;
        action([&](bool ok, const QString& e) {
            error = ok ? QString() : (e.isEmpty() ? QStringLiteral("(failed)") : e);
            done = true;
        });
        [&] { QTRY_VERIFY_WITH_TIMEOUT(done, 20000); }();
        return error;
    }

    GitRepository::FileChanges changesOf(GitRepository* repo, const QString& path) {
        settle(repo);
        GitRepository::FileChanges changes;
        bool done = false;
        for (const gitparse::FileChange& f : repo->status().files) {
            if (f.path != path) continue;
            repo->changes(f, {}, [&](const GitRepository::FileChanges& c) {
                changes = c;
                done = true;
            });
        }
        [&] { QTRY_VERIFY_WITH_TIMEOUT(done, 10000); }();
        return changes;
    }

    const gitparse::FileChange* fileIn(GitRepository* repo, const QString& path) {
        for (const gitparse::FileChange& f : repo->status().files)
            if (f.path == path) return &f;
        return nullptr;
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

    // QA-04: asked for the same folder by several at once (the folder, the line's blame, the
    // pull request's comments): git looks once, and all get the answer.
    void findsOnceForMany() {
#if defined(Q_OS_WIN)
        QSKIP("the logging git is a shell script");
#endif
        GitTestRepo t;
        t.commit(QStringLiteral("a.txt"), "one\n", QStringLiteral("First"));
        const QString git = t.loggingGit();
        QList<GitRepository*> found;
        for (int i = 0; i < 3; ++i) GitRepository::find(t.path(), git, this, [&](GitRepository* r, const QString&) { found << r; });
        // One that is gone before the answer is not called.
        auto* gone = new QObject;
        GitRepository::find(t.path(), git, gone, [&](GitRepository*, const QString&) { found << nullptr; });
        delete gone;
        QTRY_COMPARE_WITH_TIMEOUT(found.size(), 3, 10000);
        QTest::qWait(100);
        QCOMPARE(found.size(), 3);
        QVERIFY(found[0]);
        QCOMPARE(found[1], found[0]);
        QCOMPARE(found[2], found[0]);
        QCOMPARE(t.logged(QStringLiteral("rev-parse")), 1);
        // Asked again afterwards: it looks again.
        bool again = false;
        GitRepository::find(t.path(), git, this, [&](GitRepository* r, const QString&) { again = r == found[0]; });
        QTRY_VERIFY_WITH_TIMEOUT(again, 10000);
        QCOMPARE(t.logged(QStringLiteral("rev-parse")), 2);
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
    // GT-10: whole files in and out of the index, as Tower's check boxes.
    void stageAndUnstageFiles() {
        GitTestRepo t;
        t.commit(QStringLiteral("a.txt"), "a\n", QStringLiteral("first"));
        t.write(QStringLiteral("a.txt"), "a\nb\n");
        t.write(QStringLiteral("new file.txt"), "n\n");
        QFile::remove(t.file(QStringLiteral("a.txt")));
        t.write(QStringLiteral("a.txt"), "changed\n");
        GitRepository* repo = open(t.path());
        QVERIFY(repo);
        QCOMPARE(act([&](auto d) { repo->stage({QStringLiteral("a.txt"), QStringLiteral("new file.txt")}, d); }), QString());
        settle(repo);
        QCOMPARE(fileIn(repo, QStringLiteral("a.txt"))->staged, 'M');
        QVERIFY(!fileIn(repo, QStringLiteral("a.txt"))->hasUnstaged());
        QCOMPARE(fileIn(repo, QStringLiteral("new file.txt"))->staged, 'A');
        QCOMPARE(act([&](auto d) { repo->unstage({QStringLiteral("a.txt"), QStringLiteral("new file.txt")}, d); }), QString());
        settle(repo);
        QVERIFY(!fileIn(repo, QStringLiteral("a.txt"))->hasStaged());
        QVERIFY(fileIn(repo, QStringLiteral("new file.txt"))->untracked);
        // A deleted file is staged as deleted.
        QVERIFY(QFile::remove(t.file(QStringLiteral("a.txt"))));
        QCOMPARE(act([&](auto d) { repo->stage({QStringLiteral("a.txt")}, d); }), QString());
        settle(repo);
        QCOMPARE(fileIn(repo, QStringLiteral("a.txt"))->staged, 'D');
    }

    // A staged rename, unstaged with both its names: both back as they were.
    void unstageRename() {
        GitTestRepo t;
        t.commit(QStringLiteral("old.txt"), "same\n", QStringLiteral("first"));
        t.git({"mv", "old.txt", "new.txt"});
        GitRepository* repo = open(t.path());
        QVERIFY(repo);
        QCOMPARE(repo->status().files.size(), 1);
        QCOMPARE(repo->status().files[0].originalPath, QStringLiteral("old.txt"));
        QCOMPARE(act([&](auto d) { repo->unstage({QStringLiteral("new.txt"), QStringLiteral("old.txt")}, d); }), QString());
        settle(repo);
        QCOMPARE(t.git({"diff", "--cached", "--name-only"}), QByteArray());
    }

    void unstageBeforeFirstCommit() {
        GitTestRepo t;
        t.write(QStringLiteral("a.txt"), "a\n");
        t.git({"add", "a.txt"});
        GitRepository* repo = open(t.path());
        QVERIFY(repo);
        QCOMPARE(act([&](auto d) { repo->unstage({QStringLiteral("a.txt")}, d); }), QString());
        settle(repo);
        QVERIFY(fileIn(repo, QStringLiteral("a.txt"))->untracked);
    }

    // GT-11: some lines of a hunk staged, then unstaged; the staged and not staged diffs.
    void stageLines() {
        GitTestRepo t;
        t.commit(QStringLiteral("f.txt"), "one\ntwo\nthree\nfour\n", QStringLiteral("first"));
        t.write(QStringLiteral("f.txt"), "one\nTWO\nTHREE\nfour\n");
        GitRepository* repo = open(t.path());
        QVERIFY(repo);
        GitRepository::FileChanges c = changesOf(repo, QStringLiteral("f.txt"));
        QVERIFY2(c.error.isEmpty(), qPrintable(c.error));
        QVERIFY(c.staged.isEmpty());
        QCOMPARE(c.unstaged.size(), 1);
        // Lines: " one", "-two", "-three", "+TWO", "+THREE", " four": "two" becomes "TWO".
        const QByteArray patch = gitparse::buildPatch(c.unstaged[0], {{0, {1, 3}}}, false);
        QCOMPARE(act([&](auto d) { repo->applyPatch(patch, true, false, d); }), QString());
        QCOMPARE(t.git({"show", ":f.txt"}), "one\nthree\nTWO\nfour\n"_ba);
        QCOMPARE(t.read(QStringLiteral("f.txt")), "one\nTWO\nTHREE\nfour\n"_ba);  // the working copy as it was
        c = changesOf(repo, QStringLiteral("f.txt"));
        QCOMPARE(c.staged.size(), 1);
        QCOMPARE(c.unstaged.size(), 1);
        QVERIFY(fileIn(repo, QStringLiteral("f.txt"))->hasStaged());
        QVERIFY(fileIn(repo, QStringLiteral("f.txt"))->hasUnstaged());
        // The staged hunk unstaged: the index as in HEAD again.
        const QByteArray back = gitparse::buildPatch(c.staged[0], {{0, {}}}, true);
        QCOMPARE(act([&](auto d) { repo->applyPatch(back, true, true, d); }), QString());
        settle(repo);
        QVERIFY(!fileIn(repo, QStringLiteral("f.txt"))->hasStaged());
    }

    // GT-11: part of a file git does not follow yet.
    void stageLinesOfNewFile() {
        GitTestRepo t;
        t.commit(QStringLiteral("a.txt"), "a\n", QStringLiteral("first"));
        t.write(QStringLiteral("n.txt"), "1\n2\n3\n");
        GitRepository* repo = open(t.path());
        QVERIFY(repo);
        const GitRepository::FileChanges c = changesOf(repo, QStringLiteral("n.txt"));
        QCOMPARE(c.unstaged.size(), 1);
        QVERIFY(c.unstaged[0].added());
        QCOMPARE(act([&](auto d) { repo->applyPatch(gitparse::buildPatch(c.unstaged[0], {{0, {0, 2}}}, false), true, false, d); }),
                 QString());
        QCOMPARE(t.git({"show", ":n.txt"}), "1\n3\n"_ba);
    }

    // GT-12: lines, then whole files, thrown away.
    void discard() {
        GitTestRepo t;
        t.commit(QStringLiteral("f.txt"), "one\ntwo\n", QStringLiteral("first"));
        t.commit(QStringLiteral("g.txt"), "g\n", QStringLiteral("second"));
        t.write(QStringLiteral("f.txt"), "one\nTWO\nthree\n");
        GitRepository* repo = open(t.path());
        QVERIFY(repo);
        // Lines: " one", "-two", "+TWO", "+three": only "+three" thrown away.
        const GitRepository::FileChanges c = changesOf(repo, QStringLiteral("f.txt"));
        QCOMPARE(act([&](auto d) { repo->applyPatch(gitparse::buildPatch(c.unstaged[0], {{0, {3}}}, true), false, true, d); }),
                 QString());
        QCOMPARE(t.read(QStringLiteral("f.txt")), "one\nTWO\n"_ba);
        // Whole files: a changed one, a staged one, a new one and one new in the index.
        t.write(QStringLiteral("g.txt"), "G\n");
        t.git({"add", "g.txt"});
        t.write(QStringLiteral("loose.txt"), "x\n");
        t.write(QStringLiteral("added.txt"), "y\n");
        t.git({"add", "added.txt"});
        settle(repo);
        QCOMPARE(act([&](auto d) { repo->discard(repo->status().files, d); }), QString());
        settle(repo);
        QVERIFY2(repo->status().files.isEmpty(), qPrintable(QString::number(repo->status().files.size())));
        QCOMPARE(t.read(QStringLiteral("f.txt")), "one\ntwo\n"_ba);
        QCOMPARE(t.read(QStringLiteral("g.txt")), "g\n"_ba);
        QVERIFY(!QFile::exists(t.file(QStringLiteral("loose.txt"))));
        QVERIFY(!QFile::exists(t.file(QStringLiteral("added.txt"))));
    }

    // GT-13: a commit, a hook that stops one, and amending.
    void commitAndAmend() {
        GitTestRepo t;
        t.commit(QStringLiteral("a.txt"), "a\n", QStringLiteral("first"));
        t.write(QStringLiteral("a.txt"), "b\n");
        t.git({"add", "a.txt"});
        GitRepository* repo = open(t.path());
        QVERIFY(repo);
        QCOMPARE(act([&](auto d) { repo->commit(QStringLiteral("Change a\n\nThe body, ñ."), false, d); }), QString());
        QCOMPARE(t.git({"log", "-1", "--format=%B"}).trimmed(), "Change a\n\nThe body, ñ."_ba);
        settle(repo);
        QString last;
        bool done = false;
        repo->lastCommitMessage([&](const QString& m) {
            last = m;
            done = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(done, 10000);
        QCOMPARE(last, QStringLiteral("Change a\n\nThe body, ñ."));
        QCOMPARE(act([&](auto d) { repo->commit(QStringLiteral("Change a, amended"), true, d); }), QString());
        QCOMPARE(t.git({"rev-list", "--count", "HEAD"}).trimmed(), "2"_ba);
        QCOMPARE(t.git({"log", "-1", "--format=%s"}).trimmed(), "Change a, amended"_ba);
#ifndef Q_OS_WIN
        // A hook that says no: its words come back as the error.
        t.write(QStringLiteral(".git/hooks/pre-commit"), "#!/bin/sh\necho 'lint failed: x.cpp' >&2\nexit 1\n");
        QFile::setPermissions(t.file(QStringLiteral(".git/hooks/pre-commit")), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        t.write(QStringLiteral("a.txt"), "c\n");
        t.git({"add", "a.txt"});
        const QString error = act([&](auto d) { repo->commit(QStringLiteral("Blocked"), false, d); });
        QVERIFY2(error.contains(QStringLiteral("lint failed: x.cpp")), qPrintable(error));
#endif
        // GT-15: the commands that changed it, in the activity.
        QVERIFY(!repo->activity().isEmpty());
        QCOMPARE(repo->activity().last().arguments.first(), QStringLiteral("commit"));
    }

    // GT-14: what another person pushed comes with Fetch and Pull; ours goes with Push.
    void fetchPullPush() {
        GitTestRepo t;
        t.commit(QStringLiteral("a.txt"), "a\n", QStringLiteral("first"));
        const QString bare = t.addRemote({QStringLiteral("main")});
        const QString other = t.clone(bare, QStringLiteral("other"));
        QFile f(QDir(other).filePath(QStringLiteral("b.txt")));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("b\n");
        f.close();
        t.git({"add", "b.txt"}, other);
        t.git({"commit", "-q", "-m", "theirs"}, other);
        t.git({"push", "-q"}, other);

        GitRepository* repo = open(t.path());
        QVERIFY(repo);
        QCOMPARE(repo->remotes(), QStringList{QStringLiteral("origin")});
        QStringList progress;
        GitRepository::Outcome o = run([&](auto d) { repo->fetch(true, d, [&](const QString& p) { progress << p; }); });
        QVERIFY2(o.ok, qPrintable(o.message));
        settle(repo);
        QCOMPARE(repo->status().behind, 1);

        // A change of ours in the way of the pull: put away and back.
        t.write(QStringLiteral("b.txt"), "mine\n");
        o = run([&](auto d) { repo->pull(false, false, d); });
        QVERIFY(!o.ok);
        QVERIFY2(o.blockedByChanges, qPrintable(o.message));
        QFile::remove(t.file(QStringLiteral("b.txt")));
        t.write(QStringLiteral("a.txt"), "a, changed\n");
        o = run([&](auto d) { repo->pull(false, true, d); });
        QVERIFY2(o.ok, qPrintable(o.message));
        QCOMPARE(t.read(QStringLiteral("b.txt")), "b\n"_ba);
        QCOMPARE(t.read(QStringLiteral("a.txt")), "a, changed\n"_ba);
        settle(repo);
        QCOMPARE(repo->status().behind, 0);

        // Ours, pushed.
        t.git({"commit", "-q", "-am", "ours"});
        settle(repo);
        QCOMPARE(repo->status().ahead, 1);
        o = run([&](auto d) { repo->push(d); });
        QVERIFY2(o.ok, qPrintable(o.message));
        settle(repo);
        QCOMPARE(repo->status().ahead, 0);
        QCOMPARE(t.git({"log", "-1", "--format=%s", "main"}, bare).trimmed(), "ours"_ba);

        // Theirs again, and ours not pulled first: the push is turned down.
        t.git({"pull", "-q"}, other);
        f.setFileName(QDir(other).filePath(QStringLiteral("c.txt")));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("c\n");
        f.close();
        t.git({"add", "c.txt"}, other);
        t.git({"commit", "-q", "-m", "theirs again"}, other);
        t.git({"push", "-q"}, other);
        t.commit(QStringLiteral("d.txt"), "d\n", QStringLiteral("ours again"));
        o = run([&](auto d) { repo->push(d); });
        QVERIFY(!o.ok);
        QVERIFY2(o.rejected, qPrintable(o.message));
        // Pull with rebase: ours on top of theirs, then the push goes.
        o = run([&](auto d) { repo->pull(true, false, d); });
        QVERIFY2(o.ok, qPrintable(o.message));
        QCOMPARE(t.git({"log", "-2", "--format=%s"}).trimmed(), "ours again\ntheirs again"_ba);
        o = run([&](auto d) { repo->push(d); });
        QVERIFY2(o.ok, qPrintable(o.message));
    }

    // GT-14: a new branch is published on its first push, and follows it from then on.
    void pushPublishesBranch() {
        GitTestRepo t;
        t.commit(QStringLiteral("a.txt"), "a\n", QStringLiteral("first"));
        const QString bare = t.addRemote({QStringLiteral("main")});
        t.git({"switch", "-q", "-c", "feature/x"});
        t.commit(QStringLiteral("x.txt"), "x\n", QStringLiteral("x"));
        GitRepository* repo = open(t.path());
        QVERIFY(repo);
        QVERIFY(repo->status().upstream.isEmpty());
        GitRepository::Outcome o = run([&](auto d) { repo->pull(false, false, d); });
        QVERIFY(!o.ok);
        QVERIFY(o.message.contains(QStringLiteral("feature/x")));
        o = run([&](auto d) { repo->push(d); });
        QVERIFY2(o.ok, qPrintable(o.message));
        settle(repo);
        QCOMPARE(repo->status().upstream, QStringLiteral("origin/feature/x"));
        QCOMPARE(t.git({"log", "-1", "--format=%s", "feature/x"}, bare).trimmed(), "x"_ba);
    }

    // GT-14: git asks for a user name and a password through this program (as GIT_ASKPASS),
    // and the answers reach it. `git credential fill` asks as a fetch over HTTPS would, without
    // a server; the system's credential helpers are left out.
    void asksForCredentials() {
        GitTestRepo t;
        t.commit(QStringLiteral("a.txt"), "a\n", QStringLiteral("first"));
        GitRepository* repo = open(t.path());
        QVERIFY(repo);
        QList<remote::Connection::Question> questions;
        remote::setGitAskHandler([&](const remote::Connection::Question& q, const remote::Connection::Answer& answer) {
            questions << q;
            answer(q.visible ? QStringLiteral("ana") : QStringLiteral("s3cret"));
        });
        GitRunner::Result result;
        bool done = false;
        repo->runner()->remote({"-c", "credential.helper=", "credential", "fill"}, [&](const GitRunner::Result& r) {
            result = r;
            done = true;
        }, {}, true, "protocol=https\nhost=example.com\n\n");
        QTRY_VERIFY_WITH_TIMEOUT(done, 20000);
        remote::setGitAskHandler({});
        QVERIFY2(result.ok(), qPrintable(result.message()));
        QVERIFY2(result.out.contains("username=ana\n") && result.out.contains("password=s3cret\n"), result.out.constData());
        QCOMPARE(questions.size(), 2);
        QVERIFY(questions[0].prompt.startsWith(QStringLiteral("Username")));
        QVERIFY(questions[0].visible);
        QVERIFY(questions[1].secret && !questions[1].visible);
        QCOMPARE(questions[0].destination, repo->root());

        // Not answered: git is told so, and gives up.
        remote::setGitAskHandler([](const remote::Connection::Question&, const remote::Connection::Answer& answer) { answer(std::nullopt); });
        done = false;
        repo->runner()->remote({"-c", "credential.helper=", "credential", "fill"}, [&](const GitRunner::Result& r) {
            result = r;
            done = true;
        }, {}, true, "protocol=https\nhost=example.com\n\n");
        QTRY_VERIFY_WITH_TIMEOUT(done, 20000);
        remote::setGitAskHandler({});
        QVERIFY(!result.ok());
    }

    // GT-30, GT-31: the history in pages, searched, and a commit's detail.
    void historyAndCommit() {
        GitTestRepo t;
        for (int i = 1; i <= 7; ++i) t.commit(QStringLiteral("f.txt"), QByteArray::number(i) + '\n', QStringLiteral("Change %1").arg(i));
        t.git({"switch", "-q", "-c", "side"});
        t.commit(QStringLiteral("side.txt"), "s\n", QStringLiteral("Side work"));
        t.git({"switch", "-q", "main"});
        GitRepository* repo = open(t.path());
        QVERIFY(repo);
        auto log = [&](GitRepository::LogQuery q) {
            QList<gitlog::Commit> commits;
            bool done = false;
            repo->log(q, [&](const QList<gitlog::Commit>& c, const QString& error) {
                QVERIFY2(error.isEmpty(), qPrintable(error));
                commits = c;
                done = true;
            });
            [&] { QTRY_VERIFY_WITH_TIMEOUT(done, 10000); }();
            return commits;
        };
        GitRepository::LogQuery q;
        q.count = 3;
        QList<gitlog::Commit> page = log(q);
        QCOMPARE(page.size(), 3);
        QCOMPARE(page[0].subject, QStringLiteral("Change 7"));
        QVERIFY(page[0].refs.contains(QStringLiteral("HEAD -> main")));
        q.skip = 6;
        page = log(q);
        QCOMPARE(page.size(), 1);
        QCOMPARE(page[0].subject, QStringLiteral("Change 1"));
        // All branches; a branch; a search.
        q = {};
        q.all = true;
        QCOMPARE(log(q).size(), 8);
        q = {};
        q.ref = QStringLiteral("side");
        QCOMPARE(log(q).first().subject, QStringLiteral("Side work"));
        q = {};
        q.grep = QStringLiteral("change 3");
        page = log(q);
        QCOMPARE(page.size(), 1);
        QCOMPARE(page[0].subject, QStringLiteral("Change 3"));
        q = {};
        q.path = QStringLiteral("side.txt");
        q.all = true;
        QCOMPARE(log(q).size(), 1);

        // A commit: its message, parents and changes; the first commit's against nothing.
        GitRepository::CommitDetail detail;
        bool done = false;
        repo->commitDetail(page[0].oid, {}, [&](const GitRepository::CommitDetail& d) {
            detail = d;
            done = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(done, 10000);
        QVERIFY2(detail.error.isEmpty(), qPrintable(detail.error));
        QCOMPARE(detail.message, QStringLiteral("Change 3"));
        QCOMPARE(detail.commit.parents.size(), 1);
        QCOMPARE(detail.diff.size(), 1);
        QCOMPARE(detail.diff[0].path(), QStringLiteral("f.txt"));
        q = {};
        q.skip = 6;
        const QString first = log(q).first().oid;
        done = false;
        repo->commitDetail(first, {}, [&](const GitRepository::CommitDetail& d) {
            detail = d;
            done = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(done, 10000);
        QVERIFY(detail.commit.parents.isEmpty());
        QVERIFY(detail.diff[0].added());
    }
};

// GT-14: git runs this program to ask for passwords (asksForCredentials()), as it runs PlumaCode.
int main(int argc, char** argv) {
    if (const std::optional<int> askpass = plumacode::remote::askpassMain(argc, argv)) return *askpass;
    QApplication app(argc, argv);
    TestGitRepository test;
    QTEST_SET_MAIN_SOURCE_PATH
    return QTest::qExec(&test, argc, argv);
}

#include "tst_gitrepository.moc"

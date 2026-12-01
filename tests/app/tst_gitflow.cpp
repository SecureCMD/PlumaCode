// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// GT-20..GT-22: git-flow on a repository made for the test, with the system's git: set up
// (develop made), a feature started and finished (merged with a merge commit, the branch
// gone), a release and a hotfix (merged into both branches and tagged), published, and a finish
// that stops with conflicts, then goes on, or is given up.

#include <QApplication>
#include <QSignalSpy>
#include <QTest>

#include "GitTestRepo.h"
#include "git/GitRepository.h"

using namespace plumacode;
using namespace Qt::StringLiterals;

class TestGitFlow : public QObject {
    Q_OBJECT

    GitRepository* open(const QString& folder) {
        GitRepository* found = nullptr;
        bool done = false;
        GitRepository::find(folder, {}, this, [&](GitRepository* r, const QString&) {
            found = r;
            done = true;
        });
        [&] { QTRY_VERIFY_WITH_TIMEOUT(done, 10000); }();
        if (found) [&] { QTRY_VERIFY_WITH_TIMEOUT(found->loaded(), 10000); }();
        return found;
    }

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

    // A repository on main with git-flow set up (version tags "v").
    GitRepository* flowRepository(GitTestRepo& t) {
        t.commit(u"a.txt"_s, "a\n", u"First"_s);
        GitRepository* repo = open(t.path());
        if (!repo) return nullptr;
        gitflow::Config c;
        c.versionTag = u"v"_s;
        const GitRepository::Outcome o = run([&](auto d) { repo->flowInit(c, d); });
        if (!o.ok) qWarning("%s", qPrintable(o.message));
        settle(repo);
        return repo;
    }

private slots:
    void initTestCase() {
        if (!GitTestRepo::available()) QSKIP("git is not installed");
    }
    void cleanup() { GitRepository::forgetAllForTesting(); }

    void init() {
        GitTestRepo t;
        GitRepository* repo = flowRepository(t);
        QVERIFY(repo);
        QVERIFY(repo->flowConfig().initialized);
        QCOMPARE(repo->flowConfig().versionTag, u"v"_s);
        QCOMPARE(repo->branch(), u"develop"_s);
        QCOMPARE(t.git({"config", "gitflow.branch.master"}).trimmed(), "main"_ba);
        QCOMPARE(t.git({"config", "gitflow.prefix.feature"}).trimmed(), "feature/"_ba);
    }

    void feature() {
        GitTestRepo t;
        GitRepository* repo = flowRepository(t);
        QVERIFY(repo);
        GitRepository::Outcome o = run([&](auto d) { repo->flowStart(gitflow::Kind::Feature, u"tabs"_s, d); });
        QVERIFY2(o.ok, qPrintable(o.message));
        settle(repo);
        QCOMPARE(repo->branch(), u"feature/tabs"_s);
        t.commit(u"tabs.txt"_s, "tabs\n", u"Tabs"_s);
        o = run([&](auto d) { repo->flowFinish(gitflow::Kind::Feature, u"tabs"_s, {}, d); });
        QVERIFY2(o.ok, qPrintable(o.message));
        settle(repo);
        QCOMPARE(repo->branch(), u"develop"_s);
        // A merge commit, and the branch gone.
        QCOMPARE(t.git({"log", "-1", "--format=%P"}).trimmed().split(' ').size(), 2);
        QVERIFY(t.git({"branch", "--list", "feature/tabs"}).isEmpty());
        QVERIFY(repo->flowStopped().isEmpty());
    }

    void releaseAndHotfix() {
        GitTestRepo t;
        GitRepository* repo = flowRepository(t);
        QVERIFY(repo);
        t.commit(u"b.txt"_s, "b\n", u"Work"_s);
        GitRepository::Outcome o = run([&](auto d) { repo->flowStart(gitflow::Kind::Release, u"1.0.0"_s, d); });
        QVERIFY2(o.ok, qPrintable(o.message));
        gitflow::FinishOptions options;
        options.tagMessage = u"First release"_s;
        o = run([&](auto d) { repo->flowFinish(gitflow::Kind::Release, u"1.0.0"_s, options, d); });
        QVERIFY2(o.ok, qPrintable(o.message));
        QCOMPARE(t.git({"tag", "-n9", "-l", "v1.0.0"}).simplified(), "v1.0.0 First release"_ba);
        QCOMPARE(t.git({"show", "main:b.txt"}), "b\n"_ba);
        QVERIFY(t.git({"branch", "--list", "release/1.0.0"}).isEmpty());
        settle(repo);
        QStringList tags;
        for (const gitparse::Ref& r : repo->refs())
            if (r.kind == gitparse::Ref::Kind::Tag) tags << r.name;
        QCOMPARE(gitflow::nextVersion(tags, u"v"_s, gitflow::Kind::Hotfix), u"1.0.1"_s);

        // A hotfix from main: in main and develop, tagged.
        o = run([&](auto d) { repo->flowStart(gitflow::Kind::Hotfix, u"1.0.1"_s, d); });
        QVERIFY2(o.ok, qPrintable(o.message));
        t.commit(u"fix.txt"_s, "fix\n", u"Fix"_s);
        o = run([&](auto d) { repo->flowFinish(gitflow::Kind::Hotfix, u"1.0.1"_s, {}, d); });
        QVERIFY2(o.ok, qPrintable(o.message));
        QCOMPARE(t.git({"show", "main:fix.txt"}), "fix\n"_ba);
        QCOMPARE(t.git({"show", "develop:fix.txt"}), "fix\n"_ba);
        QVERIFY(!t.git({"tag", "-l", "v1.0.1"}).isEmpty());
    }

    // GT-22: published with the feature's push, and the branch deleted there on finishing.
    void finishAndPush() {
        GitTestRepo t;
        GitRepository* repo = flowRepository(t);
        QVERIFY(repo);
        const QString bare = t.addRemote({u"main"_s, u"develop"_s});
        run([&](auto d) { repo->flowStart(gitflow::Kind::Feature, u"x"_s, d); });
        t.commit(u"x.txt"_s, "x\n", u"X"_s);
        settle(repo);
        GitRepository::Outcome o = run([&](auto d) { repo->push(d); });
        QVERIFY2(o.ok, qPrintable(o.message));
        QVERIFY(!t.git({"branch", "--list", "feature/x"}, bare).isEmpty());
        gitflow::FinishOptions options;
        options.push = true;
        options.remoteBranch = true;
        o = run([&](auto d) { repo->flowFinish(gitflow::Kind::Feature, u"x"_s, options, d); });
        QVERIFY2(o.ok, qPrintable(o.message));
        QCOMPARE(t.git({"show", "develop:x.txt"}, bare), "x\n"_ba);
        QVERIFY(t.git({"branch", "--list", "feature/x"}, bare).isEmpty());
    }

    // GT-22: a conflict stops the finish; resolved, it goes on from there. Or it is given up.
    void conflictThenContinue() {
        GitTestRepo t;
        GitRepository* repo = flowRepository(t);
        QVERIFY(repo);
        run([&](auto d) { repo->flowStart(gitflow::Kind::Feature, u"clash"_s, d); });
        t.commit(u"a.txt"_s, "feature\n", u"Feature's a"_s);
        t.git({"switch", "-q", "develop"});
        t.commit(u"a.txt"_s, "develop\n", u"Develop's a"_s);
        t.git({"switch", "-q", "feature/clash"});
        settle(repo);
        GitRepository::Outcome o = run([&](auto d) { repo->flowFinish(gitflow::Kind::Feature, u"clash"_s, {}, d); });
        QVERIFY(!o.ok);
        QVERIFY(o.conflicts);
        QCOMPARE(repo->flowStopped(), u"Finish feature clash"_s);
        QVERIFY(repo->merging());
        settle(repo);
        // Still in conflict: it says so.
        o = run([&](auto d) { repo->flowContinue(d); });
        QVERIFY(!o.ok);
        QVERIFY(o.conflicts);
        // Resolved and staged: the merge is committed here, and the branch deleted.
        t.write(u"a.txt"_s, "both\n");
        t.git({"add", "a.txt"});
        settle(repo);
        o = run([&](auto d) { repo->flowContinue(d); });
        QVERIFY2(o.ok, qPrintable(o.message));
        QVERIFY(!repo->merging());
        QVERIFY(repo->flowStopped().isEmpty());
        QCOMPARE(t.git({"show", "develop:a.txt"}), "both\n"_ba);
        QVERIFY(t.git({"branch", "--list", "feature/clash"}).isEmpty());
    }

    void conflictThenAbort() {
        GitTestRepo t;
        GitRepository* repo = flowRepository(t);
        QVERIFY(repo);
        run([&](auto d) { repo->flowStart(gitflow::Kind::Feature, u"clash"_s, d); });
        t.commit(u"a.txt"_s, "feature\n", u"Feature's a"_s);
        t.git({"switch", "-q", "develop"});
        t.commit(u"a.txt"_s, "develop\n", u"Develop's a"_s);
        settle(repo);
        GitRepository::Outcome o = run([&](auto d) { repo->flowFinish(gitflow::Kind::Feature, u"clash"_s, {}, d); });
        QVERIFY(o.conflicts);
        o = run([&](auto d) { repo->flowAbort(d); });
        QVERIFY2(o.ok, qPrintable(o.message));
        QVERIFY(!repo->merging());
        QVERIFY(repo->flowStopped().isEmpty());
        QCOMPARE(t.read(u"a.txt"_s), "develop\n"_ba);
        QVERIFY(!t.git({"branch", "--list", "feature/clash"}).isEmpty());
    }

    // A finish whose first step fails leaves nothing to go on with.
    void nothingStarted() {
        GitTestRepo t;
        GitRepository* repo = flowRepository(t);
        QVERIFY(repo);
        const GitRepository::Outcome o = run([&](auto d) { repo->flowFinish(gitflow::Kind::Feature, u"none"_s, {}, d); });
        QVERIFY(!o.ok);
        QVERIFY(repo->flowStopped().isEmpty());
    }
};

QTEST_MAIN(TestGitFlow)
#include "tst_gitflow.moc"

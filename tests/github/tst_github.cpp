// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// GH-01..GH-08 without a window: the repository of a remote, GitHub's answers read, a pull
// request's conversation in order, the client's pages and ETags, finding the account (gh, git's
// credential helper) and what a session asks GitHub for, against a fake GitHub.

#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include "FakeGitHub.h"
#include "GitHubFixtures.h"
#include "core/GitParse.h"
#include "github/GitHub.h"
#include "github/GitHubAccount.h"
#include "github/GitHubActions.h"
#include "github/GitHubClient.h"
#include "github/GitHubSession.h"
#include "github/WorkflowDispatch.h"

using namespace plumacode;
using namespace plumacode::github;
using namespace githubfixtures;


class TestGitHub : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { account::setProgramsForTesting({}, {}); }

    // AW-05: what a workflow file asks for to run by hand.
    void workflowDispatchInputs() {
        // The common shape, with comments, quotes, a block description, a choice and a boolean.
        const QString release = QStringLiteral(
            "name: Release\n"
            "\n"
            "on:\n"
            "  push:\n"
            "    tags: ['v*']   # releases\n"
            "  workflow_dispatch:\n"
            "    inputs:\n"
            "      version:\n"
            "        description: \"Version to release (e.g. 3.9.0)\"\n"
            "        required: true\n"
            "      channel:\n"
            "        description: Where it goes\n"
            "        type: choice\n"
            "        default: beta\n"
            "        options:\n"
            "          - stable\n"
            "          - beta # the default\n"
            "          - 'nightly #1'\n"
            "      dry_run:\n"
            "        type: boolean\n"
            "        default: false\n"
            "        description: |\n"
            "          Build everything,\n"
            "          publish nothing.\n"
            "      count:\n"
            "        type: number\n"
            "        default: 3\n"
            "\n"
            "jobs:\n"
            "  build:\n"
            "    runs-on: ubuntu-latest\n"
            "    steps:\n"
            "      - run: echo \"on: nothing here\"\n");
        const auto inputs = dispatchInputs(release);
        QVERIFY(inputs);
        QCOMPARE(inputs->size(), 4);
        QCOMPARE(inputs->at(0).name, QStringLiteral("version"));  // the file's order
        QCOMPARE(inputs->at(0).description, QStringLiteral("Version to release (e.g. 3.9.0)"));
        QVERIFY(inputs->at(0).required);
        QCOMPARE(inputs->at(0).type, QStringLiteral("string"));
        QCOMPARE(inputs->at(1).type, QStringLiteral("choice"));
        QCOMPARE(inputs->at(1).options, (QStringList{QStringLiteral("stable"), QStringLiteral("beta"), QStringLiteral("nightly #1")}));
        QCOMPARE(inputs->at(1).defaultValue, QStringLiteral("beta"));
        QVERIFY(!inputs->at(1).required);
        QCOMPARE(inputs->at(2).type, QStringLiteral("boolean"));
        QCOMPARE(inputs->at(2).defaultValue, QStringLiteral("false"));
        QCOMPARE(inputs->at(2).description, QStringLiteral("Build everything,\npublish nothing."));
        QCOMPARE(inputs->at(3).defaultValue, QStringLiteral("3"));

        // The short shapes; and files that cannot be run by hand.
        QVERIFY(dispatchInputs(QStringLiteral("on: workflow_dispatch\njobs: {}\n"))->isEmpty());
        QVERIFY(dispatchInputs(QStringLiteral("on: [push, workflow_dispatch]\n"))->isEmpty());
        QVERIFY(dispatchInputs(QStringLiteral("\"on\":\n  - push\n  - workflow_dispatch\n"))->isEmpty());
        QVERIFY(dispatchInputs(QStringLiteral("on:\n  workflow_dispatch:\n  push:\n    branches: [main]\n"))->isEmpty());
        QVERIFY(dispatchInputs(QStringLiteral("on:\r\n  workflow_dispatch:\r\n    inputs:\r\n      a:\r\n        required: true\r\n"))->size() == 1);
        QVERIFY(!dispatchInputs(QStringLiteral("on: push\n")));
        QVERIFY(!dispatchInputs(QStringLiteral("on:\n  push:\n  pull_request:\n# workflow_dispatch:\n")));
        QVERIFY(!dispatchInputs(QStringLiteral("name: x\njobs:\n  a:\n    steps:\n      - run: echo on: workflow_dispatch\n")));
        // Flow maps and lists in the inputs.
        const auto flow = dispatchInputs(QStringLiteral("on:\n  workflow_dispatch:\n    inputs:\n      env: {type: choice, options: [dev, prod], required: true}\n"));
        QVERIFY(flow);
        QCOMPARE(flow->size(), 1);
        QCOMPARE(flow->at(0).options, (QStringList{QStringLiteral("dev"), QStringLiteral("prod")}));
        QVERIFY(flow->at(0).required);
    }

    void init() {
        account::forgetAllForTesting();
        Client::setApiBaseForTesting({});
    }

    void remotes_data() {
        QTest::addColumn<QString>("url");
        QTest::addColumn<QString>("host");
        QTest::addColumn<QString>("full");
        QTest::newRow("scp") << "git@github.com:SecureCMD/PlumaCode.git" << "github.com" << "SecureCMD/PlumaCode";
        QTest::newRow("https") << "https://github.com/o/r" << "github.com" << "o/r";
        QTest::newRow("https .git /") << "https://github.com/o/r.git/" << "github.com" << "o/r";
        QTest::newRow("user in https") << "https://me@github.com/o/r.git" << "github.com" << "o/r";
        QTest::newRow("ssh url") << "ssh://git@github.com/o/r.git" << "github.com" << "o/r";
        QTest::newRow("ssh 443") << "ssh://git@ssh.github.com:443/o/r.git" << "github.com" << "o/r";
        QTest::newRow("alias") << "git@github.com-work:o/r.git" << "github.com" << "o/r";
        QTest::newRow("enterprise") << "https://github.example.com/team/app.git" << "github.example.com" << "team/app";
        QTest::newRow("gitlab") << "git@gitlab.com:o/r.git" << "" << "";
        QTest::newRow("local") << "/srv/git/r.git" << "" << "";
        QTest::newRow("three parts") << "https://github.com/o/r/extra" << "" << "";
    }

    void remotes() {
        QFETCH(QString, url);
        QFETCH(QString, host);
        QFETCH(QString, full);
        const auto repo = parseRemoteUrl(url);
        QCOMPARE(repo.has_value(), !host.isEmpty());
        if (!repo) return;
        QCOMPARE(repo->host, host);
        QCOMPARE(repo->fullName(), full);
    }

    void apiOfEnterprise() {
        const Repo dotCom{QStringLiteral("github.com"), QStringLiteral("o"), QStringLiteral("r")};
        QCOMPARE(dotCom.apiBase(), QStringLiteral("https://api.github.com"));
        QCOMPARE(dotCom.graphqlUrl(), QStringLiteral("https://api.github.com/graphql"));
        const Repo ghe{QStringLiteral("github.example.com"), QStringLiteral("o"), QStringLiteral("r")};
        QCOMPARE(ghe.apiBase(), QStringLiteral("https://github.example.com/api/v3"));
        QCOMPARE(ghe.graphqlUrl(), QStringLiteral("https://github.example.com/api/graphql"));
        QCOMPARE(ghe.webUrl(), QStringLiteral("https://github.example.com/o/r"));
    }

    void originFirst() {
        QString remote;
        const QString verbose = QStringLiteral("fork\tgit@github.com:me/r.git (fetch)\nfork\tgit@github.com:me/r.git (push)\n"
                                               "lab\tgit@gitlab.com:o/r.git (fetch)\norigin\thttps://github.com/o/r.git (fetch)\n");
        auto repo = repoOfRemotes(verbose, &remote);
        QVERIFY(repo);
        QCOMPARE(remote, QStringLiteral("origin"));
        QCOMPARE(repo->owner, QStringLiteral("o"));
        repo = repoOfRemotes(QStringLiteral("lab\tgit@gitlab.com:o/r.git (fetch)\nfork\tgit@github.com:me/r.git (fetch)\n"), &remote);
        QVERIFY(repo);
        QCOMPARE(remote, QStringLiteral("fork"));
        QVERIFY(!repoOfRemotes(QStringLiteral("lab\tgit@gitlab.com:o/r.git (fetch)\n")));
        // GH-09: from `git config --get-regexp '^remote\..*\.url$'`, remote names with dots too.
        repo = repoOfConfig(QStringLiteral("remote.lab.url git@gitlab.com:o/r.git\nremote.my.fork.url https://github.com/me/r.git\n"), &remote);
        QVERIFY(repo);
        QCOMPARE(repo->fullName(), QStringLiteral("me/r"));
        QCOMPARE(remote, QStringLiteral("my.fork"));
        repo = repoOfConfig(QStringLiteral("remote.my.fork.url https://github.com/me/r.git\nremote.origin.url git@github.com:o/r.git\n"), &remote);
        QCOMPARE(repo->fullName(), QStringLiteral("o/r"));
        QCOMPARE(remote, QStringLiteral("origin"));
        QVERIFY(!repoOfConfig(QStringLiteral("remote.lab.url git@gitlab.com:o/r.git\n")));
    }

    void readsAPull() {
        const PullRequest p = parsePull(pullJson(7, QStringLiteral("Dark mode")));
        QCOMPARE(p.number, 7);
        QCOMPARE(p.title, QStringLiteral("Dark mode"));
        QCOMPARE(p.author, QStringLiteral("ana"));
        QCOMPARE(p.headRef, QStringLiteral("feature/x"));
        QCOMPARE(p.baseRef, QStringLiteral("develop"));
        QCOMPARE(p.labels, QStringList{QStringLiteral("bug")});
        QVERIFY(p.isOpen());
        QVERIFY(!p.merged);
        QCOMPARE(p.created, QDateTime(QDate(2026, 12, 1), QTime(10, 0), QTimeZone::UTC));
    }

    void conversationInOrder() {
        // A comment, a review that asks for changes with a thread on the code, a reply in that
        // thread (in a review of its own that says nothing else), a close, two commits.
        const QList<Comment> comments{parseComment(commentJson(1, QStringLiteral("carl"), QStringLiteral("2026-12-01T11:00:00Z"), QStringLiteral("Nice")), false)};
        const QList<Comment> code{parseComment(codeCommentJson(100, 50, 0, QStringLiteral("2026-12-01T12:00:00Z"), QStringLiteral("Why?")), true),
                                  parseComment(codeCommentJson(101, 51, 100, QStringLiteral("2026-12-01T13:00:00Z"), QStringLiteral("Because")), true)};
        QList<Review> reviews(2);
        reviews[0].id = 50;
        reviews[0].state = QStringLiteral("CHANGES_REQUESTED");
        reviews[0].submitted = QDateTime(QDate(2026, 12, 1), QTime(12, 0), QTimeZone::UTC);
        reviews[1].id = 51;
        reviews[1].state = QStringLiteral("COMMENTED");
        reviews[1].submitted = QDateTime(QDate(2026, 12, 1), QTime(13, 0), QTimeZone::UTC);
        const QList<Thread> threads = threadsOf(code);
        QCOMPARE(threads.size(), 1);
        QCOMPARE(threads.first().comments.size(), 2);
        QCOMPARE(threads.first().comments.last().body, QStringLiteral("Because"));
        Event closed;
        closed.kind = QStringLiteral("closed");
        closed.when = QDateTime(QDate(2026, 12, 1), QTime(14, 0), QTimeZone::UTC);
        QList<Commit> commits(2);
        commits[0].sha = QStringLiteral("c1");
        commits[0].date = QDateTime(QDate(2026, 12, 1), QTime(9, 0), QTimeZone::UTC);
        commits[1].sha = QStringLiteral("c2");
        commits[1].date = QDateTime(QDate(2026, 12, 1), QTime(9, 30), QTimeZone::UTC);

        const QList<Entry> entries = conversation(comments, reviews, threads, {closed}, commits);
        QList<Entry::Kind> kinds;
        for (const Entry& e : entries) kinds << e.kind;
        const QList<Entry::Kind> expected{Entry::Kind::Commits, Entry::Kind::Comment, Entry::Kind::Review, Entry::Kind::Thread,
                                          Entry::Kind::Event};
        QCOMPARE(kinds, expected);
        QCOMPARE(entries[0].commits.size(), 2);  // one after the other: together
        QCOMPARE(entries[2].review.id, 50);
    }

    void threadStates() {
        QList<Thread> threads = threadsOf({parseComment(codeCommentJson(100, 50, 0, QStringLiteral("2026-12-01T12:00:00Z"), QStringLiteral("a")), true),
                                           parseComment(codeCommentJson(200, 50, 0, QStringLiteral("2026-12-01T12:01:00Z"), QStringLiteral("b")), true)});
        QCOMPARE(threads.size(), 2);
        const QJsonArray nodes{QJsonObject{{QStringLiteral("id"), QStringLiteral("T_2")}, {QStringLiteral("isResolved"), true},
                                           {QStringLiteral("comments"), QJsonObject{{QStringLiteral("nodes"), QJsonArray{QJsonObject{{QStringLiteral("databaseId"), 200}}}}}}}};
        applyThreadStates(threads, nodes);
        QVERIFY(!threads[0].resolved);
        QVERIFY(threads[0].nodeId.isEmpty());
        QVERIFY(threads[1].resolved);
        QCOMPARE(threads[1].nodeId, QStringLiteral("T_2"));
    }

    void filesAsDiffs() {
        File f;
        f.path = QStringLiteral("src/a.cpp");
        f.status = QStringLiteral("modified");
        f.patch = "@@ -10,3 +10,3 @@ int f()\n a\n-b\n+c\n d";
        const QList<gitparse::FileDiff> diff = gitparse::parseDiff(unifiedDiff(f));
        QCOMPARE(diff.size(), 1);
        QCOMPARE(diff.first().newPath, QStringLiteral("src/a.cpp"));
        QCOMPARE(diff.first().hunks.size(), 1);
        QCOMPARE(diff.first().hunks.first().lines.size(), 4);
        QCOMPARE(diff.first().hunks.first().lines[2].newLine, 11);

        File added;
        added.path = QStringLiteral("new.txt");
        added.status = QStringLiteral("added");
        added.patch = "@@ -0,0 +1 @@\n+hello";
        const QList<gitparse::FileDiff> addedDiff = gitparse::parseDiff(unifiedDiff(added));
        QCOMPARE(addedDiff.size(), 1);
        QVERIFY(addedDiff.first().oldPath.isEmpty());
    }

    void checks() {
        QCOMPARE(overallChecks({}), QString());
        QCOMPARE(overallChecks({{QStringLiteral("a"), QStringLiteral("completed"), QStringLiteral("success"), {}},
                                {QStringLiteral("b"), QStringLiteral("completed"), QStringLiteral("skipped"), {}}}),
                 QStringLiteral("success"));
        QCOMPARE(overallChecks({{QStringLiteral("a"), QStringLiteral("in_progress"), {}, {}},
                                {QStringLiteral("b"), QStringLiteral("completed"), QStringLiteral("success"), {}}}),
                 QStringLiteral("pending"));
        QCOMPARE(overallChecks({{QStringLiteral("a"), QStringLiteral("in_progress"), {}, {}},
                                {QStringLiteral("b"), QStringLiteral("completed"), QStringLiteral("failure"), {}}}),
                 QStringLiteral("failure"));
        const QList<CheckRun> statuses = parseStatuses(QJsonObject{
            {QStringLiteral("statuses"), QJsonArray{QJsonObject{{QStringLiteral("context"), QStringLiteral("ci/jenkins")},
                                                                {QStringLiteral("state"), QStringLiteral("error")}}}}});
        QCOMPARE(statuses.size(), 1);
        QCOMPARE(statuses.first().conclusion, QStringLiteral("failure"));
    }

    void runStates() {
        // DP-01: each of GitHub's words as one of a few.
        QCOMPARE(stateOf(QStringLiteral("waiting"), {}), QStringLiteral("queued"));
        QCOMPARE(stateOf(QStringLiteral("in_progress"), {}), QStringLiteral("in_progress"));
        QCOMPARE(stateOf(QStringLiteral("completed"), QStringLiteral("timed_out")), QStringLiteral("failure"));
        QCOMPARE(stateOf(QStringLiteral("completed"), QStringLiteral("stale")), QStringLiteral("cancelled"));
        QCOMPARE(stateOf(QStringLiteral("completed"), QStringLiteral("skipped")), QStringLiteral("skipped"));
        auto run = [](const QString& status, const QString& conclusion) {
            WorkflowRun r;
            r.status = status;
            r.conclusion = conclusion;
            return r;
        };
        const WorkflowRun ok = run(QStringLiteral("completed"), QStringLiteral("success"));
        const WorkflowRun bad = run(QStringLiteral("completed"), QStringLiteral("failure"));
        const WorkflowRun stopped = run(QStringLiteral("completed"), QStringLiteral("cancelled"));
        // DP-02.
        QCOMPARE(deploymentState(QStringLiteral("pending")), QStringLiteral("queued"));
        QCOMPARE(deploymentState(QStringLiteral("error")), QStringLiteral("failure"));
        QCOMPARE(deploymentState(QStringLiteral("inactive")), QStringLiteral("neutral"));
        QCOMPARE(overallRuns({}), QString());
        QCOMPARE(overallRuns({ok, ok}), QStringLiteral("success"));
        QCOMPARE(overallRuns({ok, stopped}), QStringLiteral("cancelled"));
        QCOMPARE(overallRuns({stopped, bad}), QStringLiteral("failure"));
        QCOMPARE(overallRuns({bad, run(QStringLiteral("queued"), {})}), QStringLiteral("in_progress"));
        const QDateTime t0 = QDateTime::fromString(QStringLiteral("2026-12-09T10:00:00Z"), Qt::ISODate);
        QCOMPARE(duration(t0, t0.addSecs(45), {}), QStringLiteral("45 s"));
        QCOMPARE(duration(t0, {}, t0.addSecs(3 * 3600 + 125)), QStringLiteral("3 h 2 min"));
        QCOMPARE(duration({}, t0, t0), QString());
    }

    void pages() {
        QCOMPARE(nextPage(R"(<https://api.github.com/x?page=2>; rel="next", <https://api.github.com/x?page=5>; rel="last")"),
                 QStringLiteral("https://api.github.com/x?page=2"));
        QCOMPARE(nextPage(R"(<https://api.github.com/x?page=1>; rel="prev")"), QString());
    }

    void proposals() {
        const QStringList branches{QStringLiteral("main"), QStringLiteral("develop"), QStringLiteral("feature/dark-mode")};
        const QString feature = QStringLiteral("feature/");
        QCOMPARE(proposedBase(QStringLiteral("feature/dark-mode"), branches, QStringLiteral("develop"), QStringLiteral("main"), feature,
                              QStringLiteral("main")),
                 QStringLiteral("develop"));
        QCOMPARE(proposedBase(QStringLiteral("release/3.8.0"), branches, QStringLiteral("develop"), QStringLiteral("main"), feature,
                              QStringLiteral("develop")),
                 QStringLiteral("main"));
        QCOMPARE(proposedBase(QStringLiteral("fix-typo"), branches, {}, {}, {}, QStringLiteral("main")), QStringLiteral("main"));
        QCOMPARE(proposedTitle(QStringLiteral("feature/dark-mode"), {}), QStringLiteral("Dark mode"));
        QCOMPARE(proposedTitle(QStringLiteral("feature/x"), {QStringLiteral("Add the dark mode")}), QStringLiteral("Add the dark mode"));
        QCOMPARE(proposedTitle(QStringLiteral("feature/dark_mode"), {QStringLiteral("a"), QStringLiteral("b")}), QStringLiteral("Dark mode"));
    }

    void pagesAndETags() {
        FakeGitHub gh;
        Client::setApiBaseForTesting(gh.url());
        gh.on("GET /repos/o/r/pulls", [&gh](const FakeGitHub::Request& r) {
            if (r.query.contains(QLatin1String("page=2")))
                return FakeGitHub::Answer{200, QJsonDocument(QJsonArray{pullJson(2, QStringLiteral("Two"))}).toJson(), {}};
            if (r.headers.value("if-none-match") == "\"v1\"") return FakeGitHub::Answer{304, {}, {}};
            return FakeGitHub::Answer{200, QJsonDocument(QJsonArray{pullJson(1, QStringLiteral("One"))}).toJson(),
                                      {{"ETag", "\"v1\""}, {"Link", "<" + gh.url().toUtf8() + "/repos/o/r/pulls?page=2>; rel=\"next\""}}};
        });
        Client client(Repo{QStringLiteral("github.com"), QStringLiteral("o"), QStringLiteral("r")}, QStringLiteral("t0k"));
        QJsonArray got;
        bool done = false;
        client.getAll(client.repoPath(QStringLiteral("/pulls")), [&](const QJsonValue& json, const Error& error) {
            QVERIFY(error.ok());
            got = json.toArray();
            done = true;
        });
        QTRY_VERIFY(done);
        QCOMPARE(got.size(), 2);
        QCOMPARE(gh.requests().first().headers.value("authorization"), QByteArray("Bearer t0k"));
        // Again: the first page is "not modified", and still read.
        done = false;
        client.getAll(client.repoPath(QStringLiteral("/pulls")), [&](const QJsonValue& json, const Error&) {
            got = json.toArray();
            done = true;
        });
        QTRY_VERIFY(done);
        QCOMPARE(got.size(), 2);
        QCOMPARE(gh.requests()[2].headers.value("if-none-match"), QByteArray("\"v1\""));
    }

    void errorsInWords() {
        QVERIFY(explain(401, {}, {}).contains(QLatin1String("Sign in again")));
        QVERIFY(explain(404, {}, {}).contains(QLatin1String("repo")));
        QVERIFY(explain(0, {}, QStringLiteral("Host not found")).contains(QLatin1String("Host not found")));
        QCOMPARE(explain(422, R"({"message":"Validation Failed","errors":[{"message":"A pull request already exists for o:x."}]})", {}),
                 QStringLiteral("Validation Failed: A pull request already exists for o:x."));
        QVERIFY(explain(403, R"({"message":"API rate limit exceeded"})", {}).contains(QLatin1String("Too many")));
    }

#ifndef Q_OS_WIN
    // GH-01: the token of `gh`, else of git's credential helper; nothing: signed out.
    void findsTheAccount() {
        QTemporaryDir dir;
        auto script = [&](const QString& name, const QByteArray& body) {
            const QString path = dir.filePath(name);
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("#!/bin/sh\n" + body);
            f.close();
            f.setPermissions(f.permissions() | QFileDevice::ExeOwner);
        };
        script(QStringLiteral("gh"), "[ \"$1 $2 $3 $4\" = \"auth token --hostname github.com\" ] && echo gho_fromgh && exit 0\nexit 1\n");
        script(QStringLiteral("git"),
               "if [ \"$1 $2\" = \"credential fill\" ]; then cat >/dev/null; printf 'protocol=https\\nhost=github.com\\nusername=ana\\npassword=ghp_fromgit\\n'; exit 0; fi\n"
               "if [ \"$1 $2\" = \"credential approve\" ]; then cat > \"$(dirname \"$0\")/approved\"; exit 0; fi\n"
               "if [ \"$1\" = config ]; then echo osxkeychain; exit 0; fi\nexit 1\n");
        auto found = [](const QString& host) {
            std::optional<account::Token> token;
            bool done = false;
            QObject context;
            account::find(host, &context, [&](std::optional<account::Token> t) {
                token = t;
                done = true;
            });
            (void)QTest::qWaitFor([&] { return done; }, 10000);
            return token;
        };
        account::setProgramsForTesting(dir.filePath(QStringLiteral("gh")), dir.filePath(QStringLiteral("git")));
        auto t = found(QStringLiteral("github.com"));
        QVERIFY(t);
        QCOMPARE(t->value, QStringLiteral("gho_fromgh"));
        QCOMPARE(t->source, QStringLiteral("gh"));
        // gh does not know that host: git's helper does.
        t = found(QStringLiteral("github.example.com"));
        QVERIFY(t);
        QCOMPARE(t->value, QStringLiteral("ghp_fromgit"));
        QCOMPARE(t->login, QStringLiteral("ana"));
        // No gh, no git.
        account::setProgramsForTesting({}, {});
        QVERIFY(!found(QStringLiteral("github.com")));

        // A token given is kept by git's helper.
        account::setProgramsForTesting({}, dir.filePath(QStringLiteral("git")));
        bool kept = false;
        bool done = false;
        QObject context;
        account::store(QStringLiteral("github.com"), QStringLiteral("ana"), QStringLiteral("ghp_new"), &context, [&](bool ok) {
            kept = ok;
            done = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(done, 10000);
        QVERIFY(kept);
        QFile approved(dir.filePath(QStringLiteral("approved")));
        QVERIFY(approved.open(QIODevice::ReadOnly));
        const QByteArray input = approved.readAll();
        QVERIFY(input.contains("host=github.com\n"));
        QVERIFY(input.contains("username=ana\n"));
        QVERIFY(input.contains("password=ghp_new\n"));
        account::setProgramsForTesting({}, {});
    }
#endif

    void session() {
        FakeGitHub gh;
        Client::setApiBaseForTesting(gh.url());
        gh.on("GET /user", user(QStringLiteral("me")));
        serveDetail(gh);
        Session s(Repo{QStringLiteral("github.com"), QStringLiteral("o"), QStringLiteral("r")});
        // Nothing found: signed out.
        s.connectAccount();
        QTRY_COMPARE(s.state(), Session::State::SignedOut);
        // A pasted token: checked, and then ready.
        Error error{1, QStringLiteral("not yet")};
        s.useToken(QStringLiteral("ghp_x"), false, [&](const Error& e, bool) { error = e; });
        QTRY_VERIFY(error.ok());
        QCOMPARE(s.state(), Session::State::Ready);
        QCOMPARE(s.login(), QStringLiteral("me"));
        QVERIFY(account::known(QStringLiteral("github.com")));

        // All of #7.
        Session::Detail detail;
        bool done = false;
        s.detail(7, [&](const Session::Detail& d, const Error& e) {
            QVERIFY2(e.ok(), qPrintable(e.message));
            detail = d;
            done = true;
        });
        QTRY_VERIFY(done);
        QCOMPARE(detail.pull.title, QStringLiteral("Dark mode"));
        QCOMPARE(detail.comments.size(), 1);
        QCOMPARE(detail.threads.size(), 1);
        QVERIFY(detail.threads.first().resolved);
        QCOMPARE(detail.threads.first().nodeId, QStringLiteral("T_1"));
        QCOMPARE(detail.events.size(), 1);  // "subscribed" is not shown
        QCOMPARE(detail.commits.size(), 2);
        QCOMPARE(detail.files.size(), 1);
        QCOMPARE(overallChecks(detail.checks), QStringLiteral("success"));
        QCOMPARE(detail.conversation.size(), 5);

        // GH-04, GH-05.
        gh.on("POST /repos/o/r/issues/7/comments", commentJson(2, QStringLiteral("me"), QStringLiteral("2026-12-02T10:00:00Z"), QStringLiteral("Thanks")));
        Comment made;
        done = false;
        s.comment(7, QStringLiteral("Thanks"), [&](const Comment& c, const Error& e) {
            QVERIFY(e.ok());
            made = c;
            done = true;
        });
        QTRY_VERIFY(done);
        QCOMPARE(made.id, 2);
        QCOMPARE(gh.requestsTo("POST /repos/o/r/issues/7/comments").last().json().value(u"body").toString(), QStringLiteral("Thanks"));
        gh.on("POST /repos/o/r/pulls/7/comments/100/replies", codeCommentJson(102, 52, 100, QStringLiteral("2026-12-02T10:00:00Z"), QStringLiteral("Ok")));
        done = false;
        s.reply(7, 100, QStringLiteral("Ok"), [&](const Comment& c, const Error& e) {
            QVERIFY(e.ok());
            QVERIFY(c.onCode);
            done = true;
        });
        QTRY_VERIFY(done);
        gh.on("PATCH /repos/o/r/pulls/7", [](const FakeGitHub::Request& r) {
            QJsonObject p = pullJson(7, QStringLiteral("Dark mode"));
            p.insert(QStringLiteral("state"), r.json().value(u"state"));
            return FakeGitHub::Answer{200, QJsonDocument(p).toJson(), {}};
        });
        PullRequest changed;
        done = false;
        s.setOpen(7, false, [&](const PullRequest& p, const Error& e) {
            QVERIFY(e.ok());
            changed = p;
            done = true;
        });
        QTRY_VERIFY(done);
        QVERIFY(!changed.isOpen());
        gh.on("PATCH /repos/o/r/issues/comments/2", commentJson(2, QStringLiteral("me"), QStringLiteral("2026-12-02T10:00:00Z"), QStringLiteral("Thanks!")));
        done = false;
        s.editComment(made, QStringLiteral("Thanks!"), [&](const Comment& c, const Error& e) {
            QVERIFY(e.ok());
            QCOMPARE(c.body, QStringLiteral("Thanks!"));
            done = true;
        });
        QTRY_VERIFY(done);
        gh.on("DELETE /repos/o/r/issues/comments/2", QJsonObject{}, 204);
        done = false;
        s.deleteComment(made, [&](const Error& e) {
            QVERIFY(e.ok());
            done = true;
        });
        QTRY_VERIFY(done);

        // GH-06: made, then its reviewers and labels.
        gh.on("POST /repos/o/r/pulls", pullJson(8, QStringLiteral("New")), 201);
        gh.on("POST /repos/o/r/pulls/8/requested_reviewers", QJsonObject{}, 201);
        gh.on("POST /repos/o/r/issues/8/labels", QJsonArray{}, 200);
        Session::NewPull np;
        np.head = QStringLiteral("feature/x");
        np.base = QStringLiteral("develop");
        np.title = QStringLiteral("New");
        np.draft = true;
        np.reviewers = {QStringLiteral("bea")};
        np.labels = {QStringLiteral("ui")};
        done = false;
        s.create(np, [&](const PullRequest& p, const Error& e) {
            QVERIFY(e.ok());
            QCOMPARE(p.number, 8);
            done = true;
        });
        QTRY_VERIFY(done);
        const QJsonObject sent = gh.requestsTo("POST /repos/o/r/pulls").last().json();
        QCOMPARE(sent.value(u"head").toString(), QStringLiteral("feature/x"));
        QCOMPARE(sent.value(u"base").toString(), QStringLiteral("develop"));
        QVERIFY(sent.value(u"draft").toBool());
        QCOMPARE(gh.requestsTo("POST /repos/o/r/pulls/8/requested_reviewers").last().json().value(u"reviewers").toArray().first().toString(),
                 QStringLiteral("bea"));
        QCOMPARE(gh.requestsTo("POST /repos/o/r/issues/8/labels").size(), 1);

        // GH-07: a review with a comment on two lines.
        gh.on("POST /repos/o/r/pulls/7/reviews", QJsonObject{{QStringLiteral("id"), 60}});
        done = false;
        s.submitReview(7, QStringLiteral("abc123"), QStringLiteral("REQUEST_CHANGES"), QStringLiteral("See"),
                       {{QStringLiteral("src/a.cpp"), 12, 11, QStringLiteral("RIGHT"), QStringLiteral("Here")}}, [&](const Error& e) {
                           QVERIFY(e.ok());
                           done = true;
                       });
        QTRY_VERIFY(done);
        const QJsonObject review = gh.requestsTo("POST /repos/o/r/pulls/7/reviews").last().json();
        QCOMPARE(review.value(u"event").toString(), QStringLiteral("REQUEST_CHANGES"));
        QCOMPARE(review.value(u"commit_id").toString(), QStringLiteral("abc123"));
        const QJsonObject c = review.value(u"comments").toArray().first().toObject();
        QCOMPARE(c.value(u"line").toInt(), 12);
        QCOMPARE(c.value(u"start_line").toInt(), 11);
        QCOMPARE(c.value(u"side").toString(), QStringLiteral("RIGHT"));

        // GH-08: merge with squash.
        gh.on("PUT /repos/o/r/pulls/7/merge", QJsonObject{{QStringLiteral("merged"), true}, {QStringLiteral("sha"), QStringLiteral("m3rg3")}});
        done = false;
        QString mergeSha;
        s.merge(7, QStringLiteral("squash"), QStringLiteral("Dark mode (#7)"), {}, QStringLiteral("abc123"), [&](const QString& sha, const Error& e) {
            QVERIFY(e.ok());
            mergeSha = sha;
            done = true;
        });
        QTRY_VERIFY(done);
        QCOMPARE(mergeSha, QStringLiteral("m3rg3"));

        // DP-01: the runs of the merge's commit, of a branch, of all; a run's jobs and steps.
        gh.on("GET /repos/o/r/actions/runs", runsJson({runJson(5, QStringLiteral("CI"), QStringLiteral("in_progress"), {}),
                                                       runJson(4, QStringLiteral("Release"), QStringLiteral("completed"), QStringLiteral("success"))}));
        QList<WorkflowRun> runs;
        done = false;
        s.runs(mergeSha, QStringLiteral("ignored"), [&](const QList<WorkflowRun>& r, const Error& e) {
            QVERIFY(e.ok());
            runs = r;
            done = true;
        });
        QTRY_VERIFY(done);
        QCOMPARE(gh.requestsTo("GET /repos/o/r/actions/runs").last().query, QStringLiteral("per_page=30&head_sha=m3rg3"));
        QCOMPARE(runs.size(), 2);
        QCOMPARE(runs[0].id, 5);
        QCOMPARE(runs[0].name, QStringLiteral("CI"));
        QCOMPARE(runs[0].branch, QStringLiteral("develop"));
        QVERIFY(runs[0].active());
        QVERIFY(!runs[1].active());
        QCOMPARE(overallRuns(runs), QStringLiteral("in_progress"));
        done = false;
        s.runs({}, QStringLiteral("feature/x"), [&](const QList<WorkflowRun>&, const Error&) { done = true; });
        QTRY_VERIFY(done);
        QCOMPARE(gh.requestsTo("GET /repos/o/r/actions/runs").last().query, QStringLiteral("per_page=30&branch=feature/x"));
        gh.on("GET /repos/o/r/actions/runs/5/jobs", jobsJson(5));
        QList<WorkflowJob> jobs;
        done = false;
        s.jobs(5, [&](const QList<WorkflowJob>& j, const Error& e) {
            QVERIFY(e.ok());
            jobs = j;
            done = true;
        });
        QTRY_VERIFY(done);
        QCOMPARE(jobs.size(), 2);
        QCOMPARE(jobs[0].name, QStringLiteral("Linux"));
        QCOMPARE(stateOf(jobs[0].status, jobs[0].conclusion), QStringLiteral("success"));
        QCOMPARE(jobs[1].steps.size(), 2);
        QCOMPARE(stateOf(jobs[1].steps[1].status, jobs[1].steps[1].conclusion), QStringLiteral("in_progress"));
        QCOMPARE(duration(jobs[0].started, jobs[0].completed, {}), QStringLiteral("12 min 5 s"));

        // DP-02: the commit's deployments, each with its latest status.
        gh.on("GET /repos/o/r/deployments", QJsonArray{deploymentJson(90, QStringLiteral("production")), deploymentJson(89, QStringLiteral("staging"))});
        gh.on("GET /repos/o/r/deployments/90/statuses",
              QJsonArray{deploymentStatusJson(QStringLiteral("success"), QStringLiteral("https://example.com")), deploymentStatusJson(QStringLiteral("in_progress"))});
        gh.on("GET /repos/o/r/deployments/89/statuses", QJsonArray{});
        QList<Deployment> deployments;
        done = false;
        s.deployments(QStringLiteral("m3rg3"), [&](const QList<Deployment>& d, const Error& e) {
            QVERIFY(e.ok());
            deployments = d;
            done = true;
        });
        QTRY_VERIFY(done);
        QCOMPARE(gh.requestsTo("GET /repos/o/r/deployments").last().query, QStringLiteral("sha=m3rg3&per_page=30"));
        QCOMPARE(deployments.size(), 2);
        QCOMPARE(deployments[0].environment, QStringLiteral("production"));
        QCOMPARE(deployments[0].state, QStringLiteral("success"));  // the latest
        QCOMPARE(deployments[0].environmentUrl, QStringLiteral("https://example.com"));
        QVERIFY(!deployments[0].active());
        QCOMPARE(deployments[1].state, QString());  // no status yet: queued
        QVERIFY(deployments[1].active());
        const QJsonObject merge = gh.requestsTo("PUT /repos/o/r/pulls/7/merge").last().json();
        QCOMPARE(merge.value(u"merge_method").toString(), QStringLiteral("squash"));
        QCOMPARE(merge.value(u"sha").toString(), QStringLiteral("abc123"));

        // DP-04: a job's log, through the redirect GitHub answers with (the token stays at GitHub).
        gh.on("GET /repos/o/r/actions/jobs/51/logs", [&gh](const FakeGitHub::Request&) {
            return FakeGitHub::Answer{302, {}, {{"Location", (gh.url() + QStringLiteral("/storage/51.txt?sig=x")).toUtf8()}}};
        });
        gh.on("GET /storage/51.txt", [](const FakeGitHub::Request&) {
            return FakeGitHub::Answer{200,
                                      "\xEF\xBB\xBF" "2026-12-09T10:00:10.1234567Z ##[group]Run make\r\n"
                                      "2026-12-09T10:00:11.0000000Z \x1B[36;1mmake all\x1B[0m\r\n"
                                      "2026-12-09T10:00:12.0000000Z ##[endgroup]\r\n"
                                      "2026-12-09T10:00:13.0000000Z ##[warning]old flag\r\n"
                                      "2026-12-09T10:00:14.0000000Z ##[error]Process completed with exit code 2.\r\n",
                                      {}};
        });
        QByteArray raw;
        done = false;
        s.jobLog(51, [&](const QByteArray& log, const Error& e) {
            QVERIFY2(e.ok(), qPrintable(e.message));
            raw = log;
            done = true;
        });
        QTRY_VERIFY(done);
        QVERIFY(gh.requestsTo("GET /repos/o/r/actions/jobs/51/logs").last().headers.contains("authorization"));
        QVERIFY(!gh.requestsTo("GET /storage/51.txt").last().headers.contains("authorization"));
        const JobLog log = readableLog(raw);
        QCOMPARE(log.text, QStringLiteral("▸ Run make\nmake all\nWarning: old flag\nError: Process completed with exit code 2."));
        QCOMPARE(log.errorLines, QList<int>{3});
        QVERIFY(!log.cut);
        const JobLog end = readableLog("line one\nline two\nline three\n", 15);
        QVERIFY(end.cut);
        QCOMPARE(end.text, QStringLiteral("line three"));

        // AW-01: the workflows, by name; the runs of one of them.
        gh.on("GET /repos/o/r/actions/workflows", workflowsJson());
        QList<Workflow> workflows;
        done = false;
        s.workflows([&](const QList<Workflow>& w, const Error& e) {
            QVERIFY(e.ok());
            workflows = w;
            done = true;
        });
        QTRY_VERIFY(done);
        QCOMPARE(workflows.size(), 2);
        QCOMPARE(workflows[0].name, QStringLiteral("CI"));
        QVERIFY(workflows[0].enabled());
        QCOMPARE(workflows[1].path, QStringLiteral(".github/workflows/nightly.yml"));
        QVERIFY(!workflows[1].enabled());
        gh.on("GET /repos/o/r/actions/workflows/7/runs", runsJson({runJson(5, QStringLiteral("CI"), QStringLiteral("completed"), QStringLiteral("failure"))}));
        done = false;
        s.runs({}, QStringLiteral("main"), [&](const QList<WorkflowRun>& r, const Error& e) {
            QVERIFY(e.ok());
            QCOMPARE(r.size(), 1);
            done = true;
        }, 7);
        QTRY_VERIFY(done);
        QCOMPARE(gh.requestsTo("GET /repos/o/r/actions/workflows/7/runs").last().query, QStringLiteral("per_page=30&branch=main"));
        // AW-04: an earlier attempt and its jobs.
        QJsonObject first = runJson(5, QStringLiteral("CI"), QStringLiteral("completed"), QStringLiteral("failure"));
        gh.on("GET /repos/o/r/actions/runs/5/attempts/1", first);
        gh.on("GET /repos/o/r/actions/runs/5/attempts/1/jobs", jobsJson(5));
        int got = 0;
        s.run(5, [&](const WorkflowRun& r, const Error& e) {
            QVERIFY(e.ok());
            QCOMPARE(r.id, 5);
            ++got;
        }, 1);
        s.jobs(5, [&](const QList<WorkflowJob>& j, const Error& e) {
            QVERIFY(e.ok());
            QCOMPARE(j.size(), 2);
            ++got;
        }, 1);
        QTRY_COMPARE(got, 2);

        // AW-02, AW-03: all the jobs again, with debug logging; one job again.
        gh.on("POST /repos/o/r/actions/runs/5/rerun", QJsonObject{}, 201);
        gh.on("POST /repos/o/r/actions/jobs/52/rerun", QJsonObject{}, 201);
        got = 0;
        s.rerunAll(5, [&](const Error& e) {
            QVERIFY(e.ok());
            ++got;
        }, true);
        s.rerunJob(52, [&](const Error& e) {
            QVERIFY(e.ok());
            ++got;
        });
        QTRY_COMPARE(got, 2);
        QCOMPARE(gh.requestsTo("POST /repos/o/r/actions/runs/5/rerun").last().json().value(u"enable_debug_logging").toBool(), true);
        QVERIFY(!gh.requestsTo("POST /repos/o/r/actions/jobs/52/rerun").last().json().contains(u"enable_debug_logging"));

        // AW-05: the workflow's file on a branch, the branches, a branch's commit, the order.
        gh.on("GET /repos/o/r/contents/.github/workflows/ci.yml", [](const FakeGitHub::Request& r) {
            const QByteArray text = "on: workflow_dispatch\n";
            return FakeGitHub::Answer{200, QJsonDocument(QJsonObject{{QStringLiteral("content"), QString::fromLatin1(text.toBase64() + "\n")},
                                                                     {QStringLiteral("ref_seen"), r.query}}).toJson(), {}};
        });
        QString file;
        done = false;
        s.fileAt(QStringLiteral(".github/workflows/ci.yml"), QStringLiteral("feature/x"), [&](const QString& t, const Error& e) {
            QVERIFY(e.ok());
            file = t;
            done = true;
        });
        QTRY_VERIFY(done);
        QCOMPARE(file, QStringLiteral("on: workflow_dispatch\n"));
        QCOMPARE(gh.requestsTo("GET /repos/o/r/contents/.github/workflows/ci.yml").last().query, QStringLiteral("ref=feature/x"));
        gh.on("GET /repos/o/r/branches", QJsonArray{QJsonObject{{QStringLiteral("name"), QStringLiteral("main")}},
                                                    QJsonObject{{QStringLiteral("name"), QStringLiteral("develop")}}});
        gh.on("GET /repos/o/r/branches/develop", QJsonObject{{QStringLiteral("commit"), QJsonObject{{QStringLiteral("sha"), QStringLiteral("d3v")}}}});
        gh.on("POST /repos/o/r/actions/workflows/7/dispatches", QJsonObject{}, 204);
        got = 0;
        s.branches([&](const QStringList& b, const Error& e) {
            QVERIFY(e.ok());
            QCOMPARE(b, (QStringList{QStringLiteral("main"), QStringLiteral("develop")}));
            ++got;
        });
        s.branchHead(QStringLiteral("develop"), [&](const QString& sha, const Error& e) {
            QVERIFY(e.ok());
            QCOMPARE(sha, QStringLiteral("d3v"));
            ++got;
        });
        s.dispatch(7, QStringLiteral("develop"), QJsonObject{{QStringLiteral("version"), QStringLiteral("3.9.0")}}, [&](const Error& e) {
            QVERIFY(e.ok());
            ++got;
        });
        QTRY_COMPARE(got, 3);
        const QJsonObject order = gh.requestsTo("POST /repos/o/r/actions/workflows/7/dispatches").last().json();
        QCOMPARE(order.value(u"ref").toString(), QStringLiteral("develop"));
        QCOMPARE(order.value(u"inputs").toObject().value(u"version").toString(), QStringLiteral("3.9.0"));

        // DP-04: the failed jobs again; cancelling.
        gh.on("POST /repos/o/r/actions/runs/5/rerun-failed-jobs", QJsonObject{}, 201);
        gh.on("POST /repos/o/r/actions/runs/5/cancel", QJsonObject{}, 202);
        int answered = 0;
        s.rerunFailed(5, [&](const Error& e) {
            QVERIFY(e.ok());
            ++answered;
        });
        s.cancelRun(5, [&](const Error& e) {
            QVERIFY(e.ok());
            ++answered;
        });
        QTRY_COMPARE(answered, 2);
        QCOMPARE(gh.requestsTo("POST /repos/o/r/actions/runs/5/rerun-failed-jobs").size(), 1);
        QCOMPARE(gh.requestsTo("POST /repos/o/r/actions/runs/5/cancel").size(), 1);
        gh.on("POST /repos/o/r/actions/runs/5/cancel", QJsonObject{{QStringLiteral("message"), QStringLiteral("Cannot cancel a workflow run that is completed.")}}, 409);
        QString why;
        s.cancelRun(5, [&](const Error& e) {
            why = e.message;
            ++answered;
        });
        QTRY_COMPARE(answered, 3);
        QVERIFY2(why.contains(QLatin1String("completed")), qPrintable(why));

        // A token GitHub stops taking: signed out.
        gh.on("GET /repos/o/r/pulls", QJsonObject{{QStringLiteral("message"), QStringLiteral("Bad credentials")}}, 401);
        done = false;
        s.pulls(QStringLiteral("open"), [&](const QList<PullRequest>&, const Error& e) {
            QVERIFY(e.unauthorized());
            done = true;
        });
        QTRY_VERIFY(done);
        QCOMPARE(s.state(), Session::State::SignedOut);
        QVERIFY(!account::known(QStringLiteral("github.com")));
    }
};

QTEST_GUILESS_MAIN(TestGitHub)
#include "tst_github.moc"

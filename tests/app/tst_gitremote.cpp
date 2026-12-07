// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// GT-44: git repositories on a server, run by the server's git through the agent. The "server" is
// this machine, reached through the fake ssh of tst_remote (core/fake-ssh.sh) and this machine's
// agent, as in tst_remotewindow.

#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTreeView>

#include "GitTestRepo.h"
#include "app/SettingsStore.h"
#include "remote/Connection.h"
#include "git/RepositorySet.h"
#include "ui/FileTreeModel.h"
#include "remote/RemotePath.h"
#include "ui/ChangeMarkers.h"
#include <Scintilla.h>
#include "editor/EditorView.h"
#include "ui/DocumentTab.h"
#include "ui/MainWindow.h"
#include "ui/SideBar.h"
#include "ui/StatusBar.h"
#include "ui/git/RepositoryWindow.h"

using namespace Qt::StringLiterals;
using plumacode::remote::Connection;
namespace gitflow = plumacode::gitflow;

namespace {

constexpr int kTimeout = 20000;
const QString kHost = QStringLiteral("git-server");

bool writeFile(const QString& path, const QByteArray& bytes) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
}

QByteArray readFile(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

class Window : public MainWindow {
public:
    QStringList errors;

protected:
    void showError(const QString&, const QString& text) override { errors.append(text); }
};

}  // namespace

class TestGitRemote : public QObject {
    Q_OBJECT

    QTemporaryDir tmp_;

    static QString remote(const QString& path) { return plumacode::remote::join(kHost, path); }

    GitRepository* open(const QString& folder, QString* error = nullptr) {
        GitRepository* found = nullptr;
        bool done = false;
        GitRepository::find(folder, {}, this, [&](GitRepository* r, const QString& e) {
            found = r;
            if (error) *error = e;
            done = true;
        });
        [&] { QTRY_VERIFY_WITH_TIMEOUT(done, kTimeout); }();
        if (found) [&] { QTRY_VERIFY_WITH_TIMEOUT(found->loaded(), kTimeout); }();
        return found;
    }

    // Read again after a change of ours (twice: see tst_gitrepository).
    void settle(GitRepository* repo) {
        for (int i = 0; i < 2; ++i) {
            QSignalSpy spy(repo, &GitRepository::changed);
            repo->refreshNow();
            QTRY_VERIFY_WITH_TIMEOUT(!spy.isEmpty(), kTimeout);
        }
    }

    GitRepository::Outcome run(std::function<void(GitRepository::OutcomeDone)> action) {
        GitRepository::Outcome outcome;
        bool done = false;
        action([&](const GitRepository::Outcome& o) {
            outcome = o;
            done = true;
        });
        [&] { QTRY_VERIFY_WITH_TIMEOUT(done, kTimeout); }();
        return outcome;
    }

    QString act(std::function<void(GitRepository::Done)> action) {
        QString error = QStringLiteral("(not done)");
        bool done = false;
        action([&](bool ok, const QString& e) {
            error = ok ? QString() : (e.isEmpty() ? QStringLiteral("(failed)") : e);
            done = true;
        });
        [&] { QTRY_VERIFY_WITH_TIMEOUT(done, kTimeout); }();
        return error;
    }

private slots:
    void initTestCase() {
        if (!GitTestRepo::available()) QSKIP("git is not installed");
        QVERIFY(tmp_.isValid());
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
        options.agentsDir = agents;
        options.ssh = ssh;
        options.agentDir = tmp_.filePath(QStringLiteral("installed"));
        Connection::setOptions(options);
        const QString settings = QStringLiteral("{\"remote\": {\"ssh\": \"%1\", \"agentDir\": \"%2\"}}")
                                     .arg(ssh, tmp_.filePath(QStringLiteral("installed")));
        QVERIFY(writeFile(SettingsStore::userPath(), settings.toUtf8()));
    }
    void cleanup() { GitRepository::forgetAllForTesting(); }

    // Found from a folder or a file inside it; its paths are the server's.
    void found() {
        GitTestRepo t;
        t.commit(u"src/a.txt"_s, "a\n", u"First"_s);
        QString err;
        GitRepository* repo = open(remote(t.path() + u"/src"_s), &err);
        QVERIFY2(repo, qPrintable(err));
        QVERIFY(repo->isRemote());
        QCOMPARE(repo->root(), remote(QDir(t.path()).canonicalPath()));
        QCOMPARE(repo->name(), u"work"_s);
        QCOMPARE(repo->branch(), u"main"_s);
        QVERIFY(repo->status().files.isEmpty());
        QCOMPARE(repo->runner()->program(), u"git"_s);
        // The same object from a file of it.
        QCOMPARE(open(remote(QDir(t.path()).canonicalPath() + u"/src/a.txt"_s)), repo);
        QCOMPARE(repo->filePath(u"src/a.txt"_s), repo->root() + u"/src/a.txt"_s);
        QCOMPARE(repo->relativePath(repo->root() + u"/src/a.txt"_s), u"src/a.txt"_s);
        QVERIFY(repo->relativePath(remote(u"/elsewhere/a.txt"_s)).isEmpty());
        QVERIFY(repo->relativePath(t.file(u"src/a.txt"_s)).isEmpty());  // a local path is not in it

        // Not a repository; a folder that is not there.
        QTemporaryDir plain;
        QString error;
        QVERIFY(!open(remote(plain.path()), &error));
        QCOMPARE(error, u"The folder is not in a git repository."_s);
        QVERIFY(!open(remote(plain.path() + u"/missing"_s), &error));
        QVERIFY(!error.isEmpty());
    }

    // GT-10..GT-13 on the server: the status, staging, a diff, a commit, the history.
    void stageAndCommit() {
        GitTestRepo t;
        t.commit(u"a.txt"_s, "one\n", u"First"_s);
        GitRepository* repo = open(remote(t.path()));
        QVERIFY(repo);
        t.write(u"a.txt"_s, "one\ntwo\n");
        t.write(u"new.txt"_s, "new\n");
        settle(repo);
        QCOMPARE(repo->status().files.size(), 2);

        GitRepository::FileChanges changes;
        bool done = false;
        for (const auto& f : repo->status().files) {
            if (f.path != u"a.txt") continue;
            repo->changes(f, {}, [&](const GitRepository::FileChanges& c) {
                changes = c;
                done = true;
            });
        }
        QTRY_VERIFY_WITH_TIMEOUT(done, kTimeout);
        QVERIFY2(changes.error.isEmpty(), qPrintable(changes.error));
        QCOMPARE(changes.unstaged.size(), 1);
        QVERIFY(changes.staged.isEmpty());

        QCOMPARE(act([&](auto d) { repo->stage({u"a.txt"_s, u"new.txt"_s}, d); }), QString());
        QCOMPARE(act([&](auto d) { repo->commit(u"Second\n\nWith a body"_s, false, d); }), QString());
        settle(repo);
        QVERIFY(repo->status().files.isEmpty());
        QCOMPARE(t.git({"log", "-1", "--format=%s"}).trimmed(), "Second"_ba);

        // The history, and a file's (followed across renames: it is a file on the server).
        QList<plumacode::gitlog::Commit> commits;
        done = false;
        repo->log({}, [&](const QList<plumacode::gitlog::Commit>& c, const QString&) {
            commits = c;
            done = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(done, kTimeout);
        QCOMPARE(commits.size(), 2);
        t.git({"mv", "a.txt", "b.txt"});
        t.git({"commit", "-q", "-m", "Renamed"});
        GitRepository::LogQuery q;
        q.path = u"b.txt"_s;
        done = false;
        repo->log(q, [&](const QList<plumacode::gitlog::Commit>& c, const QString&) {
            commits = c;
            done = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(done, kTimeout);
        QCOMPARE(commits.size(), 3);

        // Blame, the last commit's message, a file in HEAD.
        QList<plumacode::gitparse::BlameLine> lines;
        done = false;
        repo->blame(u"b.txt"_s, [&](const QList<plumacode::gitparse::BlameLine>& l, const QString&) {
            lines = l;
            done = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(done, kTimeout);
        QCOMPARE(lines.size(), 2);
        QByteArray head;
        done = false;
        repo->headVersion(u"b.txt"_s, [&](const QByteArray& b, bool) {
            head = b;
            done = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(done, kTimeout);
        QCOMPARE(head, "one\ntwo\n"_ba);
    }

    // GT-12: thrown away on the server; new files are deleted there (no trash on a server).
    void discard() {
        GitTestRepo t;
        t.commit(u"a.txt"_s, "one\n", u"First"_s);
        GitRepository* repo = open(remote(t.path()));
        QVERIFY(repo);
        t.write(u"a.txt"_s, "changed\n");
        t.write(u"junk.txt"_s, "junk\n");
        t.write(u"added.txt"_s, "added\n");
        t.git({"add", "added.txt"});
        settle(repo);
        QCOMPARE(repo->status().files.size(), 3);
        QCOMPARE(act([&](auto d) { repo->discard(repo->status().files, d); }), QString());
        settle(repo);
        QVERIFY(repo->status().files.isEmpty());
        QCOMPARE(t.read(u"a.txt"_s), "one\n"_ba);
        QVERIFY(!QFile::exists(t.file(u"junk.txt"_s)));
        QVERIFY(!QFile::exists(t.file(u"added.txt"_s)));
    }

    // GT-41: files kept as objects and put back, through the agent.
    void saveAndRestore() {
        GitTestRepo t;
        t.commit(u"a.txt"_s, "one\n", u"First"_s);
        GitRepository* repo = open(remote(t.path()));
        QVERIFY(repo);
        t.write(u"a.txt"_s, "mine\n");
        QList<GitRepository::SavedFile> saved;
        bool done = false;
        repo->saveFiles({u"a.txt"_s, u"none.txt"_s}, [&](const QList<GitRepository::SavedFile>& s) {
            saved = s;
            done = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(done, kTimeout);
        QCOMPARE(saved.size(), 2);
        t.write(u"a.txt"_s, "gone\n");
        t.write(u"none.txt"_s, "should go\n");
        QCOMPARE(act([&](auto d) { repo->restoreFiles(saved, d); }), QString());
        QCOMPARE(t.read(u"a.txt"_s), "mine\n"_ba);
        QVERIFY(!QFile::exists(t.file(u"none.txt"_s)));
    }

    // GT-40: a merge stopped with conflicts is seen; given up.
    void conflicts() {
        GitTestRepo t;
        t.commit(u"a.txt"_s, "base\n", u"Base"_s);
        t.git({"switch", "-q", "-c", "other"});
        t.commit(u"a.txt"_s, "other\n", u"Other"_s);
        t.git({"switch", "-q", "main"});
        t.commit(u"a.txt"_s, "main\n", u"Main"_s);
        GitRepository* repo = open(remote(t.path()));
        QVERIFY(repo);
        QCOMPARE(repo->operation(), GitRepository::Operation::None);
        GitRepository::Outcome o = run([&](auto d) { repo->run({u"merge"_s, u"other"_s}, d); });
        QVERIFY(!o.ok);
        QVERIFY(o.conflicts);
        settle(repo);
        QCOMPARE(repo->operation(), GitRepository::Operation::Merge);
        QVERIFY(repo->merging());
        o = run([&](auto d) { repo->abortOperation(d); });
        QVERIFY2(o.ok, qPrintable(o.message));
        settle(repo);
        QCOMPARE(repo->operation(), GitRepository::Operation::None);
        QCOMPARE(t.read(u"a.txt"_s), "main\n"_ba);
    }

    // GT-22: git-flow's state is kept in the server's git folder.
    void flowConflict() {
        GitTestRepo t;
        t.commit(u"a.txt"_s, "base\n", u"Base"_s);
        GitRepository* repo = open(remote(t.path()));
        QVERIFY(repo);
        gitflow::Config c;
        c.production = u"main"_s;
        c.development = u"develop"_s;
        GitRepository::Outcome o = run([&](auto d) { repo->flowInit(c, d); });
        QVERIFY2(o.ok, qPrintable(o.message));
        settle(repo);
        QCOMPARE(repo->branch(), u"develop"_s);
        o = run([&](auto d) { repo->flowStart(gitflow::Kind::Feature, u"clash"_s, d); });
        QVERIFY2(o.ok, qPrintable(o.message));
        t.commit(u"a.txt"_s, "feature\n", u"Feature's a"_s);
        t.git({"switch", "-q", "develop"});
        t.commit(u"a.txt"_s, "develop\n", u"Develop's a"_s);
        t.git({"switch", "-q", "feature/clash"});
        settle(repo);
        o = run([&](auto d) { repo->flowFinish(gitflow::Kind::Feature, u"clash"_s, {}, d); });
        QVERIFY(o.conflicts);
        QCOMPARE(repo->flowStopped(), u"Finish feature clash"_s);
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(QDir(t.path()).filePath(u".git/plumacode-flow"_s)), kTimeout);
        // Read back from the server by a repository found again.
        GitRepository::forgetAllForTesting();
        repo = open(remote(t.path()));
        QVERIFY(repo);
        QCOMPARE(repo->flowStopped(), u"Finish feature clash"_s);
        QVERIFY(repo->merging());
        t.write(u"a.txt"_s, "both\n");
        t.git({"add", "a.txt"});
        settle(repo);
        o = run([&](auto d) { repo->flowContinue(d); });
        QVERIFY2(o.ok, qPrintable(o.message));
        QVERIFY(repo->flowStopped().isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(!QFile::exists(QDir(t.path()).filePath(u".git/plumacode-flow"_s)), kTimeout);
        QCOMPARE(t.git({"show", "develop:a.txt"}), "both\n"_ba);
    }

    // GT-14: fetch, pull and push from the server, to a remote the server reaches.
    void remotes() {
        GitTestRepo t;
        t.commit(u"a.txt"_s, "one\n", u"First"_s);
        const QString bare = t.addRemote({u"main"_s});
        const QString other = t.clone(bare, u"other"_s);
        GitRepository* repo = open(remote(t.path()));
        QVERIFY(repo);
        QCOMPARE(repo->remotes(), QStringList{u"origin"_s});
        // Someone else pushes; fetched and pulled here.
        QVERIFY(writeFile(other + u"/b.txt"_s, "b\n"));
        t.git({"add", "b.txt"}, other);
        t.git({"commit", "-q", "-m", "Theirs"}, other);
        t.git({"push", "-q"}, other);
        QStringList progress;
        GitRepository::Outcome o = run([&](auto d) { repo->fetch(true, d, [&](const QString& l) { progress << l; }); });
        QVERIFY2(o.ok, qPrintable(o.message));
        settle(repo);
        QCOMPARE(repo->status().behind, 1);
        o = run([&](auto d) { repo->pull(false, false, d); });
        QVERIFY2(o.ok, qPrintable(o.message));
        QCOMPARE(t.read(u"b.txt"_s), "b\n"_ba);
        // Ours, pushed.
        t.commit(u"c.txt"_s, "c\n", u"Mine"_s);
        settle(repo);
        o = run([&](auto d) { repo->push(d); });
        QVERIFY2(o.ok, qPrintable(o.message));
        QCOMPARE(t.git({"log", "-1", "--format=%s", "main"}, bare).trimmed(), "Mine"_ba);
    }

    // A slow command, cancelled: the agent stops git on the server.
    void cancelled() {
        GitTestRepo t;
        t.commit(u"a.txt"_s, "one\n", u"First"_s);
        GitRepository* repo = open(remote(t.path()));
        QVERIFY(repo);
        GitRunner::Result result;
        bool done = false;
        repo->runner()->write({u"-c"_s, u"alias.slow=!sleep 30"_s, u"slow"_s}, [&](const GitRunner::Result& r) {
            result = r;
            done = true;
        });
        QTest::qWait(500);
        QElapsedTimer timer;
        timer.start();
        repo->runner()->cancel();
        QTRY_VERIFY_WITH_TIMEOUT(done, kTimeout);
        QVERIFY(result.cancelled);
        QVERIFY(!result.ok());
        QVERIFY(timer.elapsed() < 10000);
    }

    // The editor's window on a server folder: the branch in the status bar, and Git → Open
    // Repository opens the repository window.
    void window() {
        GitTestRepo t;
        t.commit(u"a.txt"_s, "one\n", u"First"_s);
        Window w;
        w.show();
        QVERIFY(w.openFolder(remote(t.path())));
        QTRY_VERIFY_WITH_TIMEOUT(w.statusBarWidget()->branchText().contains(u"main"_s), kTimeout);
        w.openRepository();
        GitRepository* repo = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((repo = GitRepository::at(remote(QDir(t.path()).canonicalPath()))) != nullptr, kTimeout);
        QTRY_VERIFY_WITH_TIMEOUT(RepositoryWindow::of(repo) != nullptr, kTimeout);
        QVERIFY2(w.errors.isEmpty(), qPrintable(w.errors.join(u'\n')));
        RepositoryWindow* window = RepositoryWindow::of(repo);
        window->setAttribute(Qt::WA_DeleteOnClose, false);
        window->close();
        delete window;
    }

    // DG-11, DG-12 on a server: a file's marks against its version in the index, and the
    // tree's letters, from the server's git.
    void marks() {
        GitTestRepo t;
        t.commit(u"a.txt"_s, "one\ntwo\nthree\n"_ba, u"First"_s);
        t.commit(u"same.txt"_s, "same\n"_ba, u"Second"_s);
        t.write(u"a.txt"_s, "one\nTWO\nthree\n");
        t.write(u"new.txt"_s, "new\n");
        const QString root = QDir(t.path()).canonicalPath();
        Window w;
        w.show();
        QVERIFY(w.openFolder(remote(root)));
        QAbstractItemModel* model = w.sideBar()->tree()->model();
        auto shown = [&](const QString& relative) {
            const QModelIndex index = w.sideBar()->indexOf(remote(root + u'/' + relative));
            return index.isValid() ? model->data(index).toString() : QString();
        };
        QTRY_COMPARE_WITH_TIMEOUT(shown(u"new.txt"_s), u"new.txt  U"_s, kTimeout);
        QTRY_COMPARE_WITH_TIMEOUT(shown(u"a.txt"_s), u"a.txt  M"_s, kTimeout);
        QCOMPARE(shown(u"same.txt"_s), u"same.txt"_s);

        // The changed line, against the index (the file as saved has it already).
        QVERIFY(w.openFile(remote(root + u"/a.txt"_s)));
        DocumentTab* tab = w.currentDocument();
        QVERIFY(tab);
        QTRY_COMPARE_WITH_TIMEOUT(tab->changeMarkers()->base(), ChangeMarkers::Base::Git, kTimeout);
        QTRY_COMPARE_WITH_TIMEOUT(tab->changeMarkers()->changes().size(), 1, kTimeout);
        // GT-45: who changed the caret's line, from the server's git: line 2 is not committed.
        auto* bar = w.findChild<StatusBar*>();
        QTRY_VERIFY_WITH_TIMEOUT(bar->blameText().startsWith(u"Test ("_s), kTimeout);
        tab->editor()->send(SCI_GOTOLINE, 1);
        QTRY_COMPARE_WITH_TIMEOUT(bar->blameText(), u"Not Committed Yet"_s, kTimeout);
        // Typed and not saved: blamed with the editor's text (sent to git on the server).
        tab->editor()->send(SCI_INSERTTEXT, 0, reinterpret_cast<sptr_t>("zero\n"));
        tab->editor()->send(SCI_GOTOLINE, 1);
        QTRY_VERIFY2_WITH_TIMEOUT(bar->blameText().startsWith(u"Test ("_s), qPrintable(bar->blameText()), kTimeout);
        tab->editor()->send(SCI_UNDO);
        // Not followed by git: no marks.
        QVERIFY(w.openFile(remote(root + u"/new.txt"_s)));
        QTRY_COMPARE_WITH_TIMEOUT(w.currentDocument()->changeMarkers()->base(), ChangeMarkers::Base::None, kTimeout);

        // Staged in the terminal: the marks and the letters follow.
        t.git({"add", "a.txt", "new.txt"});
        t.git({"commit", "-q", "-m", "Third"});
        QTRY_COMPARE_WITH_TIMEOUT(shown(u"new.txt"_s), u"new.txt"_s, kTimeout);
        QCOMPARE(shown(u"a.txt"_s), u"a.txt"_s);
        QTRY_COMPARE_WITH_TIMEOUT(tab->changeMarkers()->changes().size(), 0, kTimeout);
    }

    // MR-01..MR-04: a folder of projects on a server: found through the agent, the current
    // document's in the status bar, each one's branch and changes in the tree.
    void severalRepositories() {
        GitTestRepo a;
        a.commit(u"a.txt"_s, "one\n"_ba, u"First"_s);
        a.write(u"a.txt"_s, "changed\n");
        GitTestRepo b;
        b.commit(u"b.txt"_s, "one\n"_ba, u"First"_s);
        b.git({"switch", "-q", "-c", "dev"});
        // Both under one folder that is not a repository.
        QTemporaryDir holder;
        const QString root = QDir(holder.path()).canonicalPath();
        auto move = [&](const QString& from, const QString& to) { return QDir().rename(QDir(from).canonicalPath(), root + u'/' + to); };
        QVERIFY(move(a.path(), u"proj-a"_s));
        QVERIFY(move(b.path(), u"proj-b"_s));
        Window w;
        w.show();
        QVERIFY(w.openFolder(remote(root)));
        RepositorySet* set = w.repositories();
        QTRY_VERIFY_WITH_TIMEOUT(set && !set->searching() && set->entries().size() == 2, kTimeout);
        QVERIFY(set->several());
        for (GitRepository* r : set->repositories()) QTRY_VERIFY_WITH_TIMEOUT(r->loaded(), kTimeout);
        QVERIFY(w.openFile(remote(root + u"/proj-b/b.txt"_s)));
        QTRY_COMPARE_WITH_TIMEOUT(w.statusBarWidget()->branchText(), u"⎇ proj-b: dev"_s, kTimeout);
        QVERIFY(w.openFile(remote(root + u"/proj-a/a.txt"_s)));
        QTRY_COMPARE_WITH_TIMEOUT(w.statusBarWidget()->branchText(), u"⎇ proj-a: main ●"_s, kTimeout);
        SideBar* side = w.sideBar();
        QAbstractItemModel* model = side->tree()->model();
        QTRY_COMPARE_WITH_TIMEOUT(model->data(side->indexOf(remote(root + u"/proj-b"_s)), FileTreeModel::BranchRole).toString(), u"dev"_s,
                                  kTimeout);
        side->reveal(remote(root + u"/proj-a/a.txt"_s));
        QTRY_COMPARE_WITH_TIMEOUT(model->data(side->indexOf(remote(root + u"/proj-a/a.txt"_s))).toString(), u"a.txt  M"_s, kTimeout);
        // Moved back for the GitTestRepos to clean up.
        QVERIFY(QDir().rename(root + u"/proj-a"_s, a.path()));
        QVERIFY(QDir().rename(root + u"/proj-b"_s, b.path()));
    }

    // Outside a repository, a file on a server is compared with the file as saved.
    void marksOutsideARepository() {
        QTemporaryDir plain;
        QVERIFY(writeFile(plain.path() + u"/b.txt"_s, "b\n"));
        Window w;
        QVERIFY(w.openFile(remote(QDir(plain.path()).canonicalPath() + u"/b.txt"_s)));
        QTRY_COMPARE_WITH_TIMEOUT(w.currentDocument()->changeMarkers()->base(), ChangeMarkers::Base::Saved, kTimeout);
    }
};

QTEST_MAIN(TestGitRemote)
#include "tst_gitremote.moc"

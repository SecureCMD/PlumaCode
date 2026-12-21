// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// MR-01..MR-04: a folder of projects, each with its own git repository: they are found a few
// levels down, the status bar shows the current document's, Git → Open Repository lists them,
// and the side bar shows each one's branch and changes.

#include <QApplication>
#include <QLineEdit>
#include <QListView>
#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTreeView>

#include "GitTestRepo.h"
#include "app/SettingsStore.h"
#include "git/GitRepository.h"
#include "git/GitRunner.h"
#include "git/RepositorySet.h"
#include "ui/CommandRegistry.h"
#include "ui/DocumentTab.h"
#include "ui/FileTreeModel.h"
#include "ui/MainWindow.h"
#include "ui/QuickPanel.h"
#include "ui/SideBar.h"
#include "ui/StatusBar.h"
#include "ui/git/RepositoryWindow.h"
#include "ui/git/RepositoriesPanel.h"

#include <QLabel>
#include <QTimer>
#include <QPushButton>
#include <QTreeWidget>

using namespace Qt::StringLiterals;

namespace {

constexpr int kTimeout = 15000;

bool writeFile(const QString& path, const QByteArray& bytes) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
}

bool git(const QString& dir, const QStringList& args) {
    QProcess p;
    p.setWorkingDirectory(dir);
    p.start(u"git"_s, args);
    const bool finished = p.waitForFinished(30000);
    const bool ok = finished && p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0;
    if (!ok)
        qWarning("git %s: %s (%s, exit code %d) %s", qPrintable(args.join(u' ')), finished ? "finished" : "did not finish",
                 p.exitStatus() == QProcess::NormalExit ? "normal exit" : "crashed", p.exitCode(), p.readAllStandardError().constData());
    return ok;
}

// A repository at `dir` with one commit of `file`, on `branch`.
bool makeRepository(const QString& dir, const QString& branch, const QString& file = u"readme.txt"_s) {
    QDir().mkpath(dir);
    return git(dir, {u"init"_s, u"-q"_s, u"-b"_s, branch}) && git(dir, {u"config"_s, u"user.name"_s, u"Test"_s})
           && git(dir, {u"config"_s, u"user.email"_s, u"test@example.com"_s}) && git(dir, {u"config"_s, u"commit.gpgsign"_s, u"false"_s})
           && git(dir, {u"config"_s, u"core.autocrlf"_s, u"false"_s}) && writeFile(dir + u'/' + file, "one\n")
           && git(dir, {u"add"_s, u"--"_s, file}) && git(dir, {u"commit"_s, u"-q"_s, u"-m"_s, u"First"_s});
}

// Saves what `widget` shows when PLUMACODE_SHOTS names a folder (to look at it by eye).
void shot(QWidget* widget, const QString& name) {
    const QString dir = qEnvironmentVariable("PLUMACODE_SHOTS");
    if (!dir.isEmpty()) widget->grab().save(QDir(dir).filePath(name + u".png"_s));
}

class Window : public MainWindow {
public:
    QStringList errors;

protected:
    void showError(const QString&, const QString& text) override { errors.append(text); }
};

}  // namespace

class TestMultiRepo : public QObject {
    Q_OBJECT

    QStringList scan(const QString& folder, const RepositorySet::Options& options) {
        QStringList found;
        bool done = false;
        RepositorySet::scan(folder, options, this, [&](const QStringList& roots) {
            found = roots;
            done = true;
        });
        [&] { QTRY_VERIFY_WITH_TIMEOUT(done, kTimeout); }();
        return found;
    }

private slots:
    void initTestCase() {
        if (!GitTestRepo::available()) QSKIP("git is not installed");
        GitRepository::setTrashForTesting(false);
    }
    void cleanup() { GitRepository::forgetAllForTesting(); }

    // MR-01: down to the depth asked, not inside those found, nor in hidden folders,
    // dependencies or the settings' excluded folders. A worktree's .git file counts.
    void scanFindsTheProjects() {
        QTemporaryDir tmp;
        const QString root = tmp.path();
        for (const char* dir : {"a", "group/b", "one/two/three/c", "a/inner", "node_modules/dep", ".cache/x", "build/out", "w"})
            QVERIFY(QDir().mkpath(root + u'/' + QLatin1String(dir) + u"/.git"_s));
        QVERIFY(QDir(root + u"/w"_s).rmdir(u".git"_s));
        QVERIFY(writeFile(root + u"/w/.git"_s, "gitdir: /elsewhere\n"));
        QVERIFY(writeFile(root + u"/plain/file.txt"_s, "x\n"));

        RepositorySet::Options options;
        options.folderExcludes = {u"build"_s};
        QCOMPARE(scan(root, options), (QStringList{root + u"/a"_s, root + u"/group/b"_s, root + u"/w"_s}));
        options.depth = 4;
        QCOMPARE(scan(root, options), (QStringList{root + u"/a"_s, root + u"/group/b"_s, root + u"/one/two/three/c"_s, root + u"/w"_s}));
        options.depth = 1;
        QCOMPARE(scan(root, options), (QStringList{root + u"/a"_s, root + u"/w"_s}));
        options.depth = 3;
        options.max = 2;
        QCOMPARE(scan(root, options).size(), 2);
        options.max = 200;
        options.folderExcludes.clear();
        QVERIFY(scan(root, options).contains(root + u"/build/out"_s));
    }

    // MR-01: a repository's own folder is that one alone; a folder of projects has each of them,
    // and the one it is in, if any.
    void setOfAFolder() {
        QTemporaryDir tmp;
        const QString root = QDir(tmp.path()).canonicalPath();
        QVERIFY(makeRepository(root + u"/proj-a"_s, u"main"_s));
        QVERIFY(makeRepository(root + u"/group/proj-b"_s, u"dev"_s));
        QVERIFY(makeRepository(root + u"/proj-a/vendor/lib"_s, u"main"_s));  // inside one: its business

        RepositorySet set;
        set.setFolder(root, {}, {});
        QTRY_VERIFY_WITH_TIMEOUT(!set.searching(), kTimeout);
        QVERIFY(set.several());
        QCOMPARE(set.entries().size(), 2);
        QCOMPARE(set.entries().at(0).path, root + u"/group/proj-b"_s);
        QCOMPARE(set.entries().at(1).path, root + u"/proj-a"_s);
        GitRepository* a = set.entries().at(1).repository;
        QVERIFY(a);
        QCOMPARE(set.repositoryOf(root + u"/proj-a/readme.txt"_s), a);
        QCOMPARE(set.repositoryOf(root + u"/proj-a"_s), a);
        QCOMPARE(set.repositoryOf(root + u"/proj-ab/x.txt"_s), nullptr);
        QCOMPARE(set.repositoryOf(root + u"/loose.txt"_s), nullptr);
        QCOMPARE(set.pathOf(a), root + u"/proj-a"_s);

        // A project cloned in later.
        QVERIFY(makeRepository(root + u"/proj-c"_s, u"main"_s));
        QSignalSpy spy(&set, &RepositorySet::changed);
        set.rescan();
        QTRY_VERIFY_WITH_TIMEOUT(set.entries().size() == 3 && !set.searching(), kTimeout);
        // And one removed.
        QVERIFY(QDir(root + u"/group"_s).removeRecursively());
        set.rescan();
        QTRY_VERIFY_WITH_TIMEOUT(set.entries().size() == 2 && !set.searching(), kTimeout);

        // A repository's own folder: just it.
        RepositorySet own;
        own.setFolder(root + u"/proj-a"_s, {}, {});
        QTRY_VERIFY_WITH_TIMEOUT(!own.searching() && own.entries().size() == 1, kTimeout);
        QVERIFY(!own.several());
        QCOMPARE(own.repositories().first(), a);

        // A folder inside a repository, with a project of its own below it.
        RepositorySet inside;
        QVERIFY(QDir().mkpath(root + u"/proj-a/sub/deeper"_s));
        QVERIFY(makeRepository(root + u"/proj-a/sub/deeper/own"_s, u"main"_s));
        inside.setFolder(root + u"/proj-a/sub"_s, {}, {});
        QTRY_VERIFY_WITH_TIMEOUT(!inside.searching() && inside.entries().size() == 2, kTimeout);
        QVERIFY(inside.several());
        QCOMPARE(inside.entries().first().repository, a);
        QCOMPARE(inside.repositoryOf(root + u"/proj-a/sub/x.txt"_s), a);
        QVERIFY(inside.repositoryOf(root + u"/proj-a/sub/deeper/own/readme.txt"_s) != a);

        // None looked for with depth 0.
        RepositorySet none;
        RepositorySet::Options flat;
        flat.depth = 0;
        none.setFolder(root, {}, flat);
        QTRY_VERIFY_WITH_TIMEOUT(!none.searching(), kTimeout);
        QVERIFY(none.several());
        QVERIFY(none.entries().isEmpty());
    }

    // QA-02: a repository goes once nothing holds it (its watchers with it): the set that found
    // it letting it go, a window holding it too, the same folder read again keeping it.
    void repositoriesGo() {
        QTemporaryDir tmp;
        const QString root = QDir(tmp.path()).canonicalPath();
        QVERIFY(makeRepository(root + u"/proj-a"_s, u"main"_s));
        QVERIFY(makeRepository(root + u"/proj-b"_s, u"main"_s));
        auto set = std::make_unique<RepositorySet>();
        set->setFolder(root, {}, {});
        QTRY_VERIFY_WITH_TIMEOUT(!set->searching() && set->entries().size() == 2, kTimeout);
        QPointer<GitRepository> a = set->entries().at(0).repository;
        QPointer<GitRepository> b = set->entries().at(1).repository;
        QVERIFY(a && b);
        QCOMPARE(a->holders(), 1);
        // The same folder again: they stay, the same ones.
        set->setFolder(root, {}, {});
        QTRY_VERIFY_WITH_TIMEOUT(!set->searching() && set->entries().size() == 2, kTimeout);
        QTest::qWait(20);
        QVERIFY(a && b);
        QCOMPARE(set->entries().at(0).repository.data(), a.data());
        // One held by someone else too: it stays when the set goes; the other goes.
        QObject window;
        a->hold(&window);
        set.reset();
        QTRY_VERIFY(!b);
        QVERIFY(a);
        QVERIFY(!GitRepository::at(root + u"/proj-b"_s));
        QCOMPARE(GitRepository::at(root + u"/proj-a"_s), a.data());
        a->release(&window);
        QTRY_VERIFY(!a);
        QVERIFY(!GitRepository::at(root + u"/proj-a"_s));
        // Found again: a new one.
        RepositorySet again;
        again.setFolder(root, {}, {});
        QTRY_VERIFY_WITH_TIMEOUT(!again.searching() && again.entries().size() == 2, kTimeout);
    }

    // MR-02..MR-04 in the window.
    void window() {
        QTemporaryDir tmp;
        const QString root = QDir(tmp.path()).canonicalPath();
        QVERIFY(makeRepository(root + u"/proj-a"_s, u"main"_s));
        QVERIFY(makeRepository(root + u"/proj-b"_s, u"dev"_s));
        QVERIFY(writeFile(root + u"/proj-a/readme.txt"_s, "changed\n"));
        QVERIFY(writeFile(root + u"/notes.txt"_s, "not in any\n"));

        Window w;
        w.show();
        QVERIFY(w.openFolder(root));
        RepositorySet* set = w.repositories();
        QVERIFY(set);
        QTRY_VERIFY_WITH_TIMEOUT(!set->searching() && set->entries().size() == 2, kTimeout);
        for (GitRepository* r : set->repositories()) QTRY_VERIFY_WITH_TIMEOUT(r->loaded(), kTimeout);

        // MR-02: the current document's, in the status bar with its name.
        StatusBar* bar = w.statusBarWidget();
        QVERIFY(w.openFile(root + u"/proj-b/readme.txt"_s));
        QTRY_COMPARE_WITH_TIMEOUT(bar->branchText(), u"⎇ proj-b: dev"_s, kTimeout);
        QVERIFY(w.openFile(root + u"/proj-a/readme.txt"_s));
        QTRY_COMPARE_WITH_TIMEOUT(bar->branchText(), u"⎇ proj-a: main ●"_s, kTimeout);
        GitRepository* a = w.repository();
        QVERIFY(a);
        // A document in none: the last one stays.
        QVERIFY(w.openFile(root + u"/notes.txt"_s));
        QTest::qWait(100);
        QCOMPARE(w.repository(), a);

        // MR-04: each one's branch beside its folder, and its changes.
        SideBar* side = w.sideBar();
        QAbstractItemModel* model = side->tree()->model();
        QTRY_VERIFY_WITH_TIMEOUT(side->indexOf(root + u"/proj-b"_s).isValid(), kTimeout);
        QTRY_COMPARE_WITH_TIMEOUT(model->data(side->indexOf(root + u"/proj-b"_s), FileTreeModel::BranchRole).toString(), u"dev"_s, kTimeout);
        QCOMPARE(model->data(side->indexOf(root + u"/proj-a"_s), FileTreeModel::BranchRole).toString(), u"main"_s);
        QVERIFY(!model->data(side->indexOf(root + u"/notes.txt"_s), FileTreeModel::BranchRole).isValid());
        side->reveal(root + u"/proj-a/readme.txt"_s);
        QTRY_COMPARE_WITH_TIMEOUT(model->data(side->indexOf(root + u"/proj-a/readme.txt"_s)).toString(), u"readme.txt  M"_s, kTimeout);
        QVERIFY(side->inRepository(root + u"/proj-b/readme.txt"_s));
        QVERIFY(!side->inRepository(root + u"/notes.txt"_s));

        // A branch switched in the terminal: the tree follows.
        QVERIFY(git(root + u"/proj-b"_s, {u"switch"_s, u"-q"_s, u"-c"_s, u"feature/x"_s}));
        QTRY_COMPARE_WITH_TIMEOUT(model->data(side->indexOf(root + u"/proj-b"_s), FileTreeModel::BranchRole).toString(), u"feature/x"_s,
                                  kTimeout);

        // QA-02: once things settle, nothing reads the repositories again by itself (reading the
        // status refreshed the current repository, which said it changed, which read the status
        // again, every 400 ms without end).
        QTest::qWait(1500);
        int reads = 0;
        connect(a, &GitRepository::changed, this, [&reads] { ++reads; });
        QTest::qWait(2500);
        QVERIFY2(reads <= 1, qPrintable(QString::number(reads)));

        shot(&w, u"multirepo-tree"_s);

        // MR-03: Git → Open Repository lists them, the current one first.
        w.commands().action(u"open_repository"_s)->trigger();
        QuickPanel* panel = nullptr;
        QTRY_VERIFY((panel = w.findChild<QuickPanel*>()) && panel->isOpen());
        shot(&w, u"multirepo-picker"_s);
        const QList<QuickPanel::Item> shown = panel->shown();
        QCOMPARE(shown.size(), 2);
        QCOMPARE(shown.first().text, u"proj-a"_s);
        QVERIFY2(shown.first().detail.startsWith(u"⎇ main ●"_s), qPrintable(shown.first().detail));
        QCOMPARE(shown.last().detail, u"⎇ feature/x"_s);
        QTest::keyClick(panel->field(), Qt::Key_Return);
        RepositoryWindow* opened = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((opened = RepositoryWindow::of(a)) && opened->isVisible(), kTimeout);
        opened->close();
        QVERIFY(w.errors.isEmpty());
    }

    // MR-05: the view of them all: each one's state, Fetch All and Pull All.
    void overview() {
        QTemporaryDir tmp;
        const QString root = QDir(tmp.path()).canonicalPath() + u"/projects"_s;
        const QString remotes = QDir(tmp.path()).canonicalPath() + u"/remotes"_s;
        // a and c follow a remote that has a commit more; c has a change in the way; b has no remote.
        for (const QString& name : {u"a"_s, u"c"_s}) {
            const QString bare = remotes + u'/' + name + u".git"_s;
            QVERIFY(QDir().mkpath(bare));
            QVERIFY(git(bare, {u"init"_s, u"-q"_s, u"--bare"_s, u"-b"_s, u"main"_s}));
            QVERIFY(makeRepository(root + u'/' + name, u"main"_s));
            QVERIFY(git(root + u'/' + name, {u"remote"_s, u"add"_s, u"origin"_s, bare}));
            QVERIFY(git(root + u'/' + name, {u"push"_s, u"-q"_s, u"-u"_s, u"origin"_s, u"main"_s}));
            const QString other = tmp.path() + u"/other-"_s + name;
            QVERIFY(git(tmp.path(), {u"clone"_s, u"-q"_s, bare, other}));
            QVERIFY(git(other, {u"config"_s, u"user.name"_s, u"Other"_s}) && git(other, {u"config"_s, u"user.email"_s, u"o@example.com"_s}));
            QVERIFY(git(other, {u"config"_s, u"commit.gpgsign"_s, u"false"_s}));
            QVERIFY(writeFile(other + u"/readme.txt"_s, "one\ntwo\n"));
            QVERIFY(git(other, {u"commit"_s, u"-q"_s, u"-am"_s, u"Second"_s}) && git(other, {u"push"_s, u"-q"_s}));
        }
        QVERIFY(writeFile(root + u"/c/readme.txt"_s, "mine\n"));
        QVERIFY(makeRepository(root + u"/b"_s, u"main"_s));

        Window w;
        w.show();
        QVERIFY(w.openFolder(root));
        QTRY_VERIFY_WITH_TIMEOUT(!w.repositories()->searching() && w.repositories()->entries().size() == 3, kTimeout);
        for (GitRepository* r : w.repositories()->repositories()) QTRY_VERIFY_WITH_TIMEOUT(r->loaded(), kTimeout);
        w.commands().action(u"show_repositories"_s)->trigger();
        RepositoriesPanel* panel = w.repositoriesPanel();
        QTRY_VERIFY(panel->isVisible());
        QTreeWidget* list = panel->list();
        QCOMPARE(list->topLevelItemCount(), 3);
        auto row = [&](const QString& name) {
            for (int i = 0; i < list->topLevelItemCount(); ++i)
                if (list->topLevelItem(i)->text(RepositoriesPanel::Name) == name) return list->topLevelItem(i);
            return static_cast<QTreeWidgetItem*>(nullptr);
        };
        QVERIFY(row(u"a"_s) && row(u"b"_s) && row(u"c"_s));
        QCOMPARE(row(u"a"_s)->text(RepositoriesPanel::Branch), u"main"_s);
        QTRY_COMPARE_WITH_TIMEOUT(row(u"c"_s)->text(RepositoriesPanel::State), u"● 1"_s, kTimeout);
        QCOMPARE(row(u"a"_s)->text(RepositoriesPanel::State), QString());

        // Fetch All: how far behind each one is.
        panel->fetchButton()->click();
        QVERIFY(!panel->fetchButton()->isEnabled());
        QTRY_VERIFY_WITH_TIMEOUT(!panel->busy(), kTimeout);
        QTRY_COMPARE_WITH_TIMEOUT(row(u"a"_s)->text(RepositoriesPanel::State), u"↓1"_s, kTimeout);
        QTRY_COMPARE_WITH_TIMEOUT(row(u"c"_s)->text(RepositoriesPanel::State), u"● 1  ↓1"_s, kTimeout);
        QCOMPARE(panel->summary()->text(), u"2 repositories fetched."_s);
        shot(&w, u"multirepo-overview"_s);

        // Pull All: a is brought up to date; c's change is in the way, and it says so.
        panel->pullButton()->click();
        QTRY_VERIFY_WITH_TIMEOUT(!panel->busy(), kTimeout);
        QTRY_COMPARE_WITH_TIMEOUT(row(u"a"_s)->text(RepositoriesPanel::State), QString(), kTimeout);
        QVERIFY2(row(u"c"_s)->text(RepositoriesPanel::State).startsWith(u"⚠"_s), qPrintable(row(u"c"_s)->text(RepositoriesPanel::State)));
        QCOMPARE(panel->summary()->text(), u"1 repository pulled. This one could not be: c."_s);
        QFile pulled(root + u"/a/readme.txt"_s);
        QVERIFY(pulled.open(QIODevice::ReadOnly));
        QCOMPARE(pulled.readAll(), "one\ntwo\n");
        shot(&w, u"multirepo-pulled"_s);

        // Enter opens the one chosen in its window.
        list->setCurrentItem(row(u"b"_s));
        QTest::keyClick(list, Qt::Key_Return);
        RepositoryWindow* opened = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((opened = RepositoryWindow::of(w.repositories()->repositoryOf(root + u"/b/readme.txt"_s))) && opened->isVisible(),
                                 kTimeout);
        opened->close();
    }

    // MR-03: none found says so.
    // RM-05: a folder of 12 projects, opened and read again at once: git's reads wait their turn
    // (it took over 300 files open; macOS gives a program from the Dock 256), and none is left.
    void fewFilesOpenAtOnce() {
#if defined(Q_OS_WIN)
        QSKIP("counts the files in /dev/fd");
#else
        auto count = [] { return int(QDir(u"/dev/fd"_s).entryList(QDir::AllEntries | QDir::System | QDir::NoDotAndDotDot).size()); };
        QTemporaryDir tmp;
        const QString root = QDir(tmp.path()).canonicalPath();
        for (int i = 0; i < 12; ++i) QVERIFY(makeRepository(root + u"/proj-%1"_s.arg(i), u"main"_s));
        const int before = count();
        int peak = 0, reads = 0;
        QTimer probe;
        QObject::connect(&probe, &QTimer::timeout, [&] {
            peak = std::max(peak, count());
            reads = std::max(reads, GitRunner::readsRunning());
        });
        probe.start(2);
        Window w;
        w.show();
        QVERIFY(w.openFolder(root));
        RepositorySet* set = w.repositories();
        QTRY_VERIFY_WITH_TIMEOUT(!set->searching() && set->entries().size() == 12, kTimeout);
        for (GitRepository* r : set->repositories()) QTRY_VERIFY_WITH_TIMEOUT(r->loaded(), kTimeout);
        for (GitRepository* r : set->repositories()) r->refreshNow();
        QTRY_VERIFY_WITH_TIMEOUT(GitRunner::readsRunning() == 0 && GitRunner::readsWaiting() == 0, kTimeout);
        probe.stop();
        QVERIFY2(reads <= 8, qPrintable(u"%1 reads at once"_s.arg(reads)));
        QVERIFY2(peak - before < 150, qPrintable(u"%1 files open at most, %2 before"_s.arg(peak).arg(before)));
#endif
    }

    // A runner destroyed with reads running and one waiting: the waiting one must not start on
    // the way out. Its folder is gone, so it would fail at once and its callback would run on
    // an owner half destroyed (heap corruption in tst_multirepo on macOS).
    void runnerDestroyedWithReadsWaiting() {
#if defined(Q_OS_WIN)
        QSKIP("the slow git is a shell script");
#else
        QTemporaryDir tmp;
        const QString slow = tmp.filePath(u"slow-git"_s);
        QVERIFY(writeFile(slow, "#!/bin/sh\nsleep 10\n"));
        QVERIFY(QFile::setPermissions(slow, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        const QString work = tmp.filePath(u"work"_s);
        QVERIFY(QDir().mkpath(work));
        QTRY_COMPARE_WITH_TIMEOUT(GitRunner::readsRunning() + GitRunner::readsWaiting(), 0, kTimeout);
        int calls = 0;
        auto* runner = new GitRunner(work, slow);
        for (int i = 0; i < 9; ++i) runner->read({u"status"_s}, [&calls](const GitRunner::Result&) { ++calls; });
        QCOMPARE(GitRunner::readsWaiting(), 1);
        QVERIFY(QDir(work).removeRecursively());
        delete runner;
        QCOMPARE(calls, 0);
        QCOMPARE(GitRunner::readsRunning(), 0);
        QCOMPARE(GitRunner::readsWaiting(), 0);
#endif
    }

    void noneFound() {
        QTemporaryDir tmp;
        QVERIFY(writeFile(tmp.path() + u"/a/b.txt"_s, "x\n"));
        Window w;
        QVERIFY(w.openFolder(tmp.path()));
        QTRY_VERIFY_WITH_TIMEOUT(w.repositories() && !w.repositories()->searching(), kTimeout);
        w.commands().action(u"open_repository"_s)->trigger();
        QCOMPARE(w.errors.size(), 1);
        QVERIFY2(w.errors.first().contains(u"gitRepositoryScanDepth"_s), qPrintable(w.errors.first()));
        QVERIFY(w.statusBarWidget()->branchText().isEmpty());
    }
};

QTEST_MAIN(TestMultiRepo)
#include "tst_multirepo.moc"

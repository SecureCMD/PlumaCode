// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// GT-01..GT-08: the repository window with a repository made for the test: its side bar, the
// changed files, a file's changes (numbers, colours, words), switching branches (also when
// changes are in the way), opening a file in the editor, and the branch in the editor's status
// bar with its list of branches.

#include <QAction>
#include <QMenu>
#include <QDialog>
#include <QDialogButtonBox>
#include <QLabel>
#include <QCheckBox>
#include <QDockWidget>
#include <QPlainTextEdit>
#include <QTextBrowser>
#include <QToolButton>
#include <QTreeView>
#include <QLineEdit>
#include <QListView>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalSpy>
#include <QTest>
#include <QTreeWidget>

#include <Scintilla.h>

#include "GitTestRepo.h"
#include "editor/EditorView.h"
#include "git/GitRepository.h"
#include "git/GitRunner.h"
#include "ui/CommandRegistry.h"
#include "ui/DocumentTab.h"
#include "ui/MainWindow.h"
#include "remote/Connection.h"
#include "ui/ConflictMarkers.h"
#include "ui/QuickPanel.h"
#include "ui/RemoteDialogs.h"
#include "ui/LineBlame.h"
#include "ui/StatusBar.h"
#include "ui/git/BlameView.h"
#include "ui/git/ChangesView.h"
#include "ui/git/CommitComposer.h"
#include "ui/git/DiffView.h"
#include "core/Conflicts.h"
#include "ui/git/GitFlowDialogs.h"
#include "ui/git/GitInputDialog.h"
#include "ui/git/CommitView.h"
#include "ui/git/GitSideBar.h"
#include "ui/git/HistoryView.h"
#include "ui/git/RepositoryWindow.h"

using namespace plumacode;
using namespace Qt::StringLiterals;

namespace {

// Saves what `widget` shows when PLUMACODE_SHOTS names a folder (to look at it by eye).
void shot(QWidget* widget, const QString& name) {
    const QString dir = qEnvironmentVariable("PLUMACODE_SHOTS");
    if (!dir.isEmpty()) widget->grab().save(QDir(dir).filePath(name + QStringLiteral(".png")));
}

QStringList leaves(QTreeWidget* tree, GitSideBar::Kind kind) {
    QStringList names;
    for (QTreeWidgetItemIterator it(tree); *it; ++it)
        if (GitSideBar::Kind((*it)->data(0, GitSideBar::kKindRole).toInt()) == kind) names << (*it)->data(0, GitSideBar::kNameRole).toString();
    return names;
}

QMessageBox* waitForBox(const QString& name) {
    QMessageBox* box = nullptr;
    (void)QTest::qWaitFor([&] {
        for (QWidget* w : QApplication::topLevelWidgets())
            if (auto* b = qobject_cast<QMessageBox*>(w); b && b->objectName() == name && b->isVisible()) box = b;
        return box != nullptr;
    }, 10000);
    return box;
}

// A dialog (or box) shown with the object name `name`, not yet answered.
template <typename T = QDialog>
T* shownDialog(const QString& name) {
    T* found = nullptr;
    (void)QTest::qWaitFor([&] {
        for (QWidget* w : QApplication::topLevelWidgets())
            if (w->objectName() == name && w->isVisible() && !w->property("answered").toBool()) found = qobject_cast<T*>(w);
        return found != nullptr;
    }, 10000);
    if (found) found->setProperty("answered", true);
    return found;
}

// Clicks the button named `button` of the box `name`.
bool clickIn(const QString& name, const QString& button = QStringLiteral("yes")) {
    QMessageBox* box = shownDialog<QMessageBox>(name);
    if (!box) return false;
    for (QAbstractButton* b : box->buttons())
        if (b->objectName() == button) {
            b->click();
            return true;
        }
    return false;
}

}  // namespace

class TestGitWindow : public QObject {
    Q_OBJECT

    GitRepository* find(const QString& folder) {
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

    // A project with history: main, develop, feature/tabs, a remote, a tag, and changes.
    void makeProject(GitTestRepo& t) {
        t.commit(QStringLiteral("src/main.cpp"),
                 "#include <cstdio>\n\nint main() {\n    int count = 0;\n    std::puts(\"hello\");\n    return count;\n}\n",
                 QStringLiteral("First"));
        t.commit(QStringLiteral("README.md"), "# Project\n", QStringLiteral("Readme"));
        t.git({"tag", "v1.0"});
        t.git({"branch", "develop"});
        t.git({"branch", "feature/tabs"});
        t.addRemote({QStringLiteral("main"), QStringLiteral("develop")});
        t.write(QStringLiteral("src/main.cpp"),
                "#include <cstdio>\n\nint main() {\n    int total = 10;\n    std::puts(\"hello\");\n    std::puts(\"more\");\n    return total;\n}\n");
        t.write(QStringLiteral("notes.txt"), "new file\n");
        t.git({"rm", "-q", "README.md"});
    }

private slots:
    void initTestCase() {
        if (!GitTestRepo::available()) QSKIP("git is not installed");
    }
    void cleanup() {
        // Deleting a window deletes its own top-level children too (menus, dialogs): the list is
        // looked at whole first.
        QList<QPointer<RepositoryWindow>> windows;
        for (QWidget* w : QApplication::topLevelWidgets())
            if (auto* r = qobject_cast<RepositoryWindow*>(w)) windows << r;
        for (const QPointer<RepositoryWindow>& w : windows) delete w.data();
        GitRepository::forgetAllForTesting();
    }

    void showsTheRepository() {
        GitTestRepo t;
        makeProject(t);
        GitRepository* repo = find(t.path());
        QVERIFY(repo);
        RepositoryWindow window(repo);
        window.setAttribute(Qt::WA_DeleteOnClose, false);
        window.setAppearance(Theme::builtin(false), {}, 13);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QCOMPARE(RepositoryWindow::of(repo), &window);
        QVERIFY(window.windowTitle().contains(QStringLiteral("main")));

        // GT-03: the side bar.
        QTreeWidget* bar = window.sideBar()->tree();
        QCOMPARE(leaves(bar, GitSideBar::Kind::Local), (QStringList{"develop", "feature/tabs", "main"}));
        QCOMPARE(leaves(bar, GitSideBar::Kind::Remote), (QStringList{"origin/develop", "origin/main"}));
        QCOMPARE(leaves(bar, GitSideBar::Kind::Tag), QStringList{"v1.0"});
        QTreeWidgetItem* main = window.sideBar()->itemFor(GitSideBar::Kind::Local, QStringLiteral("main"));
        QVERIFY(main && main->text(0).startsWith(u'✓'));
        QTreeWidgetItem* tabs = window.sideBar()->itemFor(GitSideBar::Kind::Local, QStringLiteral("feature/tabs"));
        QVERIFY(tabs && tabs->parent() && tabs->parent()->text(0) == u"feature");
        QTreeWidgetItem* workingCopy = nullptr;
        for (QTreeWidgetItemIterator it(bar); *it; ++it)
            if (GitSideBar::Kind((*it)->data(0, GitSideBar::kKindRole).toInt()) == GitSideBar::Kind::WorkingCopy) workingCopy = *it;
        QVERIFY(workingCopy);
        QCOMPARE(workingCopy->text(1), QStringLiteral("3"));
        // The filter.
        window.sideBar()->filterField()->setText(QStringLiteral("tab"));
        QVERIFY(!tabs->isHidden());
        QVERIFY(main->isHidden());
        window.sideBar()->filterField()->clear();
        QVERIFY(!main->isHidden());

        // GT-06: the files; the first is chosen and its changes shown.
        QTreeWidget* list = window.changes()->list();
        QCOMPARE(list->topLevelItemCount(), 3);
        QCOMPARE(list->topLevelItem(0)->text(0), QStringLiteral("U"));  // notes.txt
        QCOMPARE(list->topLevelItem(1)->text(0), QStringLiteral("D"));  // README.md
        QCOMPARE(list->topLevelItem(2)->text(0), QStringLiteral("M"));  // src/main.cpp
        QCOMPARE(list->topLevelItem(2)->text(1), QStringLiteral("main.cpp"));
        QCOMPARE(list->topLevelItem(2)->text(2), QStringLiteral("src"));
        QVERIFY(window.changes()->choose(QStringLiteral("src/main.cpp")));

        // GT-07: the diff: a header, context, removed and added lines.
        DiffView* diff = window.diff();
        QTRY_COMPARE_WITH_TIMEOUT(diff->path(), QStringLiteral("src/main.cpp"), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!diff->kinds().isEmpty(), 10000);
        QCOMPARE(diff->kinds(), QByteArray("h   -+ -++ "));
        const QList<QByteArray> lines = diff->text().split('\n');
        QCOMPARE(lines[0], QByteArray("@@ -1,7 +1,8 @@"));
        QCOMPARE(lines[4], QByteArray("    int count = 0;"));
        QCOMPARE(lines[5], QByteArray("    int total = 10;"));
        EditorView* e = diff->editor();
        // The old and the new numbers in the margin, and the line's sign.
        auto margin = [e](int line) {
            const sptr_t length = e->send(SCI_MARGINGETTEXT, line, 0);
            QByteArray text(length, 0);
            e->send(SCI_MARGINGETTEXT, line, reinterpret_cast<sptr_t>(text.data()));
            return text.simplified();
        };
        QCOMPARE(margin(1), QByteArray("1 1"));
        QCOMPARE(margin(4), QByteArray("4 -"));
        QCOMPARE(margin(5), QByteArray("4 +"));
        QCOMPARE(margin(0), QByteArray());
        // The line colours, and the words that changed.
        QVERIFY(e->send(SCI_MARKERGET, 4) & (1 << EditorView::kCompareRemoved));
        QVERIFY(e->send(SCI_MARKERGET, 5) & (1 << EditorView::kCompareAdded));
        const sptr_t count = e->send(SCI_POSITIONFROMLINE, 4) + 8;  // "count" in "    int count = 0;"
        QVERIFY(e->send(SCI_INDICATORVALUEAT, INDICATOR_CONTAINER + 6, count));
        QVERIFY(!e->send(SCI_INDICATORVALUEAT, INDICATOR_CONTAINER + 6, e->send(SCI_POSITIONFROMLINE, 4) + 4));  // "int"
        // Where a line of the view is in the file.
        QCOMPARE(diff->fileLine(0), 1);
        QCOMPARE(diff->fileLine(4), 4);  // removed: the line that took its place
        QCOMPARE(diff->fileLine(7), 6);
        shot(&window, QStringLiteral("git-window"));

        // Fewer lines around the changes: read again.
        diff->setOptions(0, false);
        emit diff->optionsChanged();
        QTRY_COMPARE_WITH_TIMEOUT(diff->kinds(), QByteArray("h-+h-++"), 10000);

        // A new file: all added. A deleted one: all removed.
        QVERIFY(window.changes()->choose(QStringLiteral("notes.txt")));
        QTRY_COMPARE_WITH_TIMEOUT(diff->kinds(), QByteArray("h+"), 10000);
        QVERIFY(window.changes()->choose(QStringLiteral("README.md")));
        QTRY_COMPARE_WITH_TIMEOUT(diff->kinds(), QByteArray("h-"), 10000);

        // A change from outside: the list follows.
        t.write(QStringLiteral("other.txt"), "x\n");
        repo->refreshNow();
        QTRY_COMPARE_WITH_TIMEOUT(list->topLevelItemCount(), 4, 10000);
        QCOMPARE(window.changes()->currentFile()->path, QStringLiteral("README.md"));

        // As a tree of folders.
        window.changes()->setTree(true);
        QCOMPARE(list->topLevelItemCount(), 4);  // src/, notes.txt, other.txt, README.md
        window.changes()->setTree(false);
    }

    void switchesBranches() {
        GitTestRepo t;
        t.commit(QStringLiteral("a.txt"), "1\n2\n3\n4\n5\n6\n7\n8\n", QStringLiteral("First"));
        t.git({"switch", "-q", "-c", "develop"});
        t.commit(QStringLiteral("a.txt"), "1 develop\n2\n3\n4\n5\n6\n7\n8\n", QStringLiteral("On develop"));
        t.git({"switch", "-q", "main"});
        GitRepository* repo = find(t.path());
        QVERIFY(repo);
        RepositoryWindow window(repo);
        window.setAttribute(Qt::WA_DeleteOnClose, false);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));

        // GT-04: a double click (an activation) on a branch checks it out.
        QTreeWidgetItem* develop = window.sideBar()->itemFor(GitSideBar::Kind::Local, QStringLiteral("develop"));
        QVERIFY(develop);
        emit window.sideBar()->tree()->itemActivated(develop, 0);
        QTRY_COMPARE_WITH_TIMEOUT(repo->branch(), QStringLiteral("develop"), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(window.windowTitle().contains(QStringLiteral("develop")), 10000);

        // A change in the way: it asks; stashing carries the change over.
        t.write(QStringLiteral("a.txt"), "1 develop\n2\n3\n4\n5\n6\n7\n8 mine\n");
        QTreeWidgetItem* main = window.sideBar()->itemFor(GitSideBar::Kind::Local, QStringLiteral("main"));
        emit window.sideBar()->tree()->itemActivated(main, 0);
        QMessageBox* box = waitForBox(QStringLiteral("gitStashQuestion"));
        QVERIFY(box);
        shot(box, QStringLiteral("git-stash-question"));
        // Cancel: nothing changes.
        box->button(QMessageBox::Cancel)->click();
        QTest::qWait(300);
        QCOMPARE(repo->branch(), QStringLiteral("develop"));
        main = window.sideBar()->itemFor(GitSideBar::Kind::Local, QStringLiteral("main"));
        emit window.sideBar()->tree()->itemActivated(main, 0);
        box = waitForBox(QStringLiteral("gitStashQuestion"));
        QVERIFY(box);
        qobject_cast<QPushButton*>(box->defaultButton())->click();
        QTRY_COMPARE_WITH_TIMEOUT(repo->branch(), QStringLiteral("main"), 10000);
        QTRY_COMPARE_WITH_TIMEOUT(t.read(QStringLiteral("a.txt")), QByteArray("1\n2\n3\n4\n5\n6\n7\n8 mine\n"), 10000);
        QTRY_COMPARE_WITH_TIMEOUT(repo->stashes().size(), 0, 10000);
    }

    // GT-45: who changed the caret's line, in the status bar, as VS Code.
    void blameInTheStatusBar() {
        GitTestRepo t;
        t.commit(QStringLiteral("a.txt"), "one\ntwo\nthree\n", QStringLiteral("First"));
        const QString first = QString::fromLatin1(t.git({"rev-parse", "HEAD"}).trimmed());
        t.git({"config", "user.name", "Other Person"});
        t.commit(QStringLiteral("a.txt"), "one\nTWO\nthree\n", QStringLiteral("Second"));
        const QString second = QString::fromLatin1(t.git({"rev-parse", "HEAD"}).trimmed());
        LineBlame::setDelay(50);

        MainWindow w;
        w.show();
        QVERIFY(w.openFolder(t.path()));
        QVERIFY(w.openFile(t.file(QStringLiteral("a.txt"))));
        auto* bar = w.findChild<StatusBar*>();
        EditorView* e = w.currentDocument()->editor();
        // Line 1: the first commit; moving to line 2 shows the second at once.
        QTRY_VERIFY_WITH_TIMEOUT(bar->blameText().startsWith(QStringLiteral("Test (")), 10000);
        QVERIFY2(bar->blameText().endsWith(first.left(8)), qPrintable(bar->blameText()));
        e->send(SCI_GOTOLINE, 1);
        QTRY_COMPARE_WITH_TIMEOUT(bar->blameText(), QStringLiteral("Other Person (now) · ") + second.left(8), 2000);
        // Typing: the line typed in is not committed yet; a line added moves the others.
        e->send(SCI_GOTOLINE, 0);
        e->send(SCI_INSERTTEXT, 0, reinterpret_cast<sptr_t>("zero\n"));
        e->send(SCI_GOTOLINE, 0);
        QTRY_COMPARE_WITH_TIMEOUT(bar->blameText(), QStringLiteral("Not Committed Yet"), 10000);
        e->send(SCI_GOTOLINE, 2);
        QTRY_VERIFY_WITH_TIMEOUT(bar->blameText().startsWith(QStringLiteral("Other Person")), 10000);
        // A click shows the commit in the repository window.
        emit bar->blameClicked();
        RepositoryWindow* window = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((window = RepositoryWindow::of(w.repository())) && window->isVisible() && window->showingHistory(), 10000);
        QTRY_COMPARE_WITH_TIMEOUT(window->commitView()->oid(), second, 10000);
        // GT-46: a double click on a file of the commit opens it in the editor at its change.
        QTRY_COMPARE_WITH_TIMEOUT(window->commitView()->files()->topLevelItemCount(), 1, 10000);
        w.currentDocument()->editor()->send(SCI_GOTOLINE, 0);
        emit window->commitView()->files()->itemActivated(window->commitView()->files()->topLevelItem(0), 1);
        QTRY_VERIFY_WITH_TIMEOUT(w.currentDocument() && w.currentDocument()->path().endsWith(QStringLiteral("a.txt")), 10000);
        QTRY_COMPARE_WITH_TIMEOUT(w.currentDocument()->editor()->caretLine(), 2, 10000);
        // A file outside git shows nothing.
        t.write(QStringLiteral("new.txt"), "new\n");
        QVERIFY(w.openFile(t.file(QStringLiteral("new.txt"))));
        QTRY_VERIFY_WITH_TIMEOUT(bar->blameText().isEmpty(), 10000);
        LineBlame::setDelay(500);
    }

    // QA-04: the repository's changes that leave HEAD where it was (`git add`, a save) do not
    // blame the file again; a commit does.
    void blameAgainOnlyWhenHeadMoves() {
#if defined(Q_OS_WIN)
        QSKIP("the logging git is a shell script");
#endif
        GitTestRepo t;
        t.commit(QStringLiteral("a.txt"), "one\ntwo\n", QStringLiteral("First"));
        const QString git = t.loggingGit();
        LineBlame::setDelay(50);
        DocumentTab tab;
        tab.load(t.file(QStringLiteral("a.txt")));
        QTRY_VERIFY_WITH_TIMEOUT(!tab.isLoading(), 10000);
        LineBlame blame;
        LineBlame::Options options;
        options.program = git;
        blame.setOptions(options);
        blame.setDocument(&tab);
        QTRY_VERIFY_WITH_TIMEOUT(blame.current().has_value(), 10000);
        GitRepository* repository = blame.repository();
        QVERIFY(repository);
        // Read, so that HEAD is known; then blamed with it.
        repository->refresh();
        QTRY_VERIFY_WITH_TIMEOUT(repository->loaded(), 10000);
        blame.refresh();
        QTest::qWait(500);
        const int blames = t.logged(QStringLiteral("blame"));

        QSignalSpy changed(repository, &GitRepository::changed);
        t.write(QStringLiteral("b.txt"), "b\n");
        t.git({"add", "b.txt"});
        QTRY_VERIFY_WITH_TIMEOUT(changed.count() > 0, 10000);
        QTest::qWait(300);
        QCOMPARE(t.logged(QStringLiteral("blame")), blames);

        t.git({"commit", "-q", "-m", "Second"});
        QTRY_COMPARE_WITH_TIMEOUT(t.logged(QStringLiteral("blame")), blames + 1, 10000);
        LineBlame::setDelay(500);
    }

    void blameTemplate() {
        plumacode::gitparse::BlameLine line;
        line.author = QStringLiteral("Ana");
        line.authorEmail = QStringLiteral("ana@example.com");
        line.oid = QStringLiteral("0123456789abcdef0123456789abcdef01234567");
        line.summary = QStringLiteral("Fix it");
        line.date = 1000000;
        const qint64 day = 24 * 3600;
        QCOMPARE(LineBlame::format(QStringLiteral("${authorName} (${authorDateAgo}) · ${hashShort}"), line, line.date + 3 * day),
                 QStringLiteral("Ana (3 days ago) · 01234567"));
        QCOMPARE(LineBlame::format(QStringLiteral("${authorEmail}: ${subject} ${hash}"), line, line.date),
                 QStringLiteral("ana@example.com: Fix it ") + line.oid);
        QCOMPARE(LineBlame::ago(1000, 1030), QStringLiteral("now"));
        QCOMPARE(LineBlame::ago(1000, 1000 + 90), QStringLiteral("1 minute ago"));
        QCOMPARE(LineBlame::ago(1000, 1000 + 5 * 3600), QStringLiteral("5 hours ago"));
        QCOMPARE(LineBlame::ago(0, 400 * day), QStringLiteral("1 year ago"));
        QCOMPARE(LineBlame::ago(0, 60 * day), QStringLiteral("2 months ago"));
    }

    void fromTheEditor() {
        GitTestRepo t;
        t.commit(QStringLiteral("a.txt"), "one\ntwo\nthree\n", QStringLiteral("First"));
        t.git({"branch", "develop"});
        t.git({"switch", "-q", "-c", "feature/remote"});
        t.addRemote({QStringLiteral("main"), QStringLiteral("feature/remote")});
        t.git({"switch", "-q", "main"});
        t.git({"branch", "-q", "-D", "feature/remote"});
        t.write(QStringLiteral("a.txt"), "one\nTWO\nthree\n");

        MainWindow w;
        w.show();
        QVERIFY(w.openFolder(t.path()));
        // GT-05: the branch in the status bar, with a dot for the changes.
        QTRY_VERIFY_WITH_TIMEOUT(w.repository() && w.repository()->loaded(), 10000);
        QTRY_COMPARE_WITH_TIMEOUT(w.findChild<StatusBar*>()->branchText(), QStringLiteral("⎇ main ●"), 10000);

        // The list of branches: local ones, then the remote ones with no local one.
        w.commands().action(QStringLiteral("switch_branch"))->trigger();
        QuickPanel* panel = nullptr;
        QTRY_VERIFY((panel = w.findChild<QuickPanel*>()) && panel->isOpen());
        QStringList shown;
        auto* view = panel->findChild<QListView*>();
        QVERIFY(view);
        for (int r = 0; r < view->model()->rowCount(); ++r) shown << view->model()->index(r, 0).data().toString();
        QVERIFY2(shown.contains(QStringLiteral("develop")) && shown.contains(QStringLiteral("origin/feature/remote")),
                 qPrintable(shown.join(u',')));
        QVERIFY(!shown.contains(QStringLiteral("origin/main")));  // main follows it
        shot(&w, QStringLiteral("git-branch-picker"));
        auto* field = panel->findChild<QLineEdit*>();
        QVERIFY(field);
        QTest::keyClicks(field, QStringLiteral("feature/remote"));
        QTest::keyClick(field, Qt::Key_Return);
        QTRY_COMPARE_WITH_TIMEOUT(w.repository()->branch(), QStringLiteral("feature/remote"), 10000);
        QTRY_COMPARE_WITH_TIMEOUT(w.findChild<StatusBar*>()->branchText(), QStringLiteral("⎇ feature/remote ●"), 10000);

        // GT-01: the repository window, once per repository.
        w.commands().action(QStringLiteral("open_repository"))->trigger();
        RepositoryWindow* window = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((window = RepositoryWindow::of(w.repository())) && window->isVisible(), 10000);
        w.commands().action(QStringLiteral("open_repository"))->trigger();
        QTest::qWait(200);
        int count = 0;
        for (QWidget* top : QApplication::topLevelWidgets()) count += qobject_cast<RepositoryWindow*>(top) && top->isVisible();
        QCOMPARE(count, 1);

        // GT-08: a file's changes opened in the editor, at the line.
        QTRY_COMPARE_WITH_TIMEOUT(window->changes()->list()->topLevelItemCount(), 1, 10000);
        QVERIFY(window->changes()->choose(QStringLiteral("a.txt")));
        QTRY_VERIFY_WITH_TIMEOUT(!window->diff()->kinds().isEmpty(), 10000);
        emit window->diff()->openRequested(QStringLiteral("a.txt"), 2);
        QTRY_VERIFY_WITH_TIMEOUT(w.currentDocument() && w.currentDocument()->path().endsWith(QStringLiteral("a.txt")), 10000);
        QTRY_COMPARE_WITH_TIMEOUT(w.currentDocument()->editor()->caretLine(), 2, 10000);
        window->close();
    }

    // Waits for the window to show `path`'s changes as `kinds` (DiffView::kinds()).
    static bool showsKinds(RepositoryWindow& window, const QString& path, const QByteArray& kinds) {
        return QTest::qWaitFor([&] { return window.diff()->path() == path && window.diff()->kinds() == kinds; }, 10000);
    }

    // GT-10, GT-11, GT-13: a file staged by its box, a hunk by its button, lines by a
    // selection, then a commit and an amended one.
    void stageAndCommit() {
        GitTestRepo t;
        // Two changes far enough apart to be two hunks.
        const QByteArray middle = "3\n4\n5\n6\n7\n8\n9\n10\n";
        t.commit(QStringLiteral("f.txt"), "one\ntwo\n" + middle + "nine\nten\n", QStringLiteral("First"));
        t.write(QStringLiteral("f.txt"), "one\nTWO\n" + middle + "NINE\nten\n");
        t.write(QStringLiteral("g.txt"), "g\n");
        GitRepository* repo = find(t.path());
        QVERIFY(repo);
        RepositoryWindow window(repo);
        window.setAttribute(Qt::WA_DeleteOnClose, false);
        window.setAppearance(Theme::builtin(false), {}, 13);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QTreeWidget* list = window.changes()->list();
        QTRY_COMPARE_WITH_TIMEOUT(list->topLevelItemCount(), 2, 10000);
        CommitComposer* composer = window.composer();
        QVERIFY(!composer->commitButton()->isEnabled());

        // The box of g.txt (the second file): staged.
        QTreeWidgetItem* g = list->topLevelItem(1);
        QCOMPARE(g->data(0, ChangesView::kPathRole).toString(), QStringLiteral("g.txt"));
        QCOMPARE(g->checkState(0), Qt::Unchecked);
        g->setCheckState(0, Qt::Checked);
        QTRY_VERIFY_WITH_TIMEOUT(t.git({"diff", "--cached", "--name-only"}) == "g.txt\n", 10000);
        QTRY_COMPARE_WITH_TIMEOUT(list->topLevelItem(1)->checkState(0), Qt::Checked, 10000);
        QTRY_COMPARE_WITH_TIMEOUT(composer->commitButton()->text(), QStringLiteral("&Commit 1 File"), 10000);
        QCOMPARE(window.changes()->allBox()->checkState(), Qt::PartiallyChecked);

        // f.txt: two hunks; the second one's button stages it.
        window.changes()->choose(QStringLiteral("f.txt"));
        QVERIFY(showsKinds(window, QStringLiteral("f.txt"), "h -+   h   -+ "));
        QList<QToolButton*> buttons;
        QTRY_VERIFY_WITH_TIMEOUT((buttons = window.diff()->hunkButtons()).size() == 4, 10000);  // stage and discard, twice
        QCOMPARE(buttons[0]->text(), QStringLiteral("Stage Hunk"));
        QCOMPARE(buttons[1]->text(), QStringLiteral("Discard Hunk…"));
        shot(&window, QStringLiteral("git-hunks"));
        buttons[2]->click();
        QTRY_COMPARE_WITH_TIMEOUT(t.git({"show", ":f.txt"}), "one\ntwo\n" + middle + "NINE\nten\n", 10000);
        // Now partly staged: both parts, under their titles; the box half checked.
        QVERIFY(showsKinds(window, QStringLiteral("f.txt"), "Sh   -+ Sh -+   "));
        QCOMPARE(list->topLevelItem(0)->checkState(0), Qt::PartiallyChecked);
        QTRY_VERIFY_WITH_TIMEOUT(window.diff()->hunkButtons().size() == 3, 10000);
        QCOMPARE(window.diff()->hunkButtons()[0]->text(), QStringLiteral("Unstage Hunk"));
        window.activateWindow();
        (void)QTest::qWaitForWindowActive(&window);
        shot(&window, QStringLiteral("git-partly-staged"));

        // The staged hunk unstaged by its button; then only the "+TWO" line staged.
        window.diff()->hunkButtons()[0]->click();
        QVERIFY(showsKinds(window, QStringLiteral("f.txt"), "h -+   h   -+ "));
        EditorView* e = window.diff()->editor();
        // View lines: header, " one", "-two", "+TWO".
        const sptr_t plus = e->send(SCI_POSITIONFROMLINE, 3);
        e->send(SCI_SETSEL, plus, e->send(SCI_GETLINEENDPOSITION, 3));
        QTRY_COMPARE_WITH_TIMEOUT(window.diff()->hunkButtons().value(0) ? window.diff()->hunkButtons()[0]->text() : QString(),
                                  QStringLiteral("Stage Lines"), 10000);
        window.diff()->hunkButtons()[0]->click();
        QTRY_COMPARE_WITH_TIMEOUT(t.git({"show", ":f.txt"}), "one\ntwo\nTWO\n" + middle + "nine\nten\n", 10000);

        // GT-13: a commit of what is staged.
        QTRY_COMPARE_WITH_TIMEOUT(composer->commitButton()->text(), QStringLiteral("&Commit 2 Files"), 10000);
        composer->subject()->setFocus();
        QTest::keyClicks(composer->subject(), QStringLiteral("Add g"));
        QTest::keyClick(composer->subject(), Qt::Key_Return);  // on to the body
        if (window.isActiveWindow()) QVERIFY(composer->body()->hasFocus());  // focus needs the window in front
        QTest::keyClicks(composer->body(), QStringLiteral("And a line."));
        QTest::keyClick(composer->body(), Qt::Key_Return, Qt::ControlModifier);
        QTRY_COMPARE_WITH_TIMEOUT(t.git({"log", "-1", "--format=%B"}).trimmed(), "Add g\n\nAnd a line."_ba, 10000);
        QTRY_VERIFY_WITH_TIMEOUT(composer->subject()->text().isEmpty(), 10000);
        QCOMPARE(t.git({"show", "HEAD:f.txt"}), "one\ntwo\nTWO\n" + middle + "nine\nten\n");

        // Amend: the last message filled in, changed, and the commit replaced.
        composer->amendBox()->click();
        QTRY_COMPARE_WITH_TIMEOUT(composer->message(), QStringLiteral("Add g\n\nAnd a line."), 10000);
        QCOMPARE(composer->commitButton()->text(), QStringLiteral("&Amend Commit"));
        composer->subject()->setText(QStringLiteral("Add g, amended"));
        composer->commitButton()->click();
        QTRY_COMPARE_WITH_TIMEOUT(t.git({"log", "-1", "--format=%s"}).trimmed(), "Add g, amended"_ba, 10000);
        QCOMPARE(t.git({"rev-list", "--count", "HEAD"}).trimmed(), "2"_ba);

        // GT-15: the activity has the commits.
        window.activityPanel()->show();
        const QString activity = window.activityPanel()->findChild<QPlainTextEdit*>()->toPlainText();
        QVERIFY2(activity.contains(QStringLiteral("✓ git commit")), qPrintable(activity));
        QVERIFY(activity.contains(QStringLiteral("git apply")));
    }

    // GT-13: a hook that stops the commit: its words in the box, the message kept.
    void hookStopsCommit() {
#ifdef Q_OS_WIN
        QSKIP("hooks are shell scripts");
#endif
        GitTestRepo t;
        t.commit(QStringLiteral("a.txt"), "a\n", QStringLiteral("First"));
        t.write(QStringLiteral(".git/hooks/pre-commit"), "#!/bin/sh\necho 'lint: 3 problems' >&2\nexit 1\n");
        QFile::setPermissions(t.file(QStringLiteral(".git/hooks/pre-commit")), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        t.write(QStringLiteral("a.txt"), "b\n");
        t.git({"add", "a.txt"});
        GitRepository* repo = find(t.path());
        QVERIFY(repo);
        RepositoryWindow window(repo);
        window.setAttribute(Qt::WA_DeleteOnClose, false);
        window.show();
        QTRY_COMPARE_WITH_TIMEOUT(window.composer()->commitButton()->text(), QStringLiteral("&Commit 1 File"), 10000);
        window.composer()->subject()->setText(QStringLiteral("Blocked"));
        window.composer()->commitButton()->click();
        QMessageBox* box = waitForBox(QStringLiteral("gitError"));
        QVERIFY(box);
        QVERIFY2(box->informativeText().contains(QStringLiteral("lint: 3 problems")), qPrintable(box->informativeText()));
        box->close();
        QCOMPARE(window.composer()->subject()->text(), QStringLiteral("Blocked"));
        QVERIFY(window.composer()->commitButton()->isEnabled());
    }

    // GT-12: a hunk and a file thrown away, after asking.
    void discard() {
        GitTestRepo t;
        t.commit(QStringLiteral("f.txt"), "one\ntwo\n", QStringLiteral("First"));
        t.write(QStringLiteral("f.txt"), "one\nTWO\n");
        t.write(QStringLiteral("loose.txt"), "x\n");
        GitRepository* repo = find(t.path());
        QVERIFY(repo);
        RepositoryWindow window(repo);
        window.setAttribute(Qt::WA_DeleteOnClose, false);
        window.show();
        QTRY_COMPARE_WITH_TIMEOUT(window.changes()->list()->topLevelItemCount(), 2, 10000);
        window.changes()->choose(QStringLiteral("f.txt"));
        QVERIFY(showsKinds(window, QStringLiteral("f.txt"), "h -+"));
        QTRY_VERIFY_WITH_TIMEOUT(window.diff()->hunkButtons().size() == 2, 10000);
        window.diff()->hunkButtons()[1]->click();
        QMessageBox* box = waitForBox(QStringLiteral("gitDiscardQuestion"));
        QVERIFY(box);
        for (QAbstractButton* b : box->buttons())
            if (box->buttonRole(b) == QMessageBox::DestructiveRole) b->click();
        QTRY_COMPARE_WITH_TIMEOUT(t.read(QStringLiteral("f.txt")), "one\ntwo\n"_ba, 10000);
        // The file git does not follow, from the list's menu (here, the signal it sends).
        QTRY_COMPARE_WITH_TIMEOUT(window.changes()->list()->topLevelItemCount(), 1, 10000);
        RepositoryWindow::setConfirmDiscardForTesting(false);
        emit window.changes()->discardRequested({repo->status().files});
        RepositoryWindow::setConfirmDiscardForTesting(true);
        QTRY_VERIFY_WITH_TIMEOUT(!QFile::exists(t.file(QStringLiteral("loose.txt"))), 10000);
    }

    // GT-01: the window's size, columns and options kept for the next time.
    void remembersItsState() {
        GitTestRepo t;
        t.commit(QStringLiteral("a.txt"), "a\n", QStringLiteral("First"));
        GitRepository* repo = find(t.path());
        QVERIFY(repo);
        QTemporaryDir state;
        const QString file = QDir(state.path()).filePath(QStringLiteral("Git/r.json"));
        QSize saved;
        {
            RepositoryWindow window(repo);
            window.setAttribute(Qt::WA_DeleteOnClose, false);
            window.setStateFile(file);
            QVERIFY(!window.restoredGeometry());
            // Small enough for any screen (the CI's virtual one is 800 wide): restoring fits a
            // window to the screen.
            window.resize(640, 480);
            window.show();
            QVERIFY(QTest::qWaitForWindowExposed(&window));
            saved = window.size();
            window.changes()->setTree(true);
            window.diff()->setOptions(7, true);
            window.close();
        }
        QVERIFY(QFile::exists(file));
        RepositoryWindow again(repo);
        again.setAttribute(Qt::WA_DeleteOnClose, false);
        again.setStateFile(file);
        QVERIFY(again.restoredGeometry());
        // Its size, fitted to the screen (the CI's virtual one is narrower than the toolbar).
        QCOMPARE(again.size().height(), saved.height());
        QVERIFY(again.size() != QSize(1200, 760));
        QVERIFY(again.changes()->isTree());
        QCOMPARE(again.diff()->context(), 7);
        QVERIFY(again.diff()->ignoreWhitespace());
    }

    // GT-14: Push and Pull from the toolbar, with how many commits each moves; the stash
    // question when changes are in the way of a pull.
    void pushAndPull() {
        GitTestRepo t;
        t.commit(QStringLiteral("a.txt"), "a\n", QStringLiteral("First"));
        const QString bare = t.addRemote({QStringLiteral("main")});
        t.commit(QStringLiteral("b.txt"), "b\n", QStringLiteral("Ours"));
        GitRepository* repo = find(t.path());
        QVERIFY(repo);
        RepositoryWindow window(repo);
        window.setAttribute(Qt::WA_DeleteOnClose, false);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QTRY_COMPARE_WITH_TIMEOUT(window.pushAction()->text(), QStringLiteral("P&ush ↑1"), 10000);
        QVERIFY(window.fetchAction()->isEnabled());
        window.pushAction()->trigger();
        QVERIFY(window.remoteBusy());
        QVERIFY(!window.pushAction()->isEnabled());
        QTRY_VERIFY_WITH_TIMEOUT(!window.remoteBusy(), 20000);
        QTRY_COMPARE_WITH_TIMEOUT(window.pushAction()->text(), QStringLiteral("P&ush"), 10000);
        QCOMPARE(t.git({"log", "-1", "--format=%s", "main"}, bare).trimmed(), "Ours"_ba);

        // Someone else's commit, fetched: Pull says so.
        const QString other = t.clone(bare, QStringLiteral("other"));
        QFile f(QDir(other).filePath(QStringLiteral("b.txt")));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("theirs\n");
        f.close();
        t.git({"commit", "-q", "-am", "Theirs"}, other);
        t.git({"push", "-q"}, other);
        window.fetchAction()->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!window.remoteBusy(), 20000);
        QTRY_COMPARE_WITH_TIMEOUT(window.pullAction()->text(), QStringLiteral("&Pull ↓1"), 10000);
        shot(&window, QStringLiteral("git-pull-push"));
        // Changes of ours, one to the file they changed: the question, then stash, pull and back.
        t.write(QStringLiteral("a.txt"), "mine\n");
        t.write(QStringLiteral("b.txt"), "b, mine\n");
        window.pullAction()->trigger();
        QMessageBox* box = waitForBox(QStringLiteral("gitStashQuestion"));
        QVERIFY(box);
        shot(box, QStringLiteral("git-pull-stash"));
        box->buttons().first()->click();
        QTRY_VERIFY_WITH_TIMEOUT(!window.remoteBusy(), 20000);
        QTRY_COMPARE_WITH_TIMEOUT(t.git({"log", "-1", "--format=%s"}).trimmed(), "Theirs"_ba, 10000);
        QCOMPARE(t.read(QStringLiteral("a.txt")), "mine\n"_ba);
        // Its changes to b.txt clash with theirs: kept in the stash, and said so.
        QMessageBox* note = waitForBox(QStringLiteral("gitNote"));
        QVERIFY(note);
        note->close();
        QCOMPARE(t.git({"stash", "list"}).isEmpty(), false);
    }

    // GT-14: git's questions in a dialog: a user name in the open, a password hidden.
    void credentialsDialog() {
        GitTestRepo t;
        t.commit(QStringLiteral("a.txt"), "a\n", QStringLiteral("First"));
        GitRepository* repo = find(t.path());
        QVERIFY(repo);
        RepositoryWindow window(repo);
        window.setAttribute(Qt::WA_DeleteOnClose, false);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        remote::setGitAskHandler(askGitQuestion);
        GitRunner::Result result;
        bool done = false;
        repo->runner()->remote({"-c", "credential.helper=", "credential", "fill"}, [&](const GitRunner::Result& r) {
            result = r;
            done = true;
        }, {}, true, "protocol=https\nhost=example.com\n\n");
        auto answer = [&](const QString& text, QLineEdit::EchoMode echo) {
            QDialog* dialog = nullptr;
            QTRY_VERIFY_WITH_TIMEOUT((dialog = [] {
                for (QWidget* w : QApplication::topLevelWidgets())
                    if (w->objectName() == u"gitSecret" && w->isVisible() && !w->property("answered").toBool()) return qobject_cast<QDialog*>(w);
                return static_cast<QDialog*>(nullptr);
            }()), 20000);
            QVERIFY(dialog->windowTitle().contains(QStringLiteral("work")));
            auto* field = dialog->findChild<QLineEdit*>();
            QCOMPARE(field->echoMode(), echo);
            field->setText(text);
            dialog->setProperty("answered", true);
            dialog->accept();
        };
        answer(QStringLiteral("ana"), QLineEdit::Normal);
        answer(QStringLiteral("s3cret"), QLineEdit::Password);
        QTRY_VERIFY_WITH_TIMEOUT(done, 20000);
        remote::setGitAskHandler({});
        QVERIFY2(result.out.contains("username=ana\n") && result.out.contains("password=s3cret\n"), result.out.constData());
    }

    // GT-23: git-flow from the toolbar's button: set up, a feature started and finished, each
    // through its dialog; the menu follows the branch checked out.
    void gitFlowMenu() {
        GitTestRepo t;
        t.commit(QStringLiteral("a.txt"), "a\n", QStringLiteral("First"));
        GitRepository* repo = find(t.path());
        QVERIFY(repo);
        RepositoryWindow window(repo);
        window.setAttribute(Qt::WA_DeleteOnClose, false);
        window.setAppearance(Theme::builtin(false), {}, 13);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto menuTexts = [&] {
            emit window.flowMenu()->aboutToShow();
            QStringList texts;
            for (QAction* a : window.flowMenu()->actions())
                if (!a->isSeparator()) texts << a->text();
            return texts;
        };
        auto dialog = [](const QString& name) {
            QDialog* found = nullptr;
            (void)QTest::qWaitFor([&] {
                for (QWidget* w : QApplication::topLevelWidgets())
                    if (w->objectName() == name && w->isVisible()) found = qobject_cast<QDialog*>(w);
                return found != nullptr;
            }, 10000);
            return found;
        };
        QCOMPARE(menuTexts(), QStringList{QStringLiteral("&Initialize Git-flow…")});

        window.flowInit();
        auto* init = static_cast<FlowInitDialog*>(dialog(QStringLiteral("gitFlowInit")));
        QVERIFY(init);
        QCOMPARE(init->field("production")->text(), QStringLiteral("main"));
        shot(init, QStringLiteral("git-flow-init"));
        init->accept();
        QTRY_COMPARE_WITH_TIMEOUT(repo->branch(), QStringLiteral("develop"), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(repo->flowConfig().initialized, 10000);
        QCOMPARE(menuTexts(), (QStringList{"Start &Feature…", "Start &Release…", "Start &Hotfix…"}));

        window.flowStart(gitflow::Kind::Feature);
        auto* start = static_cast<FlowStartDialog*>(dialog(QStringLiteral("gitFlowStart")));
        QVERIFY(start);
        start->nameField()->setText(QStringLiteral("bad name"));
        QVERIFY(!start->canStart());
        start->nameField()->setText(QStringLiteral("tabs"));
        QVERIFY(start->canStart());
        start->accept();
        QTRY_COMPARE_WITH_TIMEOUT(repo->branch(), QStringLiteral("feature/tabs"), 10000);
        t.commit(QStringLiteral("tabs.txt"), "tabs\n", QStringLiteral("Tabs"));
        repo->refreshNow();
        QTRY_VERIFY_WITH_TIMEOUT(menuTexts().contains(QStringLiteral("Fi&nish Feature tabs…")), 10000);

        window.flowFinish();
        auto* finish = static_cast<FlowFinishDialog*>(dialog(QStringLiteral("gitFlowFinish")));
        QVERIFY(finish);
        QVERIFY(!finish->pushBox()->isEnabled());  // no remote
        shot(finish, QStringLiteral("git-flow-finish"));
        finish->accept();
        QTRY_COMPARE_WITH_TIMEOUT(repo->branch(), QStringLiteral("develop"), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(t.git({"branch", "--list", "feature/tabs"}).isEmpty(), 10000);
        QCOMPARE(t.git({"show", "develop:tabs.txt"}), "tabs\n"_ba);

        // A release: the next version proposed.
        t.git({"tag", "1.4.0", "main"});
        repo->refreshNow();
        QTRY_VERIFY_WITH_TIMEOUT(!repo->refs().isEmpty() && [&] {
            for (const gitparse::Ref& r : repo->refs())
                if (r.name == u"1.4.0") return true;
            return false;
        }(), 10000);
        window.flowStart(gitflow::Kind::Release);
        start = static_cast<FlowStartDialog*>(dialog(QStringLiteral("gitFlowStart")));
        QVERIFY(start);
        QCOMPARE(start->name(), QStringLiteral("1.5.0"));
        start->reject();
    }

    // GT-30, GT-31: History in the side bar: the commits with their graph and labels, a
    // commit's detail and files, a search, a branch's own history.
    void history() {
        GitTestRepo t;
        t.commit(QStringLiteral("a.txt"), "a\n", QStringLiteral("First"));
        t.git({"switch", "-q", "-c", "feature/x"});
        t.commit(QStringLiteral("x.txt"), "x\n", QStringLiteral("Feature work"));
        t.git({"switch", "-q", "main"});
        t.commit(QStringLiteral("a.txt"), "a2\n", QStringLiteral("Main work"));
        t.git({"merge", "-q", "--no-ff", "-m", "Merge feature/x", "feature/x"});
        t.git({"tag", "v1.0"});
        GitRepository* repo = find(t.path());
        QVERIFY(repo);
        RepositoryWindow window(repo);
        window.setAttribute(Qt::WA_DeleteOnClose, false);
        window.setAppearance(Theme::builtin(false), {}, 13);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QTreeWidgetItem* historyItem = nullptr;
        for (QTreeWidgetItemIterator it(window.sideBar()->tree()); *it; ++it)
            if (GitSideBar::Kind((*it)->data(0, GitSideBar::kKindRole).toInt()) == GitSideBar::Kind::History) historyItem = *it;
        QVERIFY(historyItem);
        window.sideBar()->tree()->setCurrentItem(historyItem);
        QVERIFY(window.showingHistory());
        HistoryModel* model = window.history()->model();
        QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 4, 10000);
        QCOMPARE(model->commit(0).subject, QStringLiteral("Merge feature/x"));
        QVERIFY(model->graphRow(0).merge);
        QCOMPARE(model->maxLanes(), 2);
        QVERIFY(model->commit(0).refs.contains(QStringLiteral("tag: v1.0")));
        // The first commit chosen: its detail.
        QTRY_COMPARE_WITH_TIMEOUT(window.commitView()->oid(), model->commit(0).oid, 10000);
        QTRY_VERIFY_WITH_TIMEOUT(window.commitView()->header()->toPlainText().contains(QStringLiteral("Merge feature/x")), 10000);
        QVERIFY(window.commitView()->header()->toPlainText().contains(QStringLiteral("Parents")));
        QCOMPARE(window.commitView()->files()->topLevelItemCount(), 1);  // x.txt, against the first parent
        QCOMPARE(window.commitView()->files()->topLevelItem(0)->text(1), QStringLiteral("x.txt"));
        // The lines each file adds and removes, and the commit's.
        QCOMPARE(window.commitView()->files()->topLevelItem(0)->text(2), QStringLiteral("+1"));
        QCOMPARE(window.commitView()->files()->topLevelItem(0)->text(3), QStringLiteral("\u22120"));
        QVERIFY(window.commitView()->header()->toPlainText().contains(QStringLiteral("1 file, +1 \u22120")));
        QTRY_VERIFY_WITH_TIMEOUT(!window.commitView()->diff()->kinds().isEmpty(), 10000);
        shot(&window, QStringLiteral("git-history"));

        // A search by message: one found, no graph.
        window.history()->searchField()->setText(QStringLiteral("feature work"));
        QTRY_VERIFY_WITH_TIMEOUT(model->rowCount() == 1 && !window.history()->loading(), 10000);
        QVERIFY(!model->graph());
        QCOMPARE(model->commit(0).subject, QStringLiteral("Feature work"));
        window.history()->searchField()->clear();
        QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 4, 10000);

        // A branch chosen: its own history.
        window.sideBar()->tree()->setCurrentItem(window.sideBar()->itemFor(GitSideBar::Kind::Local, QStringLiteral("feature/x")));
        QTRY_VERIFY_WITH_TIMEOUT(model->rowCount() == 2 && model->commit(0).subject == u"Feature work", 10000);
        // Back to the working copy.
        window.showWorkingCopy();
        QVERIFY(!window.showingHistory());
    }

    // GT-32..GT-34: branches, tags, stashes and commits from the context menus.
    void manage() {
        GitTestRepo t;
        t.commit(QStringLiteral("a.txt"), "a\n", QStringLiteral("First"));
        t.commit(QStringLiteral("a.txt"), "a2\n", QStringLiteral("Second"));
        GitRepository* repo = find(t.path());
        QVERIFY(repo);
        RepositoryWindow window(repo);
        window.setAttribute(Qt::WA_DeleteOnClose, false);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto branchHere = [&](const QString& name) { return !t.git({"branch", "--list", name}).isEmpty(); };
        // A read already going (the file watcher's) ends first, with what was there before:
        // only one asked for after it sees the files as they are now.
        auto refresh = [&] {
            for (int i = 0; i < 2; ++i) {
                QSignalSpy spy(repo, &GitRepository::changed);
                repo->refreshNow();
                QTRY_VERIFY_WITH_TIMEOUT(!spy.isEmpty(), 10000);
            }
        };

        // A new branch, checked out.
        window.newBranch(QStringLiteral("main"));
        auto* dialog = shownDialog<GitInputDialog>(QStringLiteral("gitNewBranch"));
        QVERIFY(dialog);
        dialog->field()->setText(QStringLiteral("main"));
        QVERIFY(!dialog->acceptable());  // taken
        dialog->field()->setText(QStringLiteral("topic"));
        QVERIFY(dialog->acceptable());
        dialog->accept();
        QTRY_COMPARE_WITH_TIMEOUT(repo->branch(), QStringLiteral("topic"), 10000);
        t.commit(QStringLiteral("t.txt"), "t\n", QStringLiteral("Topic work"));
        refresh();

        // The menu of a local branch.
        QMenu menu;
        window.fillRefMenu(&menu, int(GitSideBar::Kind::Local), QStringLiteral("main"));
        QStringList texts;
        for (QAction* a : menu.actions())
            if (!a->isSeparator()) texts << a->text();
        QVERIFY2(texts.contains(QStringLiteral("&Merge into topic")), qPrintable(texts.join(u'|')));
        QVERIFY(texts.contains(QStringLiteral("Re&name…")));

        // Rename it, back on main, then delete it: not merged, so asked twice.
        window.renameBranch(QStringLiteral("topic"));
        dialog = shownDialog<GitInputDialog>(QStringLiteral("gitRenameBranch"));
        QVERIFY(dialog);
        dialog->field()->setText(QStringLiteral("topic2"));
        dialog->accept();
        QTRY_VERIFY_WITH_TIMEOUT(branchHere(QStringLiteral("topic2")), 10000);
        t.git({"switch", "-q", "main"});
        refresh();
        window.deleteBranch(QStringLiteral("topic2"));
        dialog = shownDialog<GitInputDialog>(QStringLiteral("gitDeleteBranch"));
        QVERIFY(dialog);
        dialog->accept();
        QVERIFY(clickIn(QStringLiteral("gitDeleteUnmerged")));
        QTRY_VERIFY_WITH_TIMEOUT(!branchHere(QStringLiteral("topic2")), 10000);

        // Merge a branch into the current one.
        t.git({"switch", "-q", "-c", "side"});
        t.commit(QStringLiteral("s.txt"), "s\n", QStringLiteral("Side"));
        t.git({"switch", "-q", "main"});
        refresh();
        window.mergeIntoCurrent(QStringLiteral("side"));
        QTRY_COMPARE_WITH_TIMEOUT(t.read(QStringLiteral("s.txt")), "s\n"_ba, 10000);

        // An annotated tag, then deleted.
        window.createTag(QStringLiteral("HEAD"));
        dialog = shownDialog<GitInputDialog>(QStringLiteral("gitTagDialog"));
        QVERIFY(dialog);
        dialog->field(0)->setText(QStringLiteral("v2.0"));
        dialog->field(1)->setText(QStringLiteral("Two"));
        dialog->accept();
        QTRY_COMPARE_WITH_TIMEOUT(t.git({"tag", "-n9", "-l", "v2.0"}).simplified(), "v2.0 Two"_ba, 10000);
        refresh();
        window.deleteTag(QStringLiteral("v2.0"));
        dialog = shownDialog<GitInputDialog>(QStringLiteral("gitDeleteTag"));
        QVERIFY(dialog);
        dialog->accept();
        QTRY_VERIFY_WITH_TIMEOUT(t.git({"tag", "-l", "v2.0"}).isEmpty(), 10000);

        // A stash with a message and the new files, then popped.
        t.write(QStringLiteral("a.txt"), "dirty\n");
        t.write(QStringLiteral("new.txt"), "n\n");
        refresh();
        window.stashChanges();
        dialog = shownDialog<GitInputDialog>(QStringLiteral("gitStashDialog"));
        QVERIFY(dialog);
        dialog->field()->setText(QStringLiteral("half done"));
        dialog->accept();
        QTRY_VERIFY_WITH_TIMEOUT(t.git({"stash", "list"}).contains("half done"), 10000);
        QVERIFY(!QFile::exists(t.file(QStringLiteral("new.txt"))));
        refresh();
        // A refresh the file watcher started before the stash may be the one that ended.
        QTRY_COMPARE_WITH_TIMEOUT(repo->stashes().size(), 1, 10000);
        window.applyStash(QStringLiteral("stash@{0}"), true);
        QTRY_VERIFY_WITH_TIMEOUT(t.git({"stash", "list"}).isEmpty(), 10000);
        QCOMPARE(t.read(QStringLiteral("a.txt")), "dirty\n"_ba);
        QVERIFY(QFile::exists(t.file(QStringLiteral("new.txt"))));
        t.git({"stash", "push", "-q", "--include-untracked"});

        // Cherry-pick from another branch; revert it; reset hard to before.
        const QByteArray before = t.git({"rev-parse", "HEAD"}).trimmed();
        t.git({"switch", "-q", "-c", "pick"});
        t.commit(QStringLiteral("p.txt"), "p\n", QStringLiteral("To pick"));
        const QString picked = QString::fromLatin1(t.git({"rev-parse", "HEAD"}).trimmed());
        t.git({"switch", "-q", "main"});
        refresh();
        window.cherryPick(picked);
        QTRY_COMPARE_WITH_TIMEOUT(t.git({"log", "-1", "--format=%s"}).trimmed(), "To pick"_ba, 10000);
        refresh();
        window.revertCommit(QString::fromLatin1(t.git({"rev-parse", "HEAD"}).trimmed()));
        QVERIFY(clickIn(QStringLiteral("gitRevertQuestion")));
        QTRY_VERIFY_WITH_TIMEOUT(t.git({"log", "-1", "--format=%s"}).startsWith("Revert"), 10000);
        QVERIFY(!QFile::exists(t.file(QStringLiteral("p.txt"))));
        refresh();
        window.resetTo(QString::fromLatin1(before));
        QVERIFY(clickIn(QStringLiteral("gitResetQuestion"), QStringLiteral("hard")));
        QVERIFY(clickIn(QStringLiteral("gitResetHard")));
        QTRY_COMPARE_WITH_TIMEOUT(t.git({"rev-parse", "HEAD"}).trimmed(), before, 10000);

        // Compare: the commits in one branch and not the other.
        refresh();
        window.compareWithCurrent(QStringLiteral("pick"));
        QVERIFY(window.showingHistory());
        QTRY_VERIFY_WITH_TIMEOUT(window.history()->model()->rowCount() >= 1 && !window.history()->loading(), 10000);
        QCOMPARE(window.history()->model()->commit(0).subject, QStringLiteral("To pick"));
    }

    // GT-35: the diff in two columns: removed lines at the left, added at the right, aligned.
    void twoColumns() {
        GitTestRepo t;
        t.commit(QStringLiteral("f.txt"), "one\ntwo\nthree\nfour\n", QStringLiteral("First"));
        t.write(QStringLiteral("f.txt"), "one\nTWO\nTHREE\nextra\nfour\n");
        GitRepository* repo = find(t.path());
        QVERIFY(repo);
        RepositoryWindow window(repo);
        window.setAttribute(Qt::WA_DeleteOnClose, false);
        window.setAppearance(Theme::builtin(false), {}, 13);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QTRY_VERIFY_WITH_TIMEOUT(!window.diff()->kinds().isEmpty(), 10000);
        window.diff()->setSideBySide(true);
        QVERIFY(window.diff()->sideBySide());
        // Two removed, three added: the left has a blank to keep them in line.
        QCOMPARE(window.diff()->leftKinds(), "h --. "_ba);
        QCOMPARE(window.diff()->rightKinds(), "h +++ "_ba);
        QCOMPARE(window.diff()->leftEditor()->content(), "@@ -1,4 +1,5 @@\none\ntwo\nthree\n\nfour"_ba);
        QCOMPARE(window.diff()->rightEditor()->content(), "@@ -1,4 +1,5 @@\none\nTWO\nTHREE\nextra\nfour"_ba);
        QVERIFY(window.diff()->hunkButtons().isEmpty());  // staging is in one column
        shot(&window, QStringLiteral("git-two-columns"));
        // Read again (the file changed): still in two columns.
        t.write(QStringLiteral("f.txt"), "one\nTWO\nfour\n");
        repo->refreshNow();
        QTRY_COMPARE_WITH_TIMEOUT(window.diff()->rightKinds(), "h +. "_ba, 10000);
        window.diff()->setSideBySide(false);
        QVERIFY(window.diff()->editor()->isVisible());
    }

    // SS-01: the two columns scroll together to the pixel.
    void twoColumnsScrollTogether() {
        GitTestRepo t;
        QByteArray before, after;
        for (int i = 0; i < 300; ++i) {
            before += "line " + QByteArray::number(i) + '\n';
            after += (i % 7 == 0 ? "LINE " : "line ") + QByteArray::number(i) + '\n';
        }
        t.commit(QStringLiteral("f.txt"), before, QStringLiteral("First"));
        t.write(QStringLiteral("f.txt"), after);
        GitRepository* repo = find(t.path());
        QVERIFY(repo);
        RepositoryWindow window(repo);
        window.setAttribute(Qt::WA_DeleteOnClose, false);
        window.setAppearance(Theme::builtin(false), {}, 13);
        window.resize(900, 500);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QTRY_VERIFY_WITH_TIMEOUT(!window.diff()->kinds().isEmpty(), 10000);
        window.diff()->setSideBySide(true);
        EditorView* left = window.diff()->leftEditor();
        EditorView* right = window.diff()->rightEditor();
        QTRY_VERIFY(right->send(SCI_GETLINECOUNT) > 100);
        const double line = double(right->send(SCI_TEXTHEIGHT, 0));
        right->scrollByPixels(10 * line + 4);
        QCOMPARE(right->scrollOffset(), 4.0);
        QCOMPARE(left->scrollPosition(), right->scrollPosition());
        QCOMPARE(left->scrollOffset(), 4.0);
        left->scrollByPixels(-3);
        QCOMPARE(right->scrollPosition(), left->scrollPosition());
        QCOMPARE(right->scrollOffset(), 1.0);
    }

    // A repository where merging "other" into main conflicts in c.txt.
    static void conflicting(GitTestRepo& t) {
        t.commit(QStringLiteral("c.txt"), "start\n", QStringLiteral("First"));
        t.git({"switch", "-q", "-c", "other"});
        t.commit(QStringLiteral("c.txt"), "theirs\n", QStringLiteral("Theirs"));
        t.git({"switch", "-q", "main"});
        t.commit(QStringLiteral("c.txt"), "mine\n", QStringLiteral("Mine"));
    }

    // GT-40: a merge with conflicts: the bar, a file resolved with my side, Continue.
    void conflictsMerge() {
        GitTestRepo t;
        conflicting(t);
        t.git({"merge", "-q", "other"});  // stops with the conflict
        GitRepository* repo = find(t.path());
        QVERIFY(repo);
        RepositoryWindow window(repo);
        window.setAttribute(Qt::WA_DeleteOnClose, false);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QTRY_VERIFY_WITH_TIMEOUT(window.operationBar()->isVisible(), 10000);
        QCOMPARE(repo->operation(), GitRepository::Operation::Merge);
        QVERIFY(window.operationBar()->findChild<QLabel*>()->text().contains(QStringLiteral("1 file is in conflict")));
        shot(&window, QStringLiteral("git-conflict-bar"));
        // Continue too soon: it says so.
        window.continueOperation();
        QMessageBox* box = waitForBox(QStringLiteral("gitConflicts"));
        QVERIFY(box);
        box->close();
        window.resolveFiles({QStringLiteral("c.txt")}, 0);
        QTRY_COMPARE_WITH_TIMEOUT(t.read(QStringLiteral("c.txt")), "mine\n"_ba, 10000);
        QTRY_VERIFY_WITH_TIMEOUT(window.operationBar()->findChild<QLabel*>()->text().contains(QStringLiteral("Continue to finish")), 10000);
        window.continueOperation();
        QTRY_VERIFY_WITH_TIMEOUT(!window.operationBar()->isVisible(), 10000);
        QCOMPARE(t.git({"log", "-1", "--format=%P"}).trimmed().split(' ').size(), 2);
    }

    // GT-40: in a rebase, "mine" is the commit being put on top (git's "theirs").
    void conflictsRebase() {
        GitTestRepo t;
        conflicting(t);
        t.git({"switch", "-q", "other"});
        t.git({"rebase", "-q", "main"});  // stops: "theirs" (other's commit) against main's "mine"
        GitRepository* repo = find(t.path());
        QVERIFY(repo);
        RepositoryWindow window(repo);
        window.setAttribute(Qt::WA_DeleteOnClose, false);
        window.show();
        QTRY_VERIFY_WITH_TIMEOUT(window.operationBar()->isVisible(), 10000);
        QCOMPARE(repo->operation(), GitRepository::Operation::Rebase);
        window.resolveFiles({QStringLiteral("c.txt")}, 0);
        // Mine: the branch being rebased, other's.
        QTRY_COMPARE_WITH_TIMEOUT(t.read(QStringLiteral("c.txt")), "theirs\n"_ba, 10000);
        repo->refreshNow();
        QTRY_VERIFY_WITH_TIMEOUT(window.operationBar()->findChild<QLabel*>()->text().contains(QStringLiteral("Continue to finish")), 10000);
        window.continueOperation();
        QTRY_VERIFY_WITH_TIMEOUT(!window.operationBar()->isVisible(), 10000);
        QCOMPARE(repo->operation(), GitRepository::Operation::None);
        QCOMPARE(t.git({"log", "-2", "--format=%s"}).trimmed(), "Theirs\nMine"_ba);
    }

    // GT-40: a cherry-pick with conflicts given up.
    void conflictsAbort() {
        GitTestRepo t;
        conflicting(t);
        t.git({"cherry-pick", "other"});
        GitRepository* repo = find(t.path());
        QVERIFY(repo);
        RepositoryWindow window(repo);
        window.setAttribute(Qt::WA_DeleteOnClose, false);
        window.show();
        QTRY_VERIFY_WITH_TIMEOUT(window.operationBar()->isVisible(), 10000);
        QCOMPARE(repo->operation(), GitRepository::Operation::CherryPick);
        window.abortOperation();
        QTRY_VERIFY_WITH_TIMEOUT(!window.operationBar()->isVisible(), 10000);
        QCOMPARE(t.read(QStringLiteral("c.txt")), "mine\n"_ba);
    }

    // GT-40: in the editor, a conflict's lines tinted, and its buttons keep a side.
    void conflictsInEditor() {
        GitTestRepo t;
        conflicting(t);
        t.git({"merge", "-q", "other"});
        MainWindow w;
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        w.openFile(t.file(QStringLiteral("c.txt")));
        QTRY_VERIFY_WITH_TIMEOUT(w.currentDocument() && w.currentDocument()->conflictMarkers(), 10000);
        ConflictMarkers* markers = w.currentDocument()->conflictMarkers();
        QTRY_COMPARE_WITH_TIMEOUT(markers->conflicts().size(), 1, 10000);
        EditorView* e = w.currentDocument()->editor();
        QVERIFY(e->send(SCI_MARKERGET, 1) & (1 << EditorView::kConflictOurs));
        QVERIFY(e->send(SCI_MARKERGET, 3) & (1 << EditorView::kConflictTheirs));
        QTRY_COMPARE_WITH_TIMEOUT(markers->bars().size(), 1, 10000);
        shot(&w, QStringLiteral("git-conflict-editor"));
        // Keep Both, through the button.
        const QList<QToolButton*> buttons = markers->bars().first()->findChildren<QToolButton*>();
        QCOMPARE(buttons.size(), 3);
        buttons[2]->click();
        QCOMPARE(e->content(), "mine\ntheirs\n"_ba);
        QTRY_VERIFY_WITH_TIMEOUT(markers->conflicts().isEmpty() && markers->bars().isEmpty(), 10000);
        // One undo puts the conflict back.
        e->send(SCI_UNDO);
        markers->scanNow();
        QCOMPARE(markers->conflicts().size(), 1);
        QVERIFY(markers->keep(2, conflicts::Keep::Theirs));
        QCOMPARE(e->content(), "theirs\n"_ba);
    }

    // GT-41: Undo, one action at a time.
    void undoActions() {
        GitTestRepo t;
        t.commit(QStringLiteral("a.txt"), "a\n", QStringLiteral("First"));
        t.git({"branch", "other"});
        GitRepository* repo = find(t.path());
        QVERIFY(repo);
        RepositoryWindow window(repo);
        window.setAttribute(Qt::WA_DeleteOnClose, false);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        RepositoryWindow::setConfirmDiscardForTesting(false);
        // A read already going (the file watcher's) ends first, with what was there before:
        // only one asked for after it sees the files as they are now.
        auto refresh = [&] {
            for (int i = 0; i < 2; ++i) {
                QSignalSpy spy(repo, &GitRepository::changed);
                repo->refreshNow();
                QTRY_VERIFY_WITH_TIMEOUT(!spy.isEmpty(), 10000);
            }
        };
        QVERIFY(!window.undoAction()->isEnabled());

        // Staging, undone.
        t.write(QStringLiteral("a.txt"), "changed\n");
        refresh();
        emit window.changes()->stageRequested({QStringLiteral("a.txt")}, true);
        QTRY_COMPARE_WITH_TIMEOUT(t.git({"diff", "--cached", "--name-only"}), "a.txt\n"_ba, 10000);
        QTRY_COMPARE_WITH_TIMEOUT(window.undoAction()->text(), QStringLiteral("&Undo Stage"), 10000);
        window.undoAction()->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(t.git({"diff", "--cached", "--name-only"}).isEmpty(), 10000);

        // A commit, undone: its changes staged again.
        t.git({"add", "a.txt"});
        refresh();
        window.composer()->subject()->setText(QStringLiteral("Change a"));
        QTRY_VERIFY_WITH_TIMEOUT(window.composer()->commitButton()->isEnabled(), 10000);
        window.composer()->commitButton()->click();
        QTRY_COMPARE_WITH_TIMEOUT(t.git({"log", "-1", "--format=%s"}).trimmed(), "Change a"_ba, 10000);
        QTRY_COMPARE_WITH_TIMEOUT(window.undoAction()->text(), QStringLiteral("&Undo Commit"), 10000);
        window.undo();
        QTRY_COMPARE_WITH_TIMEOUT(t.git({"log", "-1", "--format=%s"}).trimmed(), "First"_ba, 10000);
        QCOMPARE(t.git({"diff", "--cached", "--name-only"}), "a.txt\n"_ba);

        // Discarding, undone: the file as it was.
        t.git({"reset", "-q"});
        refresh();
        emit window.changes()->discardRequested({repo->status().files});
        QTRY_COMPARE_WITH_TIMEOUT(t.read(QStringLiteral("a.txt")), "a\n"_ba, 10000);
        QTRY_COMPARE_WITH_TIMEOUT(window.undoAction()->text(), QStringLiteral("&Undo Discard"), 10000);
        window.undo();
        QTRY_COMPARE_WITH_TIMEOUT(t.read(QStringLiteral("a.txt")), "changed\n"_ba, 10000);

        // Switching branch, undone.
        t.git({"stash", "-q"});
        refresh();
        emit window.sideBar()->checkoutRequested(QStringLiteral("other"));
        QTRY_COMPARE_WITH_TIMEOUT(repo->branch(), QStringLiteral("other"), 10000);
        QTRY_COMPARE_WITH_TIMEOUT(window.undoAction()->text(), QStringLiteral("&Undo Switch Branch"), 10000);
        window.undo();
        QTRY_COMPARE_WITH_TIMEOUT(repo->branch(), QStringLiteral("main"), 10000);

        // Deleting a branch, undone.
        refresh();
        window.deleteBranch(QStringLiteral("other"));
        auto* dialog = shownDialog<GitInputDialog>(QStringLiteral("gitDeleteBranch"));
        QVERIFY(dialog);
        dialog->accept();
        QTRY_VERIFY_WITH_TIMEOUT(t.git({"branch", "--list", "other"}).isEmpty(), 10000);
        QTRY_COMPARE_WITH_TIMEOUT(window.undoAction()->text(), QStringLiteral("&Undo Delete Branch"), 10000);
        window.undo();
        QTRY_VERIFY_WITH_TIMEOUT(!t.git({"branch", "--list", "other"}).isEmpty(), 10000);
        RepositoryWindow::setConfirmDiscardForTesting(true);
    }

    // GT-42: the reflog, a file's history across a rename, a line's history, and blame (also
    // from the editor's Git menu).
    void reflogHistoryBlame() {
        GitTestRepo t;
        t.commit(QStringLiteral("old.txt"), "one\ntwo\nthree\n", QStringLiteral("Add"));
        t.commit(QStringLiteral("old.txt"), "one\nTWO\nthree\n", QStringLiteral("Change two"));
        t.git({"mv", "old.txt", "new.txt"});
        t.git({"commit", "-q", "-m", "Rename"});
        t.commit(QStringLiteral("new.txt"), "ONE\nTWO\nthree\n", QStringLiteral("Change one"));
        t.git({"switch", "-q", "-c", "side"});
        t.git({"switch", "-q", "main"});
        GitRepository* repo = find(t.path());
        QVERIFY(repo);
        RepositoryWindow window(repo);
        window.setAttribute(Qt::WA_DeleteOnClose, false);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        HistoryModel* model = window.history()->model();
        auto subjects = [&] {
            QStringList list;
            for (int r = 0; r < model->rowCount(); ++r) list << model->commit(r).subject;
            return list;
        };

        window.showReflog();
        QTRY_VERIFY_WITH_TIMEOUT(!window.history()->loading() && model->rowCount() >= 5, 10000);
        QVERIFY2(subjects().first().startsWith(QStringLiteral("checkout: moving from side to main")), qPrintable(subjects().join(u'|')));
        QVERIFY(!model->graph());

        // The file's history goes back past its rename.
        window.showFileHistory(QStringLiteral("new.txt"));
        QTRY_VERIFY_WITH_TIMEOUT(!window.history()->loading() && model->rowCount() == 4, 10000);
        QCOMPARE(subjects(), (QStringList{"Change one", "Rename", "Change two", "Add"}));

        // Line 2's history: the commits that changed it.
        window.showLineHistory(QStringLiteral("new.txt"), 2, 2);
        QTRY_VERIFY_WITH_TIMEOUT(!window.history()->loading() && model->rowCount() == 2, 10000);
        QCOMPARE(subjects(), (QStringList{"Change two", "Add"}));

        // Blame: who changed each line, the second chosen; a line's commit in the history.
        BlameView* blame = window.blame(QStringLiteral("new.txt"), 2);
        QVERIFY(blame);
        QTRY_VERIFY_WITH_TIMEOUT(blame->loaded(), 10000);
        QCOMPARE(blame->lines().size(), 3);
        QCOMPARE(blame->lines()[0].summary, QStringLiteral("Change one"));
        QCOMPARE(blame->lines()[1].summary, QStringLiteral("Change two"));
        QCOMPARE(blame->lines()[2].summary, QStringLiteral("Add"));
        QCOMPARE(blame->list()->currentItem()->text(3), QStringLiteral("2"));
        shot(blame, QStringLiteral("git-blame"));
        emit blame->list()->itemActivated(blame->list()->currentItem(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(!window.history()->loading() && model->rowCount() > 0 && model->commit(0).subject == u"Change two", 10000);
        blame->close();

        // QA-02: two files' blame asked at once: each window gets its own (one used to drop the
        // other, which stayed loading).
        t.commit(QStringLiteral("other.txt"), "a\nb\n", QStringLiteral("Other"));
        BlameView* first = window.blame(QStringLiteral("new.txt"), 1);
        BlameView* second = window.blame(QStringLiteral("other.txt"), 1);
        QTRY_VERIFY_WITH_TIMEOUT(first->loaded() && second->loaded(), 10000);
        QCOMPARE(first->lines().size(), 3);
        QCOMPARE(second->lines().size(), 2);
        first->close();
        second->close();
    }

    // GT-43: a submodule and another worktree in the side bar, opened in their own window.
    void submodulesAndWorktrees() {
        GitTestRepo t;
        t.commit(QStringLiteral("a.txt"), "a\n", QStringLiteral("First"));
        const QString bare = t.addRemote({QStringLiteral("main")});
        t.git({"-c", "protocol.file.allow=always", "submodule", "add", "-q", bare, "lib/dep"});
        t.git({"commit", "-q", "-m", "Add a submodule"});
        const QString tree = QDir(t.path()).filePath(QStringLiteral("../tree"));
        t.git({"worktree", "add", "-q", "-b", "elsewhere", tree});
        GitRepository* repo = find(t.path());
        QVERIFY(repo);
        RepositoryWindow window(repo);
        window.setAttribute(Qt::WA_DeleteOnClose, false);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QTRY_COMPARE_WITH_TIMEOUT(repo->submodules().size(), 1, 10000);
        QCOMPARE(repo->submodules().first().path, QStringLiteral("lib/dep"));
        QTRY_COMPARE_WITH_TIMEOUT(repo->worktrees().size(), 2, 10000);
        QTreeWidgetItem* sub = window.sideBar()->itemFor(GitSideBar::Kind::Submodule, QStringLiteral("lib/dep"));
        QVERIFY(sub);
        QTreeWidgetItem* worktree = nullptr;
        for (QTreeWidgetItemIterator it(window.sideBar()->tree()); *it; ++it)
            if (GitSideBar::Kind((*it)->data(0, GitSideBar::kKindRole).toInt()) == GitSideBar::Kind::Worktree) worktree = *it;
        QVERIFY(worktree);
        QCOMPARE(worktree->text(1), QStringLiteral("elsewhere"));
        QSignalSpy open(&window, &RepositoryWindow::openRepositoryRequested);
        emit window.sideBar()->tree()->itemActivated(sub, 0);
        QCOMPARE(open.size(), 1);
        QCOMPARE(QDir::cleanPath(open.first().first().toString()), QDir::cleanPath(t.file(QStringLiteral("lib/dep"))));
        emit window.sideBar()->tree()->itemActivated(worktree, 0);
        QCOMPARE(open.size(), 2);
        shot(&window, QStringLiteral("git-submodules"));
    }

    // GT-42: from the editor: Git → Blame and Who Changed This Line.
    void blameFromTheEditor() {
        GitTestRepo t;
        t.commit(QStringLiteral("a.txt"), "one\ntwo\n", QStringLiteral("First"));
        t.commit(QStringLiteral("a.txt"), "one\nTWO\n", QStringLiteral("Second"));
        MainWindow w;
        w.show();
        QVERIFY(w.openFolder(t.path()));
        w.openAt(t.file(QStringLiteral("a.txt")), 2);
        QTRY_VERIFY_WITH_TIMEOUT(w.currentDocument() && w.currentDocument()->editor()->caretLine() == 2, 10000);
        w.commands().action(QStringLiteral("git_blame"))->trigger();
        BlameView* blame = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((blame = [] {
            for (QWidget* x : QApplication::topLevelWidgets())
                if (auto* b = qobject_cast<BlameView*>(x); b && b->isVisible()) return b;
            return static_cast<BlameView*>(nullptr);
        }()) && blame->loaded(), 10000);
        QCOMPARE(blame->list()->currentItem()->text(3), QStringLiteral("2"));
        blame->close();
        w.commands().action(QStringLiteral("git_line_history"))->trigger();
        RepositoryWindow* window = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((window = RepositoryWindow::of(w.repository())) && window->showingHistory(), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!window->history()->loading() && window->history()->model()->rowCount() == 2, 10000);
        QCOMPARE(window->history()->model()->commit(0).subject, QStringLiteral("Second"));
    }
};

// GT-14: git runs this program to ask for passwords, as it runs PlumaCode.
int main(int argc, char** argv) {
    if (const std::optional<int> askpass = plumacode::remote::askpassMain(argc, argv)) return *askpass;
    QApplication app(argc, argv);
    TestGitWindow test;
    QTEST_SET_MAIN_SOURCE_PATH
    return QTest::qExec(&test, argc, argv);
}
#include "tst_gitwindow.moc"

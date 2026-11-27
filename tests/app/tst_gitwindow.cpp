// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD
//
// GT-01..GT-08: the repository window with a repository made for the test: its side bar, the
// changed files, a file's changes (numbers, colours, words), switching branches (also when
// changes are in the way), opening a file in the editor, and the branch in the editor's status
// bar with its list of branches.

#include <QAction>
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
#include "ui/CommandRegistry.h"
#include "ui/DocumentTab.h"
#include "ui/MainWindow.h"
#include "ui/QuickPanel.h"
#include "ui/StatusBar.h"
#include "ui/git/ChangesView.h"
#include "ui/git/DiffView.h"
#include "ui/git/GitSideBar.h"
#include "ui/git/RepositoryWindow.h"

using namespace plumacode;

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
        for (QWidget* w : QApplication::topLevelWidgets())
            if (qobject_cast<RepositoryWindow*>(w)) delete w;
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
        // The old and the new numbers in the margin.
        auto margin = [e](int line) {
            const sptr_t length = e->send(SCI_MARGINGETTEXT, line, 0);
            QByteArray text(length, 0);
            e->send(SCI_MARGINGETTEXT, line, reinterpret_cast<sptr_t>(text.data()));
            return text.simplified();
        };
        QCOMPARE(margin(1), QByteArray("1 1"));
        QCOMPARE(margin(4), QByteArray("4"));
        QCOMPARE(margin(5), QByteArray("4"));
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
};

QTEST_MAIN(TestGitWindow)
#include "tst_gitwindow.moc"

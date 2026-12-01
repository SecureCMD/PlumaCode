// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// F-08: a folder in the side bar. It opens from the menu, the command line or a drop, shows
// folders first without the excluded ones, opens files with a click, hides, and comes back
// with the session.

#include <QAction>
#include <QDir>
#include <QFile>
#include <QSplitter>
#include <QTemporaryDir>
#include <QTest>
#include <QTreeView>

#include "app/SessionStore.h"
#include "app/SettingsStore.h"
#include "search/FileIndexer.h"
#include "ui/DocumentTab.h"
#include "ui/MainWindow.h"
#include "ui/SideBar.h"

namespace {

bool writeFile(const QString& path, const QByteArray& bytes = "x\n") {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
}

class Window : public MainWindow {
public:
    QString folderToOpen;
    QString savePath;

protected:
    QString askOpenFolder() override { return folderToOpen; }
    QString askSavePath(DocumentTab*) override { return savePath; }
};

// The names of the rows under `parent`, once the tree has loaded them.
QStringList rows(SideBar* bar, const QModelIndex& parent) {
    QStringList names;
    const QAbstractItemModel* model = bar->tree()->model();
    for (int r = 0; r < model->rowCount(parent); ++r) names << model->index(r, 0, parent).data().toString();
    return names;
}

}  // namespace

class TestSideBar : public QObject {
    Q_OBJECT

private slots:
    void init() {
        QVERIFY(dir_.isValid());
        root_ = dir_.filePath(QStringLiteral("project-%1").arg(++count_));
        QVERIFY(writeFile(root_ + QStringLiteral("/README.md")));
        QVERIFY(writeFile(root_ + QStringLiteral("/b.txt")));
        QVERIFY(writeFile(root_ + QStringLiteral("/A.txt")));
        QVERIFY(writeFile(root_ + QStringLiteral("/debug.log")));
        QVERIFY(writeFile(root_ + QStringLiteral("/.gitignore"), "*.log\n"));
        QVERIFY(writeFile(root_ + QStringLiteral("/src/main.cpp"), "int main() {}\n"));
        QVERIFY(writeFile(root_ + QStringLiteral("/src/util/str.h")));
        QVERIFY(writeFile(root_ + QStringLiteral("/docs/guide.md")));
        QVERIFY(writeFile(root_ + QStringLiteral("/.git/HEAD")));
        QVERIFY(writeFile(root_ + QStringLiteral("/node_modules/x/index.js")));
        QVERIFY(writeFile(root_ + QStringLiteral("/src/main.o")));
        SettingsStore::setUserPathForTesting(dir_.filePath(QStringLiteral("config-%1/settings.jsonc").arg(count_)));
    }

    void openFolderShowsTheTree() {
        Window w;
        QVERIFY(!w.sideBar());
        QVERIFY(!w.isSideBarVisible());
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        w.folderToOpen = root_;
        w.commands().action(QStringLiteral("prompt_open_folder"))->trigger();
        QCOMPARE(w.folder(), root_);
        QVERIFY(w.sideBar());
        QVERIFY(w.isSideBarVisible());
        QVERIFY(w.windowTitle().contains(QFileInfo(root_).fileName()));
        SideBar* bar = w.sideBar();
        QTreeView* tree = bar->tree();
        // Folders first, then files, by name; excluded folders and files left out; what
        // .gitignore ignores is still shown.
        QTRY_COMPARE(rows(bar, tree->rootIndex()),
                     (QStringList{QStringLiteral("docs"), QStringLiteral("src"), QStringLiteral(".gitignore"),
                                  QStringLiteral("A.txt"), QStringLiteral("b.txt"), QStringLiteral("debug.log"),
                                  QStringLiteral("README.md")}));
        // A click on a folder expands it; on a file, opens it. (Indexes are looked up each
        // time: rows move while the tree loads and sorts.)
        auto index = [bar, this](const char* path) { return bar->indexOf(root_ + QString::fromUtf8(path)); };
        auto click = [tree](const QModelIndex& i) {
            QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, tree->visualRect(i).center());
        };
        QVERIFY(index("/src").isValid());
        click(index("/src"));
        QVERIFY(tree->isExpanded(index("/src")));
        QTRY_COMPARE(rows(bar, index("/src")), (QStringList{QStringLiteral("util"), QStringLiteral("main.cpp")}));
        click(index("/src/main.cpp"));
        QCOMPARE(w.currentDocument()->path(), root_ + QStringLiteral("/src/main.cpp"));
        QCOMPARE(w.documents().size(), 1);  // it took the place of the empty tab
        // Enter opens the selected file too.
        tree->setCurrentIndex(index("/README.md"));
        QTest::keyClick(tree, Qt::Key_Return);
        QCOMPARE(QFileInfo(w.currentDocument()->path()).fileName(), QStringLiteral("README.md"));
        // Clicking the folder again collapses it.
        click(index("/src"));
        QVERIFY(!tree->isExpanded(index("/src")));
        // The folder is a recent item.
        QCOMPARE(w.recentFiles().contains(root_), true);
    }

    void indexFollowsTheFolder() {
        Window w;
        w.openFiles({root_});  // a folder on the command line
        QCOMPARE(w.folder(), root_);
        plumacode::FileIndexer* index = w.fileIndex();
        QTRY_COMPARE(index->generation(), 1);
        QCOMPARE(index->files(), (QStringList{QStringLiteral(".gitignore"), QStringLiteral("A.txt"), QStringLiteral("b.txt"),
                                              QStringLiteral("README.md"), QStringLiteral("docs/guide.md"),
                                              QStringLiteral("src/main.cpp"), QStringLiteral("src/util/str.h")}));
        // Saving a new file in the folder lists it again.
        w.newDocument();
        w.savePath = root_ + QStringLiteral("/src/new.cpp");
        QVERIFY(w.save(w.currentDocument()));
        QTRY_COMPARE(index->generation(), 2);
        QVERIFY(index->files().contains(QStringLiteral("src/new.cpp")));
        // Saving it again does not.
        QVERIFY(w.save(w.currentDocument()));
        QTest::qWait(100);
        QCOMPARE(index->generation(), 2);
        // The settings' patterns apply to the index and the tree.
        QVERIFY(writeFile(dir_.filePath(QStringLiteral("config-%1/settings.jsonc").arg(count_)),
                          R"({"fileExcludePatterns": ["*.md"], "folderExcludePatterns": ["docs"]})"));
        w.settings()->reload();
        QTRY_COMPARE(index->generation(), 3);
        QVERIFY(!index->files().contains(QStringLiteral("README.md")));
        QVERIFY(!index->files().contains(QStringLiteral("docs/guide.md")));
        QVERIFY(index->files().contains(QStringLiteral("src/main.o")));  // no longer excluded
        QTRY_VERIFY(!rows(w.sideBar(), w.sideBar()->tree()->rootIndex()).contains(QStringLiteral("docs")));
        QVERIFY(!rows(w.sideBar(), w.sideBar()->tree()->rootIndex()).contains(QStringLiteral("README.md")));
        // Closing the folder empties the index and hides the side bar.
        w.commands().action(QStringLiteral("close_folder"))->trigger();
        QVERIFY(w.folder().isEmpty());
        QVERIFY(index->files().isEmpty());
        QVERIFY(!w.isSideBarVisible());
        QVERIFY(!w.windowTitle().contains(QFileInfo(root_).fileName()));
    }

    void toggleFocusAndReveal() {
        Window w;
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        // Without a folder there is nothing to show.
        w.commands().action(QStringLiteral("toggle_side_bar"))->trigger();
        QVERIFY(!w.isSideBarVisible());
        QVERIFY(w.openFolder(root_));
        QVERIFY(w.openFile(root_ + QStringLiteral("/src/util/str.h")));
        w.commands().action(QStringLiteral("toggle_side_bar"))->trigger();
        QVERIFY(!w.isSideBarVisible());
        w.commands().action(QStringLiteral("toggle_side_bar"))->trigger();
        QVERIFY(w.isSideBarVisible());
        // Reveal: the folders down to the file expand and it is selected.
        // The folders are not listed yet: revealing lists them.
        QTreeView* tree = w.sideBar()->tree();
        QVERIFY(!w.sideBar()->indexOf(root_ + QStringLiteral("/src/util/str.h")).isValid());
        // WS-17: Cmd/Ctrl+Shift+E, as VS Code; it shows a hidden side bar and puts the keys there.
        QAction* reveal = w.commands().action(QStringLiteral("reveal_in_side_bar"));
        QCOMPARE(reveal->shortcut(), QKeySequence(QStringLiteral("Ctrl+Shift+E")));
        w.commands().action(QStringLiteral("toggle_side_bar"))->trigger();
        QVERIFY(!w.isSideBarVisible());
        reveal->trigger();
        QVERIFY(w.isSideBarVisible());
        QTRY_COMPARE(w.sideBar()->pathOf(tree->currentIndex()), root_ + QStringLiteral("/src/util/str.h"));
        QTRY_VERIFY(tree->hasFocus() || !w.isActiveWindow());
        QVERIFY(tree->isExpanded(w.sideBar()->indexOf(root_ + QStringLiteral("/src"))));
        QVERIFY(tree->isExpanded(w.sideBar()->indexOf(root_ + QStringLiteral("/src/util"))));
        // Hiding it while focused gives the focus back to the document.
        w.commands().action(QStringLiteral("focus_side_bar"))->trigger();
        QTRY_VERIFY(tree->hasFocus() || !w.isActiveWindow());
        w.commands().action(QStringLiteral("toggle_side_bar"))->trigger();
        QVERIFY(!tree->hasFocus());
    }

    void sessionKeepsTheFolder() {
        const QString sessionRoot = dir_.filePath(QStringLiteral("session-%1").arg(count_));
        SessionStore store(sessionRoot);
        {
            Window w;
            w.resize(900, 600);
            w.show();
            QVERIFY(QTest::qWaitForWindowExposed(&w));
            QVERIFY(w.openFolder(root_));
            w.findChild<QSplitter*>()->setSizes({300, 600});
            w.setSideBarVisible(false);
            QVERIFY(store.save(&w, true));
        }
        auto saved = store.load();
        QVERIFY(saved);
        QCOMPARE(saved->workspace.folder, root_);
        QCOMPARE(saved->workspace.sideBar, false);
        QCOMPARE(saved->workspace.sideBarWidth, 300);
        {
            Window w;
            w.resize(900, 600);
            w.show();
            QVERIFY(QTest::qWaitForWindowExposed(&w));
            w.restoreWorkspace(saved->workspace);
            QCOMPARE(w.folder(), root_);
            QVERIFY(!w.isSideBarVisible());
            w.setSideBarVisible(true);
            QCOMPARE(w.findChild<QSplitter*>()->sizes().value(0), 300);
        }
        // A folder given on the command line wins over the session's.
        const QString other = dir_.filePath(QStringLiteral("other-%1").arg(count_));
        QVERIFY(QDir().mkpath(other));
        Window w;
        w.openFiles({other});
        w.restoreWorkspace(saved->workspace);
        QCOMPARE(w.folder(), other);
        // A folder that is gone is not opened.
        QVERIFY(QDir(other).removeRecursively());
        Window w2;
        w2.restoreWorkspace({other, true, 200});
        QVERIFY(w2.folder().isEmpty());
        QVERIFY(!w2.sideBar());
    }

private:
    QTemporaryDir dir_;
    QString root_;
    int count_ = 0;
};

QTEST_MAIN(TestSideBar)
#include "tst_sidebar.moc"

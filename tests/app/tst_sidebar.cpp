// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// F-08: a folder in the side bar. It opens from the menu, the command line or a drop, shows
// folders first without the excluded ones, opens files with a click, hides, and comes back
// with the session.

#include <QAction>
#include <QApplication>
#include <QKeyEvent>
#include <QClipboard>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QDropEvent>
#include <QUrl>
#include <QMessageBox>
#include <QPushButton>
#include <QTimer>
#include <QSplitter>
#include <QTemporaryDir>
#include <QTest>
#include <QTreeView>

#include <Scintilla.h>

#include "app/SessionStore.h"
#include "editor/EditorView.h"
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

    // FT-01: an empty folder's files made, renamed and deleted from the tree's menu; the open
    // documents follow.
    void fileOperations() {
        const QString root = dir_.filePath(QStringLiteral("empty-%1").arg(++count_));
        QVERIFY(QDir().mkpath(root));
        Window w;
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(w.openFolder(root));
        SideBar* bar = w.sideBar();
        QTreeView* tree = bar->tree();
        QTRY_VERIFY(rows(bar, tree->rootIndex()).isEmpty());

        // A right-click below the files (all there is): the root's menu.
        QStringList shown;
        QTimer::singleShot(100, [&shown] {
            if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
                for (QAction* a : menu->actions())
                    if (!a->isSeparator()) shown << a->text();
                menu->close();
            }
        });
        emit tree->customContextMenuRequested(QPoint(10, tree->viewport()->height() - 10));
        QVERIFY2(shown.contains(QStringLiteral("New &File…")) && shown.contains(QStringLiteral("New Fol&der…")), qPrintable(shown.join(u',')));
        QVERIFY(!shown.contains(QStringLiteral("&Rename…")));  // not the root

        auto menuOf = [bar](const QString& path, bool folder) {
            auto* menu = new QMenu;
            bar->fillMenu(menu, path, folder);
            return menu;
        };
        auto trigger = [&menuOf](const QString& path, bool folder, const QString& text) {
            std::unique_ptr<QMenu> menu(menuOf(path, folder));
            for (QAction* a : menu->actions())
                if (a->text() == text) {
                    a->trigger();
                    return true;
                }
            return false;
        };
        // Types `name` in the open name dialog and presses OK; its error after, if any.
        auto answer = [bar](const QString& name) -> QString {
            QDialog* dialog = bar->dialog();
            if (!dialog) return QStringLiteral("no dialog");
            dialog->findChild<QLineEdit*>()->setText(name);
            dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
            (void)QTest::qWaitFor([bar] {
                return !bar->dialog() || bar->dialog()->findChild<QLabel*>(QStringLiteral("error"))->isVisible() ||
                       bar->dialog()->findChild<QLineEdit*>()->isEnabled();
            }, 5000);
            QTest::qWait(50);
            if (!bar->dialog()) return {};
            auto* error = bar->dialog()->findChild<QLabel*>(QStringLiteral("error"));
            return error->isVisible() ? error->text() : QStringLiteral("still open");
        };

        // New File: made, opened, shown in the tree.
        QVERIFY(trigger(root, true, QStringLiteral("New &File…")));
        QVERIFY(bar->dialog());
        QVERIFY(!answer(QStringLiteral("a/b")).isEmpty());  // not a name: the dialog stays
        QVERIFY(!answer(QStringLiteral("..")).isEmpty());
        QCOMPARE(answer(QStringLiteral("notes.md")), QString());
        QVERIFY(QFileInfo(root + QStringLiteral("/notes.md")).isFile());
        QCOMPARE(w.currentDocument()->path(), root + QStringLiteral("/notes.md"));
        QTRY_COMPARE(rows(bar, tree->rootIndex()), QStringList{QStringLiteral("notes.md")});
        QTRY_COMPARE(tree->currentIndex(), bar->indexOf(root + QStringLiteral("/notes.md")));
        // Taken: told, nothing made.
        QVERIFY(trigger(root, true, QStringLiteral("New &File…")));
        QVERIFY(answer(QStringLiteral("notes.md")).contains(QStringLiteral("notes.md")));
        bar->dialog()->close();

        // New Folder, and a file in it from its menu.
        QVERIFY(trigger(root, true, QStringLiteral("New Fol&der…")));
        QCOMPARE(answer(QStringLiteral("src")), QString());
        QVERIFY(QFileInfo(root + QStringLiteral("/src")).isDir());
        QTRY_COMPARE(rows(bar, tree->rootIndex()), (QStringList{QStringLiteral("src"), QStringLiteral("notes.md")}));
        QVERIFY(trigger(root + QStringLiteral("/src"), true, QStringLiteral("New &File…")));
        QCOMPARE(answer(QStringLiteral("main.py")), QString());
        QVERIFY(QFileInfo(root + QStringLiteral("/src/main.py")).isFile());
        QTRY_VERIFY(bar->indexOf(root + QStringLiteral("/src/main.py")).isValid());
        QTRY_COMPARE(tree->currentIndex(), bar->indexOf(root + QStringLiteral("/src/main.py")));
        DocumentTab* main = w.currentDocument();
        QCOMPARE(main->path(), root + QStringLiteral("/src/main.py"));
        // A file's menu makes new ones beside it.
        QVERIFY(trigger(root + QStringLiteral("/src/main.py"), false, QStringLiteral("New &File…")));
        QCOMPARE(answer(QStringLiteral("util.py")), QString());
        QVERIFY(QFileInfo(root + QStringLiteral("/src/util.py")).isFile());

        // Rename: the name without its extension selected; the open document follows.
        DocumentTab* notes = nullptr;
        for (DocumentTab* tab : w.documents())
            if (tab->path().endsWith(QStringLiteral("notes.md"))) notes = tab;
        QVERIFY(notes);
        tree->setCurrentIndex(bar->indexOf(root + QStringLiteral("/notes.md")));
        tree->setFocus();
        // F2 is Save's too: the tree takes it before the window's shortcuts (with the window
        // active, Save won and nothing was renamed).
        for (const auto& [key, modifiers] : {std::pair{Qt::Key_F2, Qt::KeyboardModifiers()}, std::pair{Qt::Key_Delete, Qt::KeyboardModifiers()},
                                             std::pair{Qt::Key_Backspace, Qt::KeyboardModifiers(Qt::ControlModifier)}}) {
            QKeyEvent override(QEvent::ShortcutOverride, key, modifiers);
            override.ignore();
            QApplication::sendEvent(tree, &override);
            QVERIFY(override.isAccepted());
        }
        QTest::keyClick(tree, Qt::Key_F2);
        QVERIFY(bar->dialog());
        QCOMPARE(bar->dialog()->findChild<QLineEdit*>()->selectedText(), QStringLiteral("notes"));
        QVERIFY(answer(QStringLiteral("src")).contains(QStringLiteral("src")));  // taken
        QCOMPARE(answer(QStringLiteral("todo.md")), QString());
        QVERIFY(QFileInfo::exists(root + QStringLiteral("/todo.md")));
        QVERIFY(!QFileInfo::exists(root + QStringLiteral("/notes.md")));
        QCOMPARE(notes->path(), root + QStringLiteral("/todo.md"));
        QTRY_COMPARE(rows(bar, tree->rootIndex()), (QStringList{QStringLiteral("src"), QStringLiteral("todo.md")}));
        // A folder: the documents in it too.
        QVERIFY(trigger(root + QStringLiteral("/src"), true, QStringLiteral("&Rename…")));
        QCOMPARE(answer(QStringLiteral("lib")), QString());
        QCOMPARE(main->path(), root + QStringLiteral("/lib/main.py"));
        QVERIFY(QFileInfo::exists(root + QStringLiteral("/lib/main.py")));
        QTRY_COMPARE(rows(bar, tree->rootIndex()), (QStringList{QStringLiteral("lib"), QStringLiteral("todo.md")}));
        // Saved, it is written where it is now.
        main->editor()->send(SCI_ADDTEXT, 9, reinterpret_cast<sptr_t>("print(1)\n"));
        QVERIFY(w.save(main));
        QFile saved(root + QStringLiteral("/lib/main.py"));
        QVERIFY(saved.open(QIODevice::ReadOnly));
        QCOMPARE(saved.readAll(), QByteArray("print(1)\n"));
        QVERIFY(!QFileInfo::exists(root + QStringLiteral("/src")));

        // Copy Relative Path.
        QVERIFY(trigger(root + QStringLiteral("/lib/main.py"), false, QStringLiteral("Copy Relative Pat&h")));
        QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("lib/main.py"));

        // Delete asks first; Cancel leaves it.
        tree->setCurrentIndex(bar->indexOf(root + QStringLiteral("/todo.md")));
        QTest::keyClick(tree, Qt::Key_Delete);
        auto* box = qobject_cast<QMessageBox*>(bar->dialog());
        QVERIFY(box);
        QVERIFY(box->text().contains(QStringLiteral("todo.md")));
        box->button(QMessageBox::Cancel)->click();
        QTest::qWait(50);
        QVERIFY(QFileInfo::exists(root + QStringLiteral("/todo.md")));
#ifdef Q_OS_LINUX
        // To the Trash (here, one of the test's own).
        qputenv("XDG_DATA_HOME", dir_.filePath(QStringLiteral("data")).toUtf8());
        QVERIFY(trigger(root + QStringLiteral("/lib"), true, QStringLiteral("Move to &Trash")));
        box = qobject_cast<QMessageBox*>(bar->dialog());
        QVERIFY(box);
        for (QAbstractButton* b : box->buttons())
            if (box->buttonRole(b) == QMessageBox::AcceptRole) b->click();
        QTRY_VERIFY(!QFileInfo::exists(root + QStringLiteral("/lib")));
        QTRY_COMPARE(rows(bar, tree->rootIndex()), QStringList{QStringLiteral("todo.md")});
        QTRY_VERIFY(main->isMissingOnDisk());
#endif
    }

    // FT-02: several selected; moved, copied and duplicated; a drop from another program.
    void moveAndCopy() {
        const QString root = dir_.filePath(QStringLiteral("move-%1").arg(++count_));
        QVERIFY(QDir().mkpath(root + QStringLiteral("/a")));
        QVERIFY(writeFile(root + QStringLiteral("/b.txt"), "b"));
        QVERIFY(writeFile(root + QStringLiteral("/c.txt"), "c"));
        Window w;
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(w.openFolder(root));
        SideBar* bar = w.sideBar();
        QTreeView* tree = bar->tree();
        QTRY_COMPARE(rows(bar, tree->rootIndex()), (QStringList{QStringLiteral("a"), QStringLiteral("b.txt"), QStringLiteral("c.txt")}));
        QVERIFY(w.openFile(root + QStringLiteral("/b.txt")));
        DocumentTab* b = w.currentDocument();
        auto failed = [bar]() -> QString {
            auto* box = qobject_cast<QMessageBox*>(bar->dialog());
            if (!box || box->objectName() != QLatin1String("fileTreeFailedDialog")) return {};
            const QString text = box->text();
            box->close();
            return text;
        };

        // Several selected, with Command (Control) and a click: none opens.
        const int before = int(w.documents().size());
        tree->setCurrentIndex(bar->indexOf(root + QStringLiteral("/b.txt")));
        const QRect c = tree->visualRect(bar->indexOf(root + QStringLiteral("/c.txt")));
        QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::ControlModifier, c.center());
        QCOMPARE(bar->selectedPaths(), (QStringList{root + QStringLiteral("/b.txt"), root + QStringLiteral("/c.txt")}));
        QCOMPARE(int(w.documents().size()), before);
        // Their menu is for both.
        {
            QMenu menu;
            bar->fillMenu(&menu, root + QStringLiteral("/c.txt"), false);
            QStringList shown;
            for (QAction* a : menu.actions()) shown << a->text();
            QVERIFY2(shown.contains(QStringLiteral("Dupli&cate")) && !shown.contains(QStringLiteral("&Rename…")), qPrintable(shown.join(u',')));
        }

        // Moved into a folder: the open one follows.
        bar->move(bar->selectedPaths(), root + QStringLiteral("/a"));
        QTRY_VERIFY(QFileInfo::exists(root + QStringLiteral("/a/c.txt")));
        QTRY_VERIFY(QFileInfo::exists(root + QStringLiteral("/a/b.txt")));
        QVERIFY(!QFileInfo::exists(root + QStringLiteral("/b.txt")));
        QTRY_COMPARE(b->path(), root + QStringLiteral("/a/b.txt"));
        QTRY_COMPARE(rows(bar, tree->rootIndex()), QStringList{QStringLiteral("a")});
        // Never over another, nor into itself: told, and they stay.
        QVERIFY(writeFile(root + QStringLiteral("/c.txt"), "other"));
        QVERIFY(QDir().mkpath(root + QStringLiteral("/a/sub")));
        bar->move({root + QStringLiteral("/c.txt")}, root + QStringLiteral("/a"));
        QString told;
        QTRY_VERIFY(!(told = failed()).isEmpty());
        QVERIFY(told.contains(QStringLiteral("c.txt")));
        QVERIFY(QFileInfo::exists(root + QStringLiteral("/c.txt")));
        bar->move({root + QStringLiteral("/a")}, root + QStringLiteral("/a/sub"));
        QTRY_VERIFY(!failed().isEmpty());
        QVERIFY(QFileInfo::exists(root + QStringLiteral("/a/b.txt")));

        // Duplicate: beside it, "copy", then "copy 2".
        bar->duplicate({root + QStringLiteral("/a/b.txt")});
        QTRY_VERIFY(QFileInfo::exists(root + QStringLiteral("/a/b copy.txt")));
        bar->duplicate({root + QStringLiteral("/a/b.txt")});
        QTRY_VERIFY(QFileInfo::exists(root + QStringLiteral("/a/b copy 2.txt")));
        QFile copy(root + QStringLiteral("/a/b copy.txt"));
        QVERIFY(copy.open(QIODevice::ReadOnly));
        QCOMPARE(copy.readAll(), QByteArray("b"));
        // A folder with all it has, from its menu.
        {
            QMenu menu;
            tree->clearSelection();
            bar->fillMenu(&menu, root + QStringLiteral("/a"), true);
            for (QAction* a : menu.actions())
                if (a->text() == QLatin1String("Dupli&cate")) a->trigger();
        }
        // The copy goes on in the background: its files and its folder come in either order.
        QTRY_VERIFY(QFileInfo::exists(root + QStringLiteral("/a copy/b copy 2.txt")));
        QTRY_VERIFY(QFileInfo::exists(root + QStringLiteral("/a copy/sub")));
        // Copied elsewhere, it keeps its name.
        bar->copy({root + QStringLiteral("/c.txt")}, root + QStringLiteral("/a/sub"));
        QTRY_VERIFY(QFileInfo::exists(root + QStringLiteral("/a/sub/c.txt")));
        QVERIFY(QFileInfo::exists(root + QStringLiteral("/c.txt")));

        // A file dropped from another program, on a file of the folder: copied beside it.
        const QString outside = dir_.filePath(QStringLiteral("outside-%1.txt").arg(count_));
        QVERIFY(writeFile(outside, "out"));
        QTRY_VERIFY(bar->indexOf(root + QStringLiteral("/a")).isValid());
        tree->expand(bar->indexOf(root + QStringLiteral("/a")));
        QTRY_VERIFY(bar->indexOf(root + QStringLiteral("/a/b.txt")).isValid());
        const QPoint at = tree->visualRect(bar->indexOf(root + QStringLiteral("/a/b.txt"))).center();
        QMimeData mime;
        mime.setUrls({QUrl::fromLocalFile(outside)});
        QDragEnterEvent enter(at, Qt::CopyAction | Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(tree->viewport(), &enter);
        QVERIFY(enter.isAccepted());
        QDragMoveEvent moving(at, Qt::CopyAction | Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(tree->viewport(), &moving);
        QVERIFY(moving.isAccepted());
        QCOMPARE(moving.dropAction(), Qt::CopyAction);
        QDropEvent drop(at, Qt::CopyAction | Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(tree->viewport(), &drop);
        const QString dropped = root + QStringLiteral("/a/") + QFileInfo(outside).fileName();
        QTRY_VERIFY(QFileInfo::exists(dropped));
        QVERIFY(QFileInfo::exists(outside));  // copied, not moved

        // Several deleted with one question.
        tree->clearSelection();
        tree->selectionModel()->select(bar->indexOf(root + QStringLiteral("/a copy")), QItemSelectionModel::Select | QItemSelectionModel::Rows);
        tree->selectionModel()->select(bar->indexOf(root + QStringLiteral("/c.txt")), QItemSelectionModel::Select | QItemSelectionModel::Rows);
        tree->setFocus();
        QTest::keyClick(tree, Qt::Key_Delete);
        auto* box = qobject_cast<QMessageBox*>(bar->dialog());
        QVERIFY(box);
        QVERIFY2(box->text().contains(QStringLiteral("2")), qPrintable(box->text()));
#ifdef Q_OS_LINUX
        qputenv("XDG_DATA_HOME", dir_.filePath(QStringLiteral("data")).toUtf8());
        for (QAbstractButton* button : box->buttons())
            if (box->buttonRole(button) == QMessageBox::AcceptRole) button->click();
        QTRY_VERIFY(!QFileInfo::exists(root + QStringLiteral("/a copy")));
        QTRY_VERIFY(!QFileInfo::exists(root + QStringLiteral("/c.txt")));
#else
        box->button(QMessageBox::Cancel)->click();
#endif
    }

    // FT-03: the tree's operations undone, the last first, with Command+Z in the tree.
    void undo() {
        const QString root = dir_.filePath(QStringLiteral("undo-%1").arg(++count_));
        QVERIFY(QDir().mkpath(root + QStringLiteral("/a")));
        QVERIFY(writeFile(root + QStringLiteral("/b.txt"), "b"));
        Window w;
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(w.openFolder(root));
        SideBar* bar = w.sideBar();
        QTreeView* tree = bar->tree();
        QTRY_COMPARE(rows(bar, tree->rootIndex()), (QStringList{QStringLiteral("a"), QStringLiteral("b.txt")}));
        QVERIFY(w.openFile(root + QStringLiteral("/b.txt")));
        DocumentTab* b = w.currentDocument();
        QVERIFY(!bar->canUndo());

        // A move, then a move of the folder it went into: undone in the other order.
        bar->move({root + QStringLiteral("/b.txt")}, root + QStringLiteral("/a"));
        QTRY_VERIFY(QFileInfo::exists(root + QStringLiteral("/a/b.txt")));
        QTRY_VERIFY(bar->canUndo());
        QVERIFY(QDir().mkpath(root + QStringLiteral("/c")));
        bar->move({root + QStringLiteral("/a")}, root + QStringLiteral("/c"));
        QTRY_VERIFY(QFileInfo::exists(root + QStringLiteral("/c/a/b.txt")));
        QTRY_COMPARE(b->path(), root + QStringLiteral("/c/a/b.txt"));
        QTRY_COMPARE(bar->undoText(), QStringLiteral("Move"));
        {
            QMenu menu;
            bar->fillMenu(&menu, root, true);
            QCOMPARE(menu.actions().first()->text(), QStringLiteral("&Undo Move"));
        }
        tree->setFocus();
        QTest::keyClick(tree, Qt::Key_Z, Qt::ControlModifier);
        QTRY_VERIFY(QFileInfo::exists(root + QStringLiteral("/a/b.txt")));
        QTRY_COMPARE(b->path(), root + QStringLiteral("/a/b.txt"));
        QTest::keyClick(tree, Qt::Key_Z, Qt::ControlModifier);
        QTRY_VERIFY(QFileInfo::exists(root + QStringLiteral("/b.txt")));
        QTRY_COMPARE(b->path(), root + QStringLiteral("/b.txt"));
        QVERIFY(!bar->canUndo());

        // Something where it went back to: it stays, and that is told.
        bar->move({root + QStringLiteral("/b.txt")}, root + QStringLiteral("/a"));
        QTRY_VERIFY(QFileInfo::exists(root + QStringLiteral("/a/b.txt")));
        QVERIFY(writeFile(root + QStringLiteral("/b.txt"), "new"));
        QTRY_VERIFY(bar->canUndo());
        bar->undo();
        QTRY_VERIFY(qobject_cast<QMessageBox*>(bar->dialog()));
        QVERIFY(bar->dialog()->objectName() == QLatin1String("fileTreeFailedDialog"));
        bar->dialog()->close();
        QVERIFY(QFileInfo::exists(root + QStringLiteral("/a/b.txt")));
#ifdef Q_OS_LINUX
        // What was made goes to the Trash; what went to the Trash comes back (here, a Trash of the
        // test's own).
        qputenv("XDG_DATA_HOME", dir_.filePath(QStringLiteral("data")).toUtf8());
        bar->duplicate({root + QStringLiteral("/a/b.txt")});
        QTRY_VERIFY(QFileInfo::exists(root + QStringLiteral("/a/b copy.txt")));
        QTRY_COMPARE(bar->undoText(), QStringLiteral("Duplicate"));
        bar->undo();
        QTRY_VERIFY(!QFileInfo::exists(root + QStringLiteral("/a/b copy.txt")));
        QVERIFY(QFileInfo::exists(root + QStringLiteral("/a/b.txt")));
        bar->remove(root + QStringLiteral("/a"));
        auto* box = qobject_cast<QMessageBox*>(bar->dialog());
        QVERIFY(box);
        for (QAbstractButton* button : box->buttons())
            if (box->buttonRole(button) == QMessageBox::AcceptRole) button->click();
        QTRY_VERIFY(!QFileInfo::exists(root + QStringLiteral("/a")));
        QTRY_COMPARE(bar->undoText(), QStringLiteral("Delete"));
        bar->undo();
        QTRY_VERIFY(QFileInfo::exists(root + QStringLiteral("/a/b.txt")));
        // Out of the Trash, what it kept of it gone too.
        QTRY_VERIFY(!QFileInfo::exists(dir_.filePath(QStringLiteral("data/Trash/info/a.trashinfo"))));
        QVERIFY(QFileInfo::exists(dir_.filePath(QStringLiteral("data/Trash/info/b copy.txt.trashinfo"))));
#endif
    }

private:
    QTemporaryDir dir_;
    QString root_;
    int count_ = 0;
};

QTEST_MAIN(TestSideBar)
#include "tst_sidebar.moc"

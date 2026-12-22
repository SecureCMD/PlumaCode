// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// U-06, WS-01 to WS-08: several windows. New windows, paths from the system to their windows
// (WS-03), the same recent files everywhere; quitting keeps every window with its unsaved changes, closing one
// of several asks; and the session brings all of them back.

#include <QAction>
#include <QDir>
#include <QFile>
#include <QFileOpenEvent>
#include <QApplication>
#include <QGuiApplication>
#include <QLineEdit>
#include <QListWidget>
#include <QClipboard>
#include <QDialog>
#include <QLabel>
#include <QPushButton>
#include <QMenuBar>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTest>
#include <QTreeView>

#include <Scintilla.h>

#include "app/FileOpenHandler.h"
#include "app/SessionStore.h"
#include "app/SettingsStore.h"
#include "app/WindowManager.h"
#include "editor/EditorView.h"
#include "macos/MacWindows.h"
#include "ui/DocumentTab.h"
#include "ui/MainWindow.h"
#include "ui/QuickPanel.h"
#include "ui/SideBar.h"

namespace {

bool writeFile(const QString& path, const QByteArray& bytes = "x\n") {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
}

class Window : public MainWindow {
public:
    int asked = 0;
    Answer answer = Answer::Discard;
    QString folderToOpen;
    QStringList filesToOpen;

protected:
    QString askOpenFolder() override { return folderToOpen; }
    QStringList askOpenPaths() override { return filesToOpen; }
    Answer askToSave(DocumentTab*) override {
        ++asked;
        return answer;
    }
};

void type(DocumentTab* tab, const char* text) {
    tab->editor()->send(SCI_DOCUMENTEND);
    tab->editor()->send(SCI_REPLACESEL, 0, reinterpret_cast<sptr_t>(text));
}

}  // namespace

class TestWindows : public QObject {
    Q_OBJECT

private slots:
    void init() {
        QVERIFY(dir_.isValid());
        ++count_;
        files_ = dir_.filePath(QStringLiteral("files-%1").arg(count_));
        QVERIFY(writeFile(files_ + QStringLiteral("/a.txt")));
        QVERIFY(writeFile(files_ + QStringLiteral("/b.txt")));
        QVERIFY(writeFile(files_ + QStringLiteral("/project/main.cpp")));
        settings_ = dir_.filePath(QStringLiteral("config-%1/settings.jsonc").arg(count_));
        SettingsStore::setUserPathForTesting(settings_);
    }

    // On macOS, Settings… is the application menu's Preferences: no other command takes its
    // place by its text (as "Configure Tasks…" did, with Qt's heuristic).
    void onlySettingsIsPreferences() {
        MainWindow w;
        QStringList preferences;
        for (QAction* action : w.findChildren<QAction*>()) {
            if (action->menuRole() == QAction::PreferencesRole) preferences << action->text();
        }
        QCOMPARE(preferences, QStringList{QStringLiteral("Se&ttings…")});
        QCOMPARE(w.commands().action(QStringLiteral("configure_tasks"))->menuRole(), QAction::NoRole);
    }

    // A window that was in full screen comes back out of it (restored before it shows, macOS
    // left it in full screen without its title bar's buttons), and View → Toggle Full Screen
    // always gets out.
    void fullScreenIsNotRestored() {
        QByteArray geometry;
        {
            MainWindow w;
            w.show();
            QAction* toggle = w.commands().action(QStringLiteral("toggle_full_screen"));
            QVERIFY(toggle);
            toggle->trigger();
            QTRY_VERIFY(w.isFullScreen());
            geometry = w.saveGeometry();
            toggle->trigger();
            QTRY_VERIFY(!w.isFullScreen());
        }
        MainWindow again;
        again.restoreWindowGeometry(geometry);
        again.show();
        QVERIFY(!again.isFullScreen());
        QVERIFY(!(again.windowState() & Qt::WindowFullScreen));
    }

    // AB-01: About, in the Help menu, says the version and where it runs.
    void aboutInHelp() {
        MainWindow w;
        QAction* about = w.commands().action(QStringLiteral("about"));
        QVERIFY(about);
        QCOMPARE(about->menuRole(), QAction::NoRole);
        bool inHelp = false;
        for (QAction* top : w.menuBar()->actions())
            if (top->menu() && top->text().remove(u'&') == QStringLiteral("Help")) inHelp = top->menu()->actions().contains(about);
        QVERIFY(inHelp);
        const QString text = MainWindow::aboutText();
        QVERIFY2(QRegularExpression(QStringLiteral("^PlumaCode \\d+\\.\\d+\\.\\d+ \\(Qt ")).match(text).hasMatch(), qPrintable(text));
        QVERIFY(text.contains(QString::fromLatin1(qVersion())));
        // A window of its own (one at a time), with the logo; Copy puts that line on the
        // clipboard.
        w.show();
        about->trigger();
        QDialog* dialog = w.aboutDialog();
        QVERIFY(dialog && dialog->isVisible());
        about->trigger();
        QCOMPARE(w.aboutDialog(), dialog);
        auto* version = dialog->findChild<QLabel*>(QStringLiteral("aboutVersion"));
        QVERIFY(version && version->text().contains(QRegularExpression(QStringLiteral("\\d+\\.\\d+\\.\\d+"))));
        bool logo = false;
        for (QLabel* label : dialog->findChildren<QLabel*>()) logo = logo || !label->pixmap().isNull();
        QVERIFY(logo);
        QGuiApplication::clipboard()->clear();
        QTest::mouseClick(dialog->findChild<QPushButton*>(QStringLiteral("aboutCopy")), Qt::LeftButton);
        QCOMPARE(QGuiApplication::clipboard()->text(), text);
        dialog->close();
        QTRY_VERIFY(!w.aboutDialog());
        w.setClosingForQuit();
    }

    void newWindows() {
        WindowManager manager;
        MainWindow* first = manager.newWindow();
        QCOMPARE(manager.windows().size(), 1);
        QCOMPARE(manager.activeWindow(), first);
        first->commands().action(QStringLiteral("new_window"))->trigger();
        QCOMPARE(manager.windows().size(), 2);
        MainWindow* second = manager.windows().last();
        QVERIFY(second != first);
        QCOMPARE(manager.activeWindow(), second);
        QVERIFY(second->isVisible());
        QVERIFY(second->testAttribute(Qt::WA_DeleteOnClose));
        // Each window has its own folder and documents.
        QVERIFY(second->openFolder(files_ + QStringLiteral("/project")));
        QVERIFY(first->folder().isEmpty());
        QVERIFY(first->openFile(files_ + QStringLiteral("/a.txt")));
        QCOMPARE(second->documents().size(), 1);
        QVERIFY(second->currentDocument()->isUntitled());
        // Close Window: the window goes (nothing to ask: no changes).
        second->commands().action(QStringLiteral("close_window"))->trigger();
        QCOMPARE(manager.windows().size(), 1);
        QCOMPARE(manager.activeWindow(), first);
    }

    void filesGoToTheActiveWindowAndRecentFilesAreShared() {
        SessionStore store(dir_.filePath(QStringLiteral("session-%1").arg(count_)));
        WindowManager manager;
        manager.setSession(&store);
        qApp->installEventFilter(&manager);
        Window w1;
        Window w2;
        manager.add(&w1);
        manager.add(&w2);
        FileOpenHandler handler;
        handler.setManager(&manager);
        qApp->installEventFilter(&handler);
        // The window activated last gets files from the system.
        QEvent activate(QEvent::WindowActivate);
        QCoreApplication::sendEvent(&w1, &activate);
        QCOMPARE(manager.activeWindow(), &w1);
        QFileOpenEvent open(files_ + QStringLiteral("/b.txt"));
        QCoreApplication::sendEvent(qApp, &open);
        QCOMPARE(QFileInfo(w1.currentDocument()->path()).fileName(), QStringLiteral("b.txt"));
        QVERIFY(w2.currentDocument()->isUntitled());
        // Both windows list it as recent.
        QCOMPARE(w2.recentFiles().value(0), QFileInfo(files_ + QStringLiteral("/b.txt")).absoluteFilePath());
        QVERIFY(w2.openFile(files_ + QStringLiteral("/a.txt")));
        QCOMPARE(w1.recentFiles().value(0), QFileInfo(files_ + QStringLiteral("/a.txt")).absoluteFilePath());
        qApp->removeEventFilter(&handler);
        qApp->removeEventFilter(&manager);
        w1.setClosingForQuit();
        w2.setClosingForQuit();
    }

    // WS-03, D2-5, WS-16: a path from outside goes to its window: the one that has the file
    // open, the one of the innermost folder that contains it, or a new one (the active window
    // if it is empty), as VS Code; the loose files of one request share it.
    void pathsGoToTheirWindows() {
        QVERIFY(writeFile(files_ + QStringLiteral("/project/inner/deep.txt")));
        QVERIFY(writeFile(files_ + QStringLiteral("/outside/loose.txt")));
        WindowManager manager;
        qApp->installEventFilter(&manager);
        FileOpenHandler handler;
        handler.setManager(&manager);
        MainWindow* project = manager.newWindow();
        QVERIFY(project->openFolder(files_ + QStringLiteral("/project")));
        MainWindow* inner = manager.newWindow();
        QVERIFY(inner->openFolder(files_ + QStringLiteral("/project/inner")));
        MainWindow* loose = manager.newWindow();
        auto activate = [](MainWindow* w) {
            QEvent event(QEvent::WindowActivate);
            QCoreApplication::sendEvent(w, &event);
        };
        auto has = [](MainWindow* w, const QString& name) {
            for (DocumentTab* tab : w->documents())
                if (QFileInfo(tab->path()).fileName() == name) return true;
            return false;
        };
        activate(project);
        // Inside a folder: that folder's window, the innermost.
        handler.open({files_ + QStringLiteral("/project/main.cpp")});
        QVERIFY(has(project, QStringLiteral("main.cpp")));
        handler.open({files_ + QStringLiteral("/project/inner/deep.txt")});
        QVERIFY(has(inner, QStringLiteral("deep.txt")));
        QVERIFY(!has(project, QStringLiteral("deep.txt")));
        // Outside every folder, with the empty window active: that window.
        activate(loose);
        handler.open({files_ + QStringLiteral("/outside/loose.txt")});
        QVERIFY(has(loose, QStringLiteral("loose.txt")));
        QCOMPARE(manager.windows().size(), 3);
        // Open already: where it is, even if another window would take it now.
        QVERIFY(project->openFile(files_ + QStringLiteral("/a.txt")));
        activate(loose);
        handler.open({files_ + QStringLiteral("/a.txt")});
        QCOMPARE(project->documents().size(), 2);  // main.cpp and a.txt, once
        QVERIFY(!has(loose, QStringLiteral("a.txt")));
        // A folder that has its window: that window, no new one.
        handler.open({files_ + QStringLiteral("/project/inner")});
        QCOMPARE(manager.windows().size(), 3);
        // Activation comes from the system: offscreen sends none (the active one stays), Cocoa
        // with the app in front (GitHub's macOS runners) activates the folder's window at once.
        QVERIFY(manager.activeWindow() == loose || manager.activeWindow() == inner);
        // Loose files with no empty window active: a new window, one for all of them, even
        // with a window of loose files open ("Open With" from Finder).
        activate(loose);
        handler.open({files_ + QStringLiteral("/b.txt"), files_ + QStringLiteral("/outside/other.txt")});
        QCOMPARE(manager.windows().size(), 4);
        MainWindow* made = manager.windows().last();
        QVERIFY(made != project && made != inner && made != loose);
        QVERIFY(has(made, QStringLiteral("b.txt")));
        QVERIFY(has(made, QStringLiteral("other.txt")));
        QVERIFY(!has(loose, QStringLiteral("b.txt")));
        // A folder, with a window that is not empty active: a new window too.
        QVERIFY(writeFile(files_ + QStringLiteral("/second/s.txt")));
        handler.open({files_ + QStringLiteral("/second")});
        QCOMPARE(manager.windows().size(), 5);
        QCOMPARE(QFileInfo(manager.windows().last()->folder()).fileName(), QStringLiteral("second"));
        qApp->removeEventFilter(&manager);
        for (MainWindow* w : manager.windows()) w->setClosingForQuit();
    }

    // WS-09: from window to window, and a list of them.
    void switchingWindows() {
        WindowManager manager;
        MainWindow* one = manager.newWindow();
        MainWindow* two = manager.newWindow();
        QVERIFY(two->openFolder(files_ + QStringLiteral("/project")));
        for (MainWindow* w : {one, two}) {
            w->show();
            QVERIFY(QTest::qWaitForWindowExposed(w));
        }
        one->activateWindow();
        one->commands().action(QStringLiteral("switch_window"))->trigger();
        QuickPanel* panel = one->windowListPanel();
        QVERIFY(panel && panel->isOpen());
        QCOMPARE(panel->shown().size(), 2);
        QStringList names;
        for (const QuickPanel::Item& item : panel->shown()) names << item.text;
        QVERIFY2(names.contains(QStringLiteral("project")), qPrintable(names.join(u'|')));
        QTest::keyClicks(panel->field(), QStringLiteral("project"));
        QTest::keyClick(panel->field(), Qt::Key_Return);
        if (one->isActiveWindow() || QGuiApplication::platformName() == QLatin1String("offscreen"))
            QTRY_COMPARE(QApplication::activeWindow(), two);
        one->commands().action(QStringLiteral("next_window"))->trigger();  // nothing to check where windows cannot be activated
        for (MainWindow* w : manager.windows()) w->setClosingForQuit();
    }

    // WS-10: an empty window starts with what to open: new file, open, the recent folders and
    // files; the recent menu lists the folders first; a recent folder goes to its window.
    void startScreenAndRecentFolders() {
        WindowManager manager;
        MainWindow* w = manager.newWindow();
        const QString project = QFileInfo(files_ + QStringLiteral("/project")).canonicalFilePath();
        const QString a = QFileInfo(files_ + QStringLiteral("/a.txt")).absoluteFilePath();
        w->setRecentFiles({a, project});
        w->show();
        QVERIFY(QTest::qWaitForWindowExposed(w));
        w->showStartScreen();
        QWidget* start = w->startScreen();
        QVERIFY(start && start->isVisible());
        auto* list = start->findChild<QListWidget*>();
        QStringList texts;
        for (int i = 0; i < list->count(); ++i) texts << list->item(i)->text().trimmed();
        const qsizetype folders = texts.indexOf(QStringLiteral("Recent folders"));
        const qsizetype filesAt = texts.indexOf(QStringLiteral("Recent files"));
        QVERIFY2(folders > 0 && filesAt > folders, qPrintable(texts.join(u'|')));
        // Choosing the recent folder opens it here (this window has none), and the list goes.
        for (int i = 0; i < list->count(); ++i)
            if (list->item(i)->data(Qt::UserRole).toString() == project) list->setCurrentRow(i);
        emit list->itemActivated(list->currentItem());
        QCOMPARE(w->folder(), project);
        QVERIFY(!start->isVisible());
        // Another window: the same recent folder brings this one to the front, no second one.
        MainWindow* other = manager.newWindow();
        other->openRecent(project);
        QVERIFY(other->folder().isEmpty());
        // Esc: to the empty document.
        other->show();
        QVERIFY(QTest::qWaitForWindowExposed(other));
        other->showStartScreen();
        QTest::keyClick(other->startScreen()->findChild<QListWidget*>(), Qt::Key_Escape);
        QVERIFY(!other->startScreen()->isVisible());
        // A file opened from outside (Finder, `open -a`) while it shows goes in front of it,
        // also one that is read in the background.
        for (const qint64 size : {qint64(10), qint64(64) << 20}) {
            const QString path = files_ + QStringLiteral("/opened-%1.txt").arg(size);
            {
                QFile f(path);
                QVERIFY(f.open(QIODevice::WriteOnly));
                QByteArray line(79, 'x');
                line += '\n';
                for (qint64 written = 0; written < size; written += line.size()) f.write(line);
            }
            MainWindow* third = manager.newWindow();
            third->show();
            QVERIFY(QTest::qWaitForWindowExposed(third));
            third->showStartScreen();
            QVERIFY(third->startScreen()->isVisible());
            third->openFiles({path});
            QTRY_VERIFY_WITH_TIMEOUT(third->currentDocument() && !third->currentDocument()->isLoading(), 20000);
            QVERIFY2(!third->startScreen()->isVisible(), qPrintable(QString::number(size)));
        }
        for (MainWindow* window : manager.windows()) window->setClosingForQuit();
    }

    // WS-11: a tab to another window, or to a new one, unsaved changes included.
    void movingTabsBetweenWindows() {
        WindowManager manager;
        MainWindow* one = manager.newWindow();
        MainWindow* two = manager.newWindow();
        QVERIFY(one->openFile(files_ + QStringLiteral("/a.txt")));
        DocumentTab* a = one->currentDocument();
        a->editor()->send(SCI_GOTOLINE, 0);
        QVERIFY(one->moveToWindow(a, two));
        QCOMPARE(two->currentDocument()->fileName(), QStringLiteral("a.txt"));
        QVERIFY(!two->currentDocument()->isModified());
        for (DocumentTab* tab : one->documents()) QVERIFY(tab->fileName() != QLatin1String("a.txt"));
        // An unsaved draft: to a new window, as it is, still unsaved.
        DocumentTab* draft = one->newDocument();
        type(draft, "a draft");
        QVERIFY(one->moveToWindow(draft, nullptr));
        QCOMPARE(manager.windows().size(), 3);
        MainWindow* made = manager.windows().last();
        QCOMPARE(made->currentDocument()->content(), QByteArray("a draft"));
        QVERIFY(made->currentDocument()->isModified());
        for (DocumentTab* tab : one->documents()) QVERIFY(tab->content() != QByteArray("a draft"));
        made->currentDocument()->editor()->send(SCI_SETSAVEPOINT);
        for (MainWindow* window : manager.windows()) window->setClosingForQuit();
    }

    // WS-02: File > Open in New Window, and the side bar's context menu.
    void openInNewWindow() {
        WindowManager manager;
        Window w;
        manager.add(&w);
        w.folderToOpen = files_ + QStringLiteral("/project");
        w.commands().action(QStringLiteral("open_folder_in_new_window"))->trigger();
        QCOMPARE(manager.windows().size(), 2);
        MainWindow* project = manager.windows().last();
        QCOMPARE(project->folder(), QFileInfo(files_ + QStringLiteral("/project")).canonicalFilePath());
        QVERIFY(w.folder().isEmpty());
        // The same folder again: its window, not another.
        w.commands().action(QStringLiteral("open_folder_in_new_window"))->trigger();
        QCOMPARE(manager.windows().size(), 2);
        w.filesToOpen = {files_ + QStringLiteral("/a.txt")};
        w.commands().action(QStringLiteral("open_file_in_new_window"))->trigger();
        QCOMPARE(manager.windows().size(), 3);
        QCOMPARE(QFileInfo(manager.windows().last()->currentDocument()->path()).fileName(), QStringLiteral("a.txt"));
        QVERIFY(w.currentDocument()->isUntitled());
        // From the side bar.
        QVERIFY(writeFile(files_ + QStringLiteral("/project/sub/x.txt")));
        emit project->sideBar()->openInNewWindowRequested(files_ + QStringLiteral("/project/sub"), true);
        QCOMPARE(manager.windows().size(), 4);
        QCOMPARE(manager.windows().last()->folder(), QFileInfo(files_ + QStringLiteral("/project/sub")).canonicalFilePath());
        emit project->sideBar()->openInNewWindowRequested(files_ + QStringLiteral("/project/main.cpp"), false);
        QCOMPARE(manager.windows().size(), 5);
        QCOMPARE(manager.windows().last()->currentDocument()->fileName(), QStringLiteral("main.cpp"));
        for (MainWindow* window : manager.windows()) window->setClosingForQuit();
    }

    // WS-16: File > Open Folder takes an empty window; otherwise a new one, as VS Code.
    void openFolderInANewWindow() {
        WindowManager manager;
        Window w;
        manager.add(&w);
        QVERIFY(w.isEmptyWorkspace());
        QVERIFY(writeFile(files_ + QStringLiteral("/f1/x.txt")));
        QVERIFY(writeFile(files_ + QStringLiteral("/f2/y.txt")));
        w.folderToOpen = files_ + QStringLiteral("/f1");
        w.commands().action(QStringLiteral("prompt_open_folder"))->trigger();
        QCOMPARE(manager.windows().size(), 1);
        QCOMPARE(QFileInfo(w.folder()).fileName(), QStringLiteral("f1"));
        QVERIFY(!w.isEmptyWorkspace());
        // With a folder: a new window.
        w.folderToOpen = files_ + QStringLiteral("/f2");
        w.commands().action(QStringLiteral("prompt_open_folder"))->trigger();
        QCOMPARE(manager.windows().size(), 2);
        QCOMPARE(QFileInfo(manager.windows().last()->folder()).fileName(), QStringLiteral("f2"));
        QCOMPARE(QFileInfo(w.folder()).fileName(), QStringLiteral("f1"));
        // A folder that has a window: that window.
        w.commands().action(QStringLiteral("prompt_open_folder"))->trigger();
        QCOMPARE(manager.windows().size(), 2);
        // Loose files open (no folder): a new window too.
        Window loose;
        manager.add(&loose);
        QVERIFY(loose.openFile(files_ + QStringLiteral("/a.txt")));
        QVERIFY(!loose.isEmptyWorkspace());
        QVERIFY(writeFile(files_ + QStringLiteral("/f3/z.txt")));
        loose.folderToOpen = files_ + QStringLiteral("/f3");
        loose.commands().action(QStringLiteral("prompt_open_folder"))->trigger();
        QCOMPARE(manager.windows().size(), 4);
        QVERIFY(loose.folder().isEmpty());
        for (MainWindow* window : manager.windows()) window->setClosingForQuit();
    }

    // Quitting keeps every window, with its unsaved changes, without asking; the next start
    // brings them all back.
    void quitKeepsEveryWindow() {
        SessionStore store(dir_.filePath(QStringLiteral("session-%1").arg(count_)));
        {
            WindowManager manager;
            manager.setSession(&store);
            Window w1;
            Window w2;
            manager.add(&w1);
            manager.add(&w2);
            QVERIFY(w1.openFile(files_ + QStringLiteral("/a.txt")));
            type(w1.newDocument(), "scratch in window 1");
            QVERIFY(w2.openFolder(files_ + QStringLiteral("/project")));
            QVERIFY(w2.openFile(files_ + QStringLiteral("/project/main.cpp")));
            type(w2.currentDocument(), "// edited\n");
            QVERIFY(manager.prepareQuit());
            QVERIFY(w1.close());
            QVERIFY(w2.close());
            QCOMPARE(w1.asked + w2.asked, 0);
        }
        const QList<SessionStore::Session> saved = store.loadAll();
        QCOMPARE(saved.size(), 2);
        QCOMPARE(saved[0].tabs.size(), 2);
        QCOMPARE(saved[0].tabs[1].doc.text, QByteArray("scratch in window 1"));
        QCOMPARE(saved[1].workspace.folder, files_ + QStringLiteral("/project"));
        QCOMPARE(saved[1].tabs.size(), 1);
        QVERIFY(saved[1].tabs[0].modified);
        QVERIFY(saved[1].tabs[0].doc.text.endsWith("// edited\n"));
        // Back as they were.
        Window r1;
        Window r2;
        r1.restoreWorkspace(saved[0].workspace);
        r1.restoreSession(saved[0].tabs, saved[0].current);
        r2.restoreWorkspace(saved[1].workspace);
        r2.restoreSession(saved[1].tabs, saved[1].current);
        QCOMPARE(r1.documents().size(), 2);
        QCOMPARE(r1.currentDocument()->content(), QByteArray("scratch in window 1"));
        QCOMPARE(r2.folder(), files_ + QStringLiteral("/project"));
        QVERIFY(r2.currentDocument()->isModified());
        // A session from before there were several windows is one window.
        QVERIFY(writeFile(store.root() + QStringLiteral("/session.json"),
                          R"({"version": 1, "current": 0, "tabs": [{"path": "x.txt"}], "workspace": {"folder": "/tmp"}})"));
        QCOMPARE(store.loadAll().size(), 1);
        QCOMPARE(store.loadAll().first().workspace.folder, QStringLiteral("/tmp"));
    }

    // Closing one of several windows asks about its changes (it will not be in the session);
    // closing the last one keeps them (hot exit).
    void closingOneOfSeveral() {
        SessionStore store(dir_.filePath(QStringLiteral("session-%1").arg(count_)));
        WindowManager manager;
        manager.setSession(&store);
        Window w1;
        Window w2;
        manager.add(&w1);
        manager.add(&w2);
        type(w1.currentDocument(), "one");
        type(w2.currentDocument(), "two");
        w1.answer = MainWindow::Answer::Cancel;
        QVERIFY(!w1.close());
        QCOMPARE(w1.asked, 1);
        QCOMPARE(manager.windows().size(), 2);
        w1.answer = MainWindow::Answer::Discard;
        QVERIFY(w1.close());
        QCOMPARE(manager.windows().size(), 1);
        QVERIFY(w2.close());
        QCOMPARE(w2.asked, 0);
        const QList<SessionStore::Session> saved = store.loadAll();
        QCOMPARE(saved.size(), 1);
        QCOMPARE(saved[0].tabs.value(0).doc.text, QByteArray("two"));
    }

    // WS-04, WS-06: closing a window with a folder (others stay) keeps its state with the
    // folder, unsaved changes included with hot exit, without asking; opening the folder again
    // in a window of its own brings it back, once.
    void folderKeepsItsState() {
        QVERIFY(writeFile(files_ + QStringLiteral("/project/sub/x.txt")));
        SessionStore store(dir_.filePath(QStringLiteral("session-%1").arg(count_)));
        WindowManager manager;
        manager.setSession(&store);
        Window other;  // stays open: closing the next one is closing one of several
        manager.add(&other);
        const QString project = QFileInfo(files_ + QStringLiteral("/project")).canonicalFilePath();
        auto* w = new Window;
        w->setAttribute(Qt::WA_DeleteOnClose);
        manager.add(w);
        w->resize(900, 600);
        w->show();
        QVERIFY(QTest::qWaitForWindowExposed(w));
        QVERIFY(w->openFolder(project));
        QVERIFY(w->openFile(project + QStringLiteral("/main.cpp")));
        w->newDocument();
        type(w->currentDocument(), "draft");
        w->commands().action(QStringLiteral("split_right"))->trigger();
        QTRY_VERIFY(w->sideBar()->indexOf(project + QStringLiteral("/sub")).isValid());
        w->sideBar()->tree()->expand(w->sideBar()->indexOf(project + QStringLiteral("/sub")));
        QCOMPARE(w->sideBar()->expandedFolders(), QStringList{QStringLiteral("sub")});
        QVERIFY(w->close());
        QCOMPARE(w->asked, 0);
        QVERIFY(QFileInfo::exists(store.folderRoot(project) + QStringLiteral("/session.json")));

        auto* again = new Window;
        again->setAttribute(Qt::WA_DeleteOnClose);
        manager.add(again);
        again->show();
        QVERIFY(QTest::qWaitForWindowExposed(again));
        QVERIFY(again->openFolder(project));
        QCOMPARE(again->groupCount(), 2);
        QCOMPARE(again->documents().size(), 2);
        bool draft = false;
        for (DocumentTab* tab : again->documents())
            if (tab->isUntitled() && tab->content() == "draft") draft = tab->isModified();
        QVERIFY(draft);
        QTRY_VERIFY(again->sideBar()->indexOf(project + QStringLiteral("/sub")).isValid() &&
                    again->sideBar()->tree()->isExpanded(again->sideBar()->indexOf(project + QStringLiteral("/sub"))));
        // Once: the state is forgotten until the window closes again.
        QVERIFY(!QFileInfo::exists(store.folderRoot(project)));

        // Without hot exit: it asks, and keeps the files (not the unsaved text).
        QVERIFY(writeFile(settings_, R"({"hotExit": false})"));
        again->settings()->reload();
        again->answer = MainWindow::Answer::Discard;
        QVERIFY(again->close());
        QCOMPARE(again->asked, 1);
        const auto kept = SessionStore(store.folderRoot(project)).load();
        QVERIFY(kept);
        QCOMPARE(kept->tabs.size(), 1);  // main.cpp: the draft was discarded
        other.setClosingForQuit();
    }

    // Without hot exit, quitting asks in each window, and cancelling keeps them all open, also
    // when the system asks to quit.
    void quitWithoutHotExit() {
        QVERIFY(writeFile(settings_, R"({"hotExit": false})"));
        SessionStore store(dir_.filePath(QStringLiteral("session-%1").arg(count_)));
        WindowManager manager;
        manager.setSession(&store);
        Window w1;
        Window w2;
        manager.add(&w1);
        manager.add(&w2);
        type(w1.currentDocument(), "one");
        type(w2.currentDocument(), "two");
        w2.answer = MainWindow::Answer::Cancel;
        QVERIFY(!manager.prepareQuit());
        QCOMPARE(w1.asked, 1);
        QCOMPARE(w2.asked, 1);
        // The system's request is turned down the same way.
        qApp->installEventFilter(&manager);
        QEvent quit(QEvent::Quit);
        QCoreApplication::sendEvent(qApp, &quit);
        QVERIFY(!quit.isAccepted());
        qApp->removeEventFilter(&manager);
        QCOMPARE(w2.asked, 2);
        QCOMPARE(manager.windows().size(), 2);
        // Answered: the open files are remembered, not the discarded text.
        w2.answer = MainWindow::Answer::Discard;
        QVERIFY(manager.prepareQuit());
        QVERIFY(w1.close());
        QVERIFY(w2.close());
        QCOMPARE(store.loadAll().size(), 2);
        QVERIFY(store.loadAll().first().tabs.isEmpty());
    }

    // MAC-06: the windows can be tabs of one another (Window → Merge All Windows), and the
    // Window menu has Minimize and Zoom.
    void windowTabsAndMenu() {
        WindowManager manager;
        MainWindow* first = manager.newWindow();
        first->show();
        QVERIFY(first->commands().action(QStringLiteral("minimize")));
        QVERIFY(first->commands().action(QStringLiteral("zoom_window")));
#ifdef Q_OS_MACOS
        if (QGuiApplication::platformName() == QLatin1String("cocoa")) {
            QVERIFY(mac::windowTabsAllowed(first));
            QCOMPARE(mac::windowTabbingIdentifier(first), QStringLiteral("PlumaCode"));
            MainWindow* second = manager.newWindow();
            second->show();
            QVERIFY(mac::windowTabsAllowed(second));
            // Shown again (Qt may make a new native window): still allowed.
            second->hide();
            second->show();
            QVERIFY(mac::windowTabsAllowed(second));
            QVERIFY(first->commands().action(QStringLiteral("bring_all_to_front")));
        }
#else
        QVERIFY(!mac::windowTabsAllowed(first));
#endif
    }

private:
    QTemporaryDir dir_;
    QString files_;
    QString settings_;
    int count_ = 0;
};

QTEST_MAIN(TestWindows)
#include "tst_windows.moc"

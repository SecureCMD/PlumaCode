// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD
//
// U-06: several windows. New windows, files from the system to the active one, the same
// recent files everywhere; quitting keeps every window with its unsaved changes, closing one
// of several asks; and the session brings all of them back.

#include <QAction>
#include <QDir>
#include <QFile>
#include <QFileOpenEvent>
#include <QGuiApplication>
#include <QTemporaryDir>
#include <QTest>

#include <Scintilla.h>

#include "app/FileOpenHandler.h"
#include "app/SessionStore.h"
#include "app/SettingsStore.h"
#include "app/WindowManager.h"
#include "editor/EditorView.h"
#include "macos/MacWindows.h"
#include "ui/DocumentTab.h"
#include "ui/MainWindow.h"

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

protected:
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

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Session (F-06) and recent files (F-07): closing keeps the tabs and their unsaved changes
// without asking (hot exit), and the next start brings them back as they were.

#include <QAction>
#include <QDir>
#include <QFile>
#include <QMenu>
#include <QMenuBar>
#include <QTemporaryDir>
#include <QTest>

#include <Scintilla.h>

#include "app/SessionStore.h"
#include "app/SettingsStore.h"
#include "editor/EditorView.h"
#include "ui/DocumentTab.h"
#include "ui/MainWindow.h"

namespace {

bool writeFile(const QString& path, const QByteArray& bytes) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
}

QByteArray readFile(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

// A window whose prompts are answered by the test.
class Window : public MainWindow {
public:
    int asked = 0;

protected:
    Answer askToSave(DocumentTab*) override {
        ++asked;
        return Answer::Discard;
    }
};

QStringList tabPaths(const MainWindow& w) {
    QStringList out;
    for (DocumentTab* tab : w.documents()) out << (tab->isUntitled() ? QStringLiteral("(untitled)") : QFileInfo(tab->path()).fileName());
    return out;
}

void typeAtEnd(DocumentTab* tab, const char* text) {
    EditorView* e = tab->editor();
    e->send(SCI_DOCUMENTEND);
    e->send(SCI_REPLACESEL, 0, reinterpret_cast<sptr_t>(text));
}

}  // namespace

class TestSession : public QObject {
    Q_OBJECT

private slots:
    void init() {
        QVERIFY(dir_.isValid());
        root_ = dir_.filePath(QStringLiteral("session-%1").arg(++count_));
        files_ = dir_.filePath(QStringLiteral("files-%1").arg(count_));
        QVERIFY(QDir().mkpath(files_));
        // Default settings (hot exit on) in a folder of this test.
        SettingsStore::setUserPathForTesting(dir_.filePath(QStringLiteral("config-%1/settings.jsonc").arg(count_)));
    }

    void hotExitKeepsEverything() {
        const QString a = files_ + QStringLiteral("/a.txt");
        const QString b = files_ + QStringLiteral("/b.py");
        const QString notes = files_ + QStringLiteral("/notes.md");
        QVERIFY(writeFile(a, "alpha\nbeta\ngamma\n"));
        QVERIFY(writeFile(b, "x = 1\n"));
        QVERIFY(writeFile(notes, "# Notes\n\ntext\n"));
        SessionStore store(root_);
        {
            Window w;
            w.setSession(&store);
            QVERIFY(w.openFile(a));
            w.currentDocument()->editor()->send(SCI_SETSEL, 6, 10);  // "beta"
            QVERIFY(w.openFile(b));
            typeAtEnd(w.currentDocument(), "y = 2\n");  // unsaved
            DocumentTab* untitled = w.newDocument();
            typeAtEnd(untitled, "scratch");  // unsaved, never saved
            w.newDocument();  // empty: not kept
            QVERIFY(w.openFile(notes));
            QVERIFY(w.currentDocument()->isMarkdownView());
            QVERIFY(w.toggleMarkdownMode());  // source
            w.tabs()->setCurrentIndex(1);      // b.py
            QVERIFY(w.close());
            QCOMPARE(w.asked, 0);  // hot exit: nothing asked
        }
        // The files on disk are untouched.
        QCOMPARE(readFile(b), QByteArray("x = 1\n"));

        const auto saved = store.load();
        QVERIFY(saved);
        QCOMPARE(saved->tabs.size(), 4);
        QCOMPARE(saved->current, 1);
        Window w2;
        w2.restoreSession(saved->tabs, saved->current);
        QCOMPARE(tabPaths(w2), (QStringList{QStringLiteral("a.txt"), QStringLiteral("b.py"), QStringLiteral("(untitled)"),
                                            QStringLiteral("notes.md")}));
        QList<DocumentTab*> docs = w2.documents();
        QCOMPARE(w2.currentDocument(), docs[1]);
        // a.txt: as saved, with its selection.
        QVERIFY(!docs[0]->isModified());
        QCOMPARE(docs[0]->editor()->send(SCI_GETSELECTIONSTART), 6);
        QCOMPARE(docs[0]->editor()->send(SCI_GETSELECTIONEND), 10);
        // b.py: the unsaved change, still unsaved, still Python.
        QVERIFY(docs[1]->isModified());
        QCOMPARE(docs[1]->content(), QByteArray("x = 1\ny = 2\n"));
        QCOMPARE(docs[1]->language().name, QStringLiteral("Python"));
        // The untitled scratch.
        QVERIFY(docs[2]->isUntitled());
        QVERIFY(docs[2]->isModified());
        QCOMPARE(docs[2]->content(), QByteArray("scratch"));
        // notes.md: in source mode, as it was left.
        QVERIFY(docs[3]->isMarkdownView());
        QVERIFY(docs[3]->markdownSourceMode());
        // Saving now writes the restored text.
        QVERIFY(w2.save(docs[1]));
        QCOMPARE(readFile(b), QByteArray("x = 1\ny = 2\n"));
    }

    // UH-01: undo goes on where it was left, as in Sublime Text: through the saved state (not
    // modified there), into a file kept unchanged since; a file that changed on disk keeps the
    // history of its unsaved text, never "unmodified" again, and one read again from a changed
    // file has none.
    void undoComesBack() {
        const QString a = files_ + QStringLiteral("/a.txt");
        const QString b = files_ + QStringLiteral("/b.txt");
        const QString c = files_ + QStringLiteral("/c.txt");
        const QString d = files_ + QStringLiteral("/d.txt");
        QVERIFY(writeFile(a, "one\n"));
        QVERIFY(writeFile(b, "x\n"));
        QVERIFY(writeFile(c, "c\n"));
        QVERIFY(writeFile(d, "d\n"));
        SessionStore store(root_);
        {
            Window w;
            w.setSession(&store);
            QVERIFY(w.openFile(a));
            typeAtEnd(w.currentDocument(), "two\n");
            QVERIFY(w.save(w.currentDocument()));
            typeAtEnd(w.currentDocument(), "three\n");
            QVERIFY(w.openFile(b));
            typeAtEnd(w.currentDocument(), "y\n");
            QVERIFY(w.save(w.currentDocument()));
            QVERIFY(w.openFile(c));
            typeAtEnd(w.currentDocument(), "more");
            QVERIFY(w.openFile(d));
            typeAtEnd(w.currentDocument(), "e\n");
            QVERIFY(w.save(w.currentDocument()));
            DocumentTab* untitled = w.newDocument();
            typeAtEnd(untitled, "scratch");
            QVERIFY(w.close());
        }
        QTest::qWait(20);  // another modification time
        QVERIFY(writeFile(c, "changed\n"));
        QVERIFY(writeFile(d, "d\ne\nf\n"));
        const auto saved = store.load();
        QVERIFY(saved);
        Window w2;
        w2.restoreSession(saved->tabs, saved->current);
        const QList<DocumentTab*> docs = w2.documents();
        QCOMPARE(docs.size(), 5);
        auto undo = [](DocumentTab* tab) { tab->editor()->send(SCI_UNDO); };
        // a.txt: unsaved "three", then the saved state, then before it.
        QCOMPARE(docs[0]->content(), QByteArray("one\ntwo\nthree\n"));
        QVERIFY(docs[0]->isModified());
        undo(docs[0]);
        QCOMPARE(docs[0]->content(), QByteArray("one\ntwo\n"));
        QVERIFY(!docs[0]->isModified());
        undo(docs[0]);
        QCOMPARE(docs[0]->content(), QByteArray("one\n"));
        QVERIFY(docs[0]->isModified());
        docs[0]->editor()->send(SCI_REDO);
        QVERIFY(!docs[0]->isModified());
        // b.txt, saved: read from its file again, with its history.
        QVERIFY(!docs[1]->isModified());
        undo(docs[1]);
        QCOMPARE(docs[1]->content(), QByteArray("x\n"));
        QVERIFY(docs[1]->isModified());
        // c.txt changed on disk: its unsaved text undoes, and stays modified.
        QCOMPARE(docs[2]->content(), QByteArray("c\nmore"));
        undo(docs[2]);
        QCOMPARE(docs[2]->content(), QByteArray("c\n"));
        QVERIFY(docs[2]->isModified());
        // d.txt changed on disk, and it had no unsaved text: the file's text, no history.
        QCOMPARE(docs[3]->content(), QByteArray("d\ne\nf\n"));
        QVERIFY(!docs[3]->editor()->send(SCI_CANUNDO));
        // The untitled one: back to empty.
        undo(docs[4]);
        QCOMPARE(docs[4]->content(), QByteArray());
        QVERIFY(!docs[4]->isModified());
    }

    // RD-05: the order of use (Ctrl+Tab's list) comes back with the tabs.
    void orderOfUseIsKept() {
        SessionStore store(root_);
        {
            Window w;
            w.setSession(&store);
            for (const char* name : {"a.txt", "b.txt", "c.txt", "d.txt"}) {
                QVERIFY(writeFile(files_ + u'/' + QLatin1String(name), "x"));
                QVERIFY(w.openFile(files_ + u'/' + QLatin1String(name)));
            }
            // Used: b, then d, then a, then c (current).
            w.tabs()->setCurrentIndex(1);
            w.tabs()->setCurrentIndex(3);
            w.tabs()->setCurrentIndex(0);
            w.tabs()->setCurrentIndex(2);
            QVERIFY(w.close());
        }
        const auto saved = store.load();
        QVERIFY(saved);
        Window w2;
        w2.restoreSession(saved->tabs, saved->current);
        QStringList names;
        for (DocumentTab* tab : w2.recentTabs()) names << tab->fileName();
        QCOMPARE(names, (QStringList{QStringLiteral("c.txt"), QStringLiteral("a.txt"), QStringLiteral("d.txt"),
                                     QStringLiteral("b.txt")}));
    }

    void wordWrapIsKeptForTheWindow() {
        // E-08: a window that turned word wrap on or off keeps it in the session; one that did
        // not choose follows the setting.
        SessionStore store(root_);
        {
            Window w;
            w.setSession(&store);
            QVERIFY(!w.wordWrap());
            QVERIFY(w.close());
        }
        auto saved = store.load();
        QVERIFY(saved);
        QVERIFY(!saved->workspace.wordWrap);
        {
            Window w;
            w.setSession(&store);
            w.setWordWrap(true);
            w.toggleMarkdownAppearance();  // MD-18: the other appearance than the theme's
            QVERIFY(w.close());
        }
        saved = store.load();
        QVERIFY(saved);
        QCOMPARE(saved->workspace.wordWrap, std::optional<bool>(true));
        QVERIFY(saved->workspace.markdownDark.has_value());
        Window w2;
        w2.restoreWorkspace(saved->workspace);
        QVERIFY(w2.wordWrap());
        QVERIFY(w2.currentDocument()->wordWrap());
    }

    void withoutHotExitItAsks() {
        QVERIFY(writeFile(dir_.filePath(QStringLiteral("config-%1/settings.jsonc").arg(count_)), R"({"hotExit": false})"));
        const QString a = files_ + QStringLiteral("/a.txt");
        QVERIFY(writeFile(a, "one\n"));
        SessionStore store(root_);
        Window w;
        w.setSession(&store);
        QVERIFY(w.openFile(a));
        typeAtEnd(w.currentDocument(), "two\n");
        DocumentTab* scratch = w.newDocument();
        typeAtEnd(scratch, "scratch");
        QVERIFY(w.close());
        QCOMPARE(w.asked, 2);
        // The open file is remembered, without the discarded changes; the scratch is not.
        const auto saved = store.load();
        QVERIFY(saved);
        QCOMPARE(saved->tabs.size(), 1);
        QVERIFY(!saved->tabs[0].modified);
        Window w2;
        w2.restoreSession(saved->tabs, saved->current);
        QCOMPARE(w2.currentDocument()->content(), QByteArray("one\n"));
        QVERIFY(!w2.currentDocument()->isModified());
    }

    void filesFromTheCommandLineStayCurrent() {
        const QString a = files_ + QStringLiteral("/a.txt");
        const QString gone = files_ + QStringLiteral("/gone.txt");
        const QString c = files_ + QStringLiteral("/c.txt");
        QVERIFY(writeFile(a, "a"));
        QVERIFY(writeFile(gone, "g"));
        QVERIFY(writeFile(c, "c"));
        SessionStore store(root_);
        {
            Window w;
            w.setSession(&store);
            QVERIFY(w.openFile(a));
            QVERIFY(w.openFile(gone));
            QVERIFY(w.close());
        }
        QVERIFY(QFile::remove(gone));
        Window w2;
        QVERIFY(w2.openFile(c));  // given on the command line
        const auto saved = store.load();
        w2.restoreSession(saved->tabs, saved->current);
        // The session's tabs go first; the one that no longer exists is skipped.
        QCOMPARE(tabPaths(w2), (QStringList{QStringLiteral("a.txt"), QStringLiteral("c.txt")}));
        QCOMPARE(QFileInfo(w2.currentDocument()->path()).fileName(), QStringLiteral("c.txt"));
        // A session file that is also given on the command line is not opened twice.
        Window w3;
        QVERIFY(w3.openFile(a));
        w3.restoreSession(saved->tabs, saved->current);
        QCOMPARE(tabPaths(w3), QStringList{QStringLiteral("a.txt")});
    }

    void largeFilesGetTheirCaretAfterLoading() {
        const QString big = files_ + QStringLiteral("/big.txt");
        QByteArray text;
        for (int i = 0; i < 60000; ++i) text += "line " + QByteArray::number(i) + " of a file that is loaded in the background\n";
        QVERIFY(text.size() > 2 * 1024 * 1024);
        QVERIFY(writeFile(big, text));
        MainWindow::SessionTab tab;
        tab.doc.path = big;
        tab.view.anchor = tab.view.caret = text.indexOf("line 50000 ");
        tab.view.scroll = 49990;
        Window w;
        w.restoreSession({tab}, 0);
        DocumentTab* doc = w.currentDocument();
        QTRY_VERIFY_WITH_TIMEOUT(!doc->isLoading(), 10000);
        QCOMPARE(doc->caretLine(), 50001);
    }

    void unsavedTextsDoNotPileUp() {
        SessionStore store(root_);
        Window w;
        w.setSession(&store);
        typeAtEnd(w.currentDocument(), "first");
        QVERIFY(store.save(&w, true));
        // Its text and its undo history (UH-01).
        QCOMPARE(QDir(root_ + QStringLiteral("/unsaved")).entryList(QDir::Files).size(), 2);
        typeAtEnd(w.currentDocument(), " second");
        QVERIFY(store.save(&w, true));
        QCOMPARE(QDir(root_ + QStringLiteral("/unsaved")).entryList(QDir::Files).size(), 2);
        QCOMPARE(store.load()->tabs.first().doc.text, QByteArray("first second"));
        w.currentDocument()->editor()->send(SCI_CLEARALL);
        w.currentDocument()->editor()->send(SCI_SETSAVEPOINT);
        QVERIFY(store.save(&w, true));
        QVERIFY(QDir(root_ + QStringLiteral("/unsaved")).entryList(QDir::Files).isEmpty());
        // A damaged session is ignored.
        QVERIFY(writeFile(root_ + QStringLiteral("/session.json"), "{ not json"));
        QVERIFY(!store.load());
    }

    // F-07
    void recentFiles() {
        const QString a = files_ + QStringLiteral("/a.txt");
        const QString b = files_ + QStringLiteral("/b.txt");
        QVERIFY(writeFile(a, "a"));
        QVERIFY(writeFile(b, "b"));
        SessionStore store(root_);
        {
            Window w;
            store.watch(&w);
            QVERIFY(w.openFile(a));
            QVERIFY(w.openFile(b));
            QVERIFY(w.openFile(a));  // again: back to the top, once
            QCOMPARE(w.recentFiles(), (QStringList{QFileInfo(a).absoluteFilePath(), QFileInfo(b).absoluteFilePath()}));
            // File → Open Recent lists them, and opens them.
            QMenu* recent = nullptr;
            for (QAction* m : w.menuBar()->actions())
                if (m->menu() && m->text().remove(u'&') == QLatin1String("File"))
                    for (QAction* a2 : m->menu()->actions())
                        if (a2->menu() && a2->text().remove(u'&') == QLatin1String("Open Recent")) recent = a2->menu();
            QVERIFY(recent);
            emit recent->aboutToShow();
            QCOMPARE(recent->actions().size(), 4);  // two files, a separator, Clear Items
            QVERIFY(recent->actions()[1]->text().endsWith(QStringLiteral("b.txt")));
            w.closeTab(w.currentDocument());
            w.closeTab(w.currentDocument());
            recent->actions()[1]->trigger();
            QCOMPARE(QFileInfo(w.currentDocument()->path()).fileName(), QStringLiteral("b.txt"));
            w.setRecentCommands({QStringLiteral("Line: Join Lines")});
            emit w.recentChanged();
        }
        // Remembered for the next window.
        Window w2;
        store.watch(&w2);
        QCOMPARE(w2.recentFiles().first(), QFileInfo(b).absoluteFilePath());
        QCOMPARE(w2.recentCommands(), QStringList{QStringLiteral("Line: Join Lines")});
        w2.clearRecentFiles();
        Window w3;
        store.watch(&w3);
        QVERIFY(w3.recentFiles().isEmpty());
    }

private:
    QTemporaryDir dir_;
    QString root_;
    QString files_;
    int count_ = 0;
};

QTEST_MAIN(TestSession)
#include "tst_session.moc"

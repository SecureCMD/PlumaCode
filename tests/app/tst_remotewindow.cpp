// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Phase 7, block 4: a window with a folder on a server. The "server" is this machine, reached
// through the fake ssh of tst_remote (core/fake-ssh.sh) and this machine's agent: the tree,
// opening and saving (R-13, R-14), changes on the server (R-15), the server in the title and
// status bar (R-05, R-23) and the Connect to Server dialogs (R-01).

#include <QAction>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QImage>
#include <QCheckBox>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QListWidget>
#include <QPushButton>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QPointer>
#include <QElapsedTimer>
#include <QTreeView>
#include <QTreeWidget>

#include <Scintilla.h>

#include "app/SettingsStore.h"
#include "ui/HexEditor.h"
#include "ui/HexView.h"
#include "markdown/MdImages.h"
#include "core/TextSearch.h"
#include "editor/EditorView.h"
#include "editor/TextTarget.h"
#include "remote/Connection.h"
#include "fs/Paths.h"
#include "remote/RemotePath.h"
#include "search/FileIndexer.h"
#include "ui/DocumentTab.h"
#ifdef PLUMACODE_TERMINAL
#include "terminal/TerminalSession.h"
#include "terminal/TerminalView.h"
#include "terminal/Terminals.h"
#endif
#include "ui/FindInFilesPanel.h"
#include "ui/InfoBar.h"
#include "ui/MainWindow.h"
#include "ui/RemoteDialogs.h"
#include "ui/SideBar.h"
#include "ui/StatusBar.h"

using plumacode::remote::Connection;

namespace {

constexpr int kTimeout = 20000;
const QString kHost = QStringLiteral("test-server");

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
    QString savePath;

protected:
    QString askSavePath(DocumentTab*) override { return savePath; }
    void showError(const QString&, const QString& text) override { errors.append(text); }
};

}  // namespace

class TestRemoteWindow : public QObject {
    Q_OBJECT

    QTemporaryDir tmp_;
    QString root_;

    QString remote(const QString& relative = {}) const {
        return plumacode::remote::join(kHost, relative.isEmpty() ? root_ : root_ + u'/' + relative);
    }
    static bool loaded(DocumentTab* tab) {
        return QTest::qWaitFor([tab] { return !tab->isLoading() && !tab->isUntitled(); }, kTimeout);
    }
    static QString text(DocumentTab* tab) { return QString::fromUtf8(tab->content()); }

private slots:
    void initTestCase() {
        QVERIFY(tmp_.isValid());
        root_ = tmp_.filePath(QStringLiteral("server"));
        QVERIFY(writeFile(root_ + QStringLiteral("/src/main.cpp"), "int main() {}\n"));
        QVERIFY(writeFile(root_ + QStringLiteral("/notes.txt"), "first\n"));
        QVERIFY(writeFile(root_ + QStringLiteral("/data.bin"), QByteArray("\x00\x01\x02 binary", 10)));
        QVERIFY(writeFile(root_ + QStringLiteral("/.git/config"), "x"));

        const QByteArray agent = readFile(QStringLiteral(PLUMACODE_AGENT_PATH));
        QVERIFY(!agent.isEmpty());
        const QString agents = tmp_.filePath(QStringLiteral("agents"));
        for (const char* name : {"linux-x86_64", "linux-arm64", "macos-x86_64", "macos-arm64", "freebsd-x86_64", "freebsd-arm64"})
            QVERIFY(writeFile(agents + QStringLiteral("/plumacode-agent-") + QLatin1String(name), agent));
        const QString ssh = tmp_.filePath(QStringLiteral("fake-ssh"));
        QVERIFY(writeFile(ssh, readFile(QStringLiteral(FAKE_SSH_PATH))));
        QFile::setPermissions(ssh, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        qputenv("FAKE_SSH_LOG", tmp_.filePath(QStringLiteral("ssh.log")).toLocal8Bit());
        qputenv("SHELL", "/bin/sh");  // TM-05: the server's shell, without the user's start-up files

        // The windows take ssh and the agents' folder from the settings; where the agents come
        // from is not a setting.
        Connection::Options options;
        options.agentsDir = agents;
        options.ssh = ssh;  // the windows set it again from the settings
        options.agentDir = tmp_.filePath(QStringLiteral("installed"));
        Connection::setOptions(options);
        const QString settings = QStringLiteral("{\"remote\": {\"ssh\": \"%1\", \"agentDir\": \"%2\"}}")
                                     .arg(ssh, tmp_.filePath(QStringLiteral("installed")));
        QVERIFY(writeFile(SettingsStore::userPath(), settings.toUtf8()));
    }

    void folderOnAServer() {
        Window w;
        QVERIFY(w.openFolder(remote()));
        QCOMPARE(w.folder(), remote());
        // The tree lists the server's folder, without the excluded .git.
        QTreeView* tree = w.sideBar()->tree();
        QTRY_COMPARE_WITH_TIMEOUT(tree->model()->rowCount(tree->rootIndex()), 3, kTimeout);
        QVERIFY(w.sideBar()->indexOf(remote(QStringLiteral("src"))).isValid());
        QVERIFY(w.sideBar()->indexOf(remote(QStringLiteral("notes.txt"))).isValid());
        // Goto Anything's index comes from the agent.
        QTRY_VERIFY_WITH_TIMEOUT(w.fileIndex()->files().contains(QStringLiteral("src/main.cpp")), kTimeout);
        QVERIFY(!w.fileIndex()->files().contains(QStringLiteral(".git/config")));
        // R-23: the server in the status bar and the title.
        QTRY_COMPARE_WITH_TIMEOUT(w.statusBarWidget()->connectionText(), kHost, kTimeout);
        // B-04: Disconnect and Reconnect are commands, in the palette too.
        w.commands().action(QStringLiteral("disconnect"))->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(w.statusBarWidget()->connectionText() != kHost, kTimeout);
        w.commands().action(QStringLiteral("reconnect"))->trigger();
        QTRY_COMPARE_WITH_TIMEOUT(w.statusBarWidget()->connectionText(), kHost, kTimeout);
        QVERIFY(w.openFile(remote(QStringLiteral("notes.txt"))));
        QVERIFY(w.windowTitle().contains(QStringLiteral("[%1]").arg(kHost)));
        w.closeFolder();
        QCOMPARE(w.statusBarWidget()->connectionText(), QString());
    }

    // R-18: Find in Files on a server's folder searches there; a result opens its file there.
    void findInFilesOnTheServer() {
        Window w;
        QVERIFY(w.openFolder(remote()));
        FindInFilesPanel* panel = w.findInFilesPanel();
        panel->open(QStringLiteral("main"));
        QVERIFY(panel->search());
        QTRY_VERIFY_WITH_TIMEOUT(!panel->isSearching(), kTimeout);
        QCOMPARE(panel->results()->topLevelItemCount(), 1);
        QCOMPARE(panel->matchCount(), 1);
        QVERIFY2(panel->status().startsWith(QLatin1String("1 match")), qPrintable(panel->status()));
        QCOMPARE(panel->results()->topLevelItem(0)->toolTip(0), kHost + u':' + root_ + QStringLiteral("/src/main.cpp"));
        QVERIFY(panel->showResult(1));
        DocumentTab* tab = w.currentDocument();
        QVERIFY(loaded(tab));
        QCOMPARE(tab->path(), remote(QStringLiteral("src/main.cpp")));
        auto selected = [tab] {
            const plumacode::TextRange r = tab->textTarget()->selection();
            return QByteArray(tab->textTarget()->text().sliced(r.start, r.end - r.start));
        };
        QTRY_COMPARE_WITH_TIMEOUT(selected(), QByteArray("main"), kTimeout);

        // Nothing in the excluded .git, as here.
        panel->findField()->setText(QStringLiteral("x"));
        panel->setOptions({false, true, true});
        QVERIFY(panel->search());
        QTRY_VERIFY_WITH_TIMEOUT(!panel->isSearching(), kTimeout);
        QCOMPARE(panel->results()->topLevelItemCount(), 0);
    }

    // R-14: open, edit and save; the file on the server changes, and the tab is saved.
    void openEditSave() {
        Window w;
        QVERIFY(w.openFile(remote(QStringLiteral("notes.txt"))));
        DocumentTab* tab = w.currentDocument();
        QVERIFY(loaded(tab));
        QCOMPARE(tab->path(), remote(QStringLiteral("notes.txt")));
        QCOMPARE(text(tab), QStringLiteral("first\n"));
        QVERIFY(!tab->isModified());
        // Opening it again goes to the same tab.
        QVERIFY(w.openFile(remote(QStringLiteral("notes.txt"))));
        QCOMPARE(w.documents().size(), 1);

        tab->textTarget()->replace({{plumacode::TextRange{0, 5}, QByteArray("second")}});
        QVERIFY(tab->isModified());
        QSignalSpy saved(tab, &DocumentTab::saveFinished);
        QVERIFY(w.save(tab));
        QVERIFY(tab->isSaving());
        QVERIFY(tab->isModified());  // until the server says it is written
        QTRY_COMPARE_WITH_TIMEOUT(saved.size(), 1, kTimeout);
        QVERIFY(saved.constFirst().at(1).value<plumacode::FileResult>().ok());
        QVERIFY(!tab->isModified());
        QCOMPARE(readFile(root_ + QStringLiteral("/notes.txt")), QByteArray("second\n"));

        // Typing while it saves: the document is modified afterwards (by what was typed).
        tab->editor()->send(SCI_DOCUMENTEND);
        tab->editor()->send(SCI_ADDTEXT, 1, reinterpret_cast<sptr_t>("A"));
        QVERIFY(w.save(tab));
        tab->editor()->send(SCI_ADDTEXT, 1, reinterpret_cast<sptr_t>("B"));
        QTRY_COMPARE_WITH_TIMEOUT(saved.size(), 2, kTimeout);
        QCOMPARE(readFile(root_ + QStringLiteral("/notes.txt")), QByteArray("second\nA"));
        QVERIFY(tab->isModified());
        QVERIFY(w.save(tab));
        QTRY_COMPARE_WITH_TIMEOUT(saved.size(), 3, kTimeout);
        QVERIFY(!tab->isModified());
        QCOMPARE(readFile(root_ + QStringLiteral("/notes.txt")), QByteArray("second\nAB"));
    }

    // R-14: a file changed on the server since it was opened is not overwritten without asking.
    void conflict() {
        Window w;
        QVERIFY(w.openFile(remote(QStringLiteral("src/main.cpp"))));
        DocumentTab* tab = w.currentDocument();
        QVERIFY(loaded(tab));
        tab->editor()->send(SCI_DOCUMENTEND);
        tab->editor()->send(SCI_ADDTEXT, 6, reinterpret_cast<sptr_t>("// me\n"));
        // Someone saves on the server, and the save here goes before the news arrive.
        QVERIFY(writeFile(root_ + QStringLiteral("/src/main.cpp"), "int main() { return 1; }\n"));
        QSignalSpy saved(tab, &DocumentTab::saveFinished);
        QVERIFY(w.save(tab));
        QTRY_COMPARE_WITH_TIMEOUT(saved.size(), 1, kTimeout);
        QCOMPARE(saved.constFirst().at(1).value<plumacode::FileResult>().code, plumacode::FileResult::Conflict);
        QCOMPARE(readFile(root_ + QStringLiteral("/src/main.cpp")), QByteArray("int main() { return 1; }\n"));
        QVERIFY(tab->isModified());
        QVERIFY(tab->infoBar()->isVisibleTo(tab));
        QVERIFY(tab->infoBar()->text().contains(QLatin1String("changed on the server")));
        // "Overwrite".
        QVERIFY(tab->infoBar()->trigger(QStringLiteral("Overwrite")));
        QTRY_COMPARE_WITH_TIMEOUT(saved.size(), 2, kTimeout);
        QVERIFY(saved.constLast().at(1).value<plumacode::FileResult>().ok());
        QCOMPARE(readFile(root_ + QStringLiteral("/src/main.cpp")), QByteArray("int main() {}\n// me\n"));
        QVERIFY(!tab->isModified());
    }

    // R-15: an unmodified document follows its file on the server.
    void changedOnTheServer() {
        Window w;
        QVERIFY(writeFile(root_ + QStringLiteral("/follow.txt"), "v1\n"));
        QVERIFY(w.openFile(remote(QStringLiteral("follow.txt"))));
        DocumentTab* tab = w.currentDocument();
        QVERIFY(loaded(tab));
        // Let the watch reach the agent.
        QTest::qWait(300);
        QVERIFY(writeFile(root_ + QStringLiteral("/follow.txt"), "v2 from elsewhere\n"));
        QTRY_COMPARE_WITH_TIMEOUT(text(tab), QStringLiteral("v2 from elsewhere\n"), kTimeout);
        QVERIFY(!tab->isModified());
        // Deleted there: the document says so and counts as modified.
        QFile::remove(root_ + QStringLiteral("/follow.txt"));
        QTRY_VERIFY_WITH_TIMEOUT(tab->isMissingOnDisk(), kTimeout);
        QVERIFY(tab->isModified());
    }

    // F-10: a binary file asks first; a missing one starts a new document, created on save.
    void binaryAndNew() {
        Window w;
        // HX-02: a binary file on a server opens in the hex editor too.
        QVERIFY(w.openFile(remote(QStringLiteral("data.bin"))));
        QVERIFY(loaded(w.currentDocument()));
        QTRY_VERIFY_WITH_TIMEOUT(w.currentDocument()->isHexView(), kTimeout);
        QCOMPARE(w.currentDocument()->content().size(), 10);

        QVERIFY(w.openFile(remote(QStringLiteral("new/fresh.md"))));
        DocumentTab* fresh = w.currentDocument();
        QTRY_VERIFY_WITH_TIMEOUT(!fresh->isLoading(), kTimeout);
        QCOMPARE(fresh->path(), remote(QStringLiteral("new/fresh.md")));
        QVERIFY(w.errors.isEmpty());
        fresh->textTarget()->replace({{plumacode::TextRange{0, 0}, QByteArray("# New\n")}});
        QSignalSpy saved(fresh, &DocumentTab::saveFinished);
        QVERIFY(w.save(fresh));
        QTRY_COMPARE_WITH_TIMEOUT(saved.size(), 1, kTimeout);
        // The folder did not exist: the agent does not create folders.
        QCOMPARE(saved.constFirst().at(1).value<plumacode::FileResult>().code, plumacode::FileResult::NotFound);
        QVERIFY(fresh->isModified());
        QVERIFY(QDir().mkpath(root_ + QStringLiteral("/new")));
        QVERIFY(w.save(fresh));
        QTRY_COMPARE_WITH_TIMEOUT(saved.size(), 2, kTimeout);
        QVERIFY(saved.constLast().at(1).value<plumacode::FileResult>().ok());
        QCOMPARE(readFile(root_ + QStringLiteral("/new/fresh.md")), QByteArray("# New\n"));
    }

    // HX-21: a large binary file on a server opens in the hex editor without being read whole:
    // its blocks come as they are shown. Editing (or Read All, or a search) reads the rest.
    void largeBinaryReadAsShown() {
        const qint64 limit = DocumentTab::serverHexLimit();
        DocumentTab::setServerHexLimit(200 * 1024);
        QByteArray bytes(1 << 20, '\0');
        for (qsizetype i = 0; i < bytes.size(); ++i) bytes[i] = char((i * 31) >> 3);
        QVERIFY(writeFile(root_ + QStringLiteral("/big/large.bin"), bytes));
        {
            Window w;
            QVERIFY(w.openFile(remote(QStringLiteral("big/large.bin"))));
            DocumentTab* tab = w.currentDocument();
            QVERIFY(loaded(tab));
            QTRY_VERIFY_WITH_TIMEOUT(tab->isHexView(), kTimeout);
            HexEditor* h = tab->hexEditor();
            HexView* v = h->view();
            QCOMPARE(v->buffer().size(), bytes.size());
            QVERIFY(!v->buffer().isComplete());
            QVERIFY(h->serverNotice()->isVisibleTo(h));
            QCOMPARE(v->buffer().read(0, 64), bytes.left(64));  // the first bytes came with it
            // Far into the file: asked for when shown, there a moment later.
            v->setCaret(700000);
            v->viewport()->repaint();
            QTRY_VERIFY_WITH_TIMEOUT(v->buffer().isAvailable(700000, 16), kTimeout);
            QCOMPARE(v->buffer().read(700000, 16), bytes.mid(700000, 16));
            QVERIFY(!v->buffer().isComplete());
            // Typing does not edit yet: it reads the rest; then it does.
            QTest::keyClicks(v, QStringLiteral("ff"));
            QTRY_VERIFY_WITH_TIMEOUT(v->buffer().isComplete(), kTimeout);
            QVERIFY(!h->serverNotice()->isVisibleTo(h));
            QVERIFY(!tab->isModified());
            QCOMPARE(v->buffer().bytes(), bytes);
            QTest::keyClicks(v, QStringLiteral("ff"));
            QVERIFY(tab->isModified());
            QCOMPARE(v->buffer().at(700000), uchar(0xFF));
            QSignalSpy saved(tab, &DocumentTab::saveFinished);
            QVERIFY(w.save(tab));
            QTRY_COMPARE_WITH_TIMEOUT(saved.size(), 1, kTimeout);
            QByteArray expected = bytes;
            expected[700000] = char(0xFF);
            QCOMPARE(readFile(root_ + QStringLiteral("/big/large.bin")), expected);

            // Reloaded: read as shown again; a search reads it all first, then finds.
            QSignalSpy reloaded(tab, &DocumentTab::loadFinished);
            QCOMPARE(tab->reload(), DocumentTab::LoadResult::Loading);
            QTRY_COMPARE_WITH_TIMEOUT(reloaded.size(), 1, kTimeout);
            v = tab->hexEditor()->view();
            QVERIFY(!v->buffer().isComplete());
            h->openFind();
            h->setFindMode(int(HexEditor::FindMode::Hex));
            h->findField()->setText(QStringLiteral("FF"));
            QVERIFY(!h->findNext());  // not yet: reading
            QTRY_VERIFY_WITH_TIMEOUT(v->buffer().isComplete(), kTimeout);
            QTRY_VERIFY_WITH_TIMEOUT(v->hasSelection(), kTimeout);  // and then it found
            QCOMPARE(v->buffer().at(v->selection().first), uchar(0xFF));
        }
        // Small binary files are still read whole.
        {
            Window w;
            QVERIFY(w.openFile(remote(QStringLiteral("data.bin"))));
            QVERIFY(loaded(w.currentDocument()));
            QTRY_VERIFY_WITH_TIMEOUT(w.currentDocument()->isHexView(), kTimeout);
            QVERIFY(w.currentDocument()->hexEditor()->view()->buffer().isComplete());
        }
        DocumentTab::setServerHexLimit(limit);
        QVERIFY(QDir(root_ + QStringLiteral("/big")).removeRecursively());
    }

    // R-19: a new document saved on the server; Save As never replaces a file without asking.
    void saveAsOnTheServer() {
        Window w;
        QVERIFY(w.openFolder(remote()));
        DocumentTab* tab = w.newDocument();
        tab->textTarget()->replace({{plumacode::TextRange{0, 0}, QByteArray("made here\n")}});
        QSignalSpy saved(tab, &DocumentTab::saveFinished);
        w.savePath = remote(QStringLiteral("made.txt"));
        QVERIFY(w.saveAs(tab));
        QTRY_COMPARE_WITH_TIMEOUT(saved.size(), 1, kTimeout);
        QVERIFY(saved.constFirst().at(1).value<plumacode::FileResult>().ok());
        QCOMPARE(tab->path(), remote(QStringLiteral("made.txt")));
        QCOMPARE(readFile(root_ + QStringLiteral("/made.txt")), QByteArray("made here\n"));
        QVERIFY(!tab->isModified());

        w.savePath = remote(QStringLiteral("notes.txt"));  // there already
        QVERIFY(w.saveAs(tab));
        QTRY_COMPARE_WITH_TIMEOUT(saved.size(), 2, kTimeout);
        QCOMPARE(saved.constLast().at(1).value<plumacode::FileResult>().code, plumacode::FileResult::Conflict);
        QCOMPARE(tab->path(), remote(QStringLiteral("made.txt")));
        QVERIFY(tab->infoBar()->text().contains(QLatin1String("already exists")));
        QVERIFY(readFile(root_ + QStringLiteral("/notes.txt")) != "made here\n");
        QVERIFY(tab->infoBar()->trigger(QStringLiteral("Replace It")));
        QTRY_COMPARE_WITH_TIMEOUT(saved.size(), 3, kTimeout);
        QCOMPARE(tab->path(), remote(QStringLiteral("notes.txt")));
        QCOMPARE(readFile(root_ + QStringLiteral("/notes.txt")), QByteArray("made here\n"));
    }

    // R-16: without a connection a save waits, and happens once the connection is back
    // (still checking the file there).
    void saveWithoutConnection() {
        Window w;
        QVERIFY(writeFile(root_ + QStringLiteral("/offline.txt"), "online\n"));
        QVERIFY(w.openFile(remote(QStringLiteral("offline.txt"))));
        DocumentTab* tab = w.currentDocument();
        QVERIFY(loaded(tab));
        Connection* connection = Connection::to(kHost);
        connection->close();
        tab->textTarget()->replace({{plumacode::TextRange{0, 6}, QByteArray("edited offline")}});
        QSignalSpy saved(tab, &DocumentTab::saveFinished);
        QVERIFY(w.save(tab));
        QTRY_COMPARE_WITH_TIMEOUT(saved.size(), 1, kTimeout);
        QCOMPARE(saved.constFirst().at(1).value<plumacode::FileResult>().code, plumacode::FileResult::Disconnected);
        QVERIFY(tab->isModified());
        QVERIFY(tab->infoBar()->text().contains(QLatin1String("will be saved when the connection is back")));
        QCOMPARE(readFile(root_ + QStringLiteral("/offline.txt")), QByteArray("online\n"));
        // Still editable meanwhile.
        QVERIFY(!tab->textTarget()->isReadOnly());
        QVERIFY(tab->infoBar()->trigger(QStringLiteral("Reconnect")));
        QTRY_COMPARE_WITH_TIMEOUT(saved.size(), 2, kTimeout);
        QVERIFY(saved.constLast().at(1).value<plumacode::FileResult>().ok());
        QCOMPARE(readFile(root_ + QStringLiteral("/offline.txt")), QByteArray("edited offline\n"));
        QVERIFY(!tab->isModified());
    }

    // R-16, R-21: a file of a server that cannot be reached waits in its tab, and loads when
    // the connection is back; the session brings back folders and files of servers.
    void waitingForTheServer() {
        Window w;
        Connection* connection = Connection::to(kHost);
        connection->close();
        const Connection::Options saved = Connection::options();
        Connection::Options broken = saved;
        broken.ssh = tmp_.filePath(QStringLiteral("no-such-ssh"));
        Connection::setOptions(broken);
        QVERIFY(w.openFile(remote(QStringLiteral("src/main.cpp"))));
        DocumentTab* tab = w.currentDocument();
        QTRY_VERIFY_WITH_TIMEOUT(tab->isWaitingForServer(), kTimeout);
        QCOMPARE(tab->path(), remote(QStringLiteral("src/main.cpp")));
        QVERIFY(tab->textTarget()->isReadOnly());
        QVERIFY(!tab->isModified());
        QCOMPARE(tab->save(tab->path()), DocumentTab::SaveResult::Busy);  // never writes an empty file there
        Connection::setOptions(saved);
        QVERIFY(tab->infoBar()->trigger(QStringLiteral("Reconnect")));
        QTRY_VERIFY_WITH_TIMEOUT(!tab->isWaitingForServer() && !tab->isLoading() && !tab->content().isEmpty(), kTimeout);
        QVERIFY(!tab->textTarget()->isReadOnly());

        Window restored;
        MainWindow::Workspace workspace;
        workspace.folder = remote();
        restored.restoreWorkspace(workspace);
        QCOMPARE(restored.folder(), remote());
        MainWindow::SessionTab file;
        file.doc.path = remote(QStringLiteral("notes.txt"));
        restored.restoreSession({file}, 0);
        QVERIFY(loaded(restored.currentDocument()));
        QCOMPARE(restored.currentDocument()->path(), remote(QStringLiteral("notes.txt")));
    }

    // R-20: a Markdown file on a server shows its relative images, read through the connection.
    void markdownImages() {
        QImage picture(4, 3, QImage::Format_RGB32);
        picture.fill(Qt::red);
        QVERIFY(picture.save(root_ + QStringLiteral("/docs/img/pic.png")) || (QDir().mkpath(root_ + QStringLiteral("/docs/img")) &&
                                                                              picture.save(root_ + QStringLiteral("/docs/img/pic.png"))));
        plumamd::ImageStore store;
        store.setBaseDirectory(remote(QStringLiteral("docs")));
        QSignalSpy changed(&store, &plumamd::ImageStore::changed);
        QCOMPARE(store.request(QStringLiteral("img/pic.png")).state, plumamd::ImageStore::State::Loading);
        QTRY_VERIFY_WITH_TIMEOUT(store.request(QStringLiteral("img/pic.png")).state != plumamd::ImageStore::State::Loading, kTimeout);
        QCOMPARE(store.request(QStringLiteral("img/pic.png")).state, plumamd::ImageStore::State::Ready);
        QCOMPARE(store.request(QStringLiteral("img/pic.png")).image.size(), QSize(4, 3));
        QCOMPARE(store.request(QStringLiteral("missing.png")).state, plumamd::ImageStore::State::Loading);
        QTRY_COMPARE_WITH_TIMEOUT(store.request(QStringLiteral("missing.png")).state, plumamd::ImageStore::State::Failed, kTimeout);
    }

    // R-01: the folder dialog connects, starts at the home folder and goes into folders.
    void folderDialog() {
        QVERIFY(QDir().mkpath(root_ + QStringLiteral("/docs")));
        QVERIFY(QDir().mkpath(root_ + QStringLiteral("/new")));
        RemoteFolderDialog dialog(kHost);
        QTRY_VERIFY_WITH_TIMEOUT(!dialog.serverPath().isEmpty(), kTimeout);
        QCOMPARE(dialog.serverPath(), Connection::to(kHost)->server().home);
        dialog.go(root_);
        QTRY_COMPARE_WITH_TIMEOUT(dialog.serverPath(), root_, kTimeout);
        // Folders only, sorted.
        QTRY_VERIFY_WITH_TIMEOUT(dialog.list()->count() > 0, kTimeout);
        QStringList shown;
        for (int i = 0; i < dialog.list()->count(); ++i) shown.append(dialog.list()->item(i)->text());
        QCOMPARE(shown, (QStringList{QStringLiteral(".git"), QStringLiteral("docs"), QStringLiteral("new"), QStringLiteral("src")}));
        emit dialog.list()->itemActivated(dialog.list()->item(3));
        QTRY_COMPARE_WITH_TIMEOUT(dialog.serverPath(), root_ + QStringLiteral("/src"), kTimeout);
        QCOMPARE(dialog.folder(), remote(QStringLiteral("src")));
        dialog.go(root_ + QStringLiteral("/nothing"));
        QTRY_VERIFY_WITH_TIMEOUT(dialog.status()->text().startsWith(QLatin1String("Cannot open")), kTimeout);
        QCOMPARE(dialog.serverPath(), root_ + QStringLiteral("/src"));  // stays where it was

        ConnectDialog connect({QStringLiteral("recent-one")});
        QCOMPARE(connect.hosts()->itemText(0), QStringLiteral("recent-one"));
        connect.hosts()->setEditText(QStringLiteral("me@host:2222"));
        QCOMPARE(connect.destination(), QStringLiteral("me@host:2222"));
    }

    // WS-08: a window whose server never answers blocks no other window: the event loop keeps
    // going, and another window opens, edits and saves.
    void aServerThatDoesNotAnswerBlocksNothing() {
        Window hung;
        const QString folder = plumacode::remote::join(QStringLiteral("hang-server"), root_);
        QVERIFY(hung.openFolder(folder));
        hung.openFile(plumacode::remote::join(QStringLiteral("hang-server"), root_ + QStringLiteral("/notes.txt")));
        int ticks = 0;
        QTimer timer;
        timer.setInterval(20);
        connect(&timer, &QTimer::timeout, this, [&ticks] { ++ticks; });
        timer.start();
        QElapsedTimer clock;
        clock.start();
        Window other;
        const QString local = tmp_.filePath(QStringLiteral("local.txt"));
        QVERIFY(writeFile(local, "local\n"));
        QVERIFY(other.openFile(local));
        other.currentDocument()->editor()->send(SCI_DOCUMENTEND);
        QTest::keyClicks(other.currentDocument()->editor(), QStringLiteral("more"));
        QVERIFY(other.save(other.currentDocument()));
        QCOMPARE(readFile(local), QByteArray("local\nmore"));
        QVERIFY2(clock.elapsed() < 1000, qPrintable(QString::number(clock.elapsed())));
        QTest::qWait(500);
        // ~25 in 500 ms here; a busy CI machine gives fewer, but a blocked loop would give none.
        QVERIFY2(ticks >= 3, qPrintable(QString::number(ticks)));
        // The hung window is still waiting, and closes without waiting for the server.
        QVERIFY(hung.close());
    }

    // With no active window (PlumaCode in the background, a timer's git asking), the question
    // shows over the main window, not on its own: on macOS that went to another Space, unseen
    // behind a window in full screen.
    void questionOverTheWindowWhenInactive() {
        MainWindow w;
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        {
            // Another window active and then gone: none is active.
            QWidget other;
            other.show();
            other.activateWindow();
            QTRY_COMPARE(QApplication::activeWindow(), &other);
        }
        if (QApplication::activeWindow()) QSKIP("this platform made the window active again");
        Connection::Question question;
        question.destination = QStringLiteral("me@host");
        question.prompt = QStringLiteral("me@host's password:");
        question.secret = true;
        bool answered = false;
        askSshQuestion(question, [&](std::optional<QString>) { answered = true; });
        QWidget* dialog = nullptr;
        QTRY_VERIFY((dialog = [] {
            for (QWidget* t : QApplication::topLevelWidgets())
                if (t->objectName() == QLatin1String("sshSecret") && t->isVisible()) return t;
            return static_cast<QWidget*>(nullptr);
        }()));
        QCOMPARE(dialog->parentWidget(), &w);
        static_cast<QDialog*>(dialog)->reject();
        QTRY_VERIFY(answered);
    }

    // R-03: what is typed in ssh's password question is the answer, symbols included.
    void passwordDialog() {
        Connection::Question question;
        question.destination = QStringLiteral("me@host");
        question.prompt = QStringLiteral("me@host's password:");
        question.secret = true;
        std::optional<QString> answer;
        bool answered = false;
        askSshQuestion(question, [&](std::optional<QString> a) {
            answer = std::move(a);
            answered = true;
        });
        auto findDialog = [] {
            for (QWidget* w : QApplication::topLevelWidgets())
                if (w->objectName() == QLatin1String("sshSecret") && w->isVisible()) return w;
            return static_cast<QWidget*>(nullptr);
        };
        QWidget* dialog = nullptr;
        QTRY_VERIFY((dialog = findDialog()));
        QVERIFY(!dialog->findChild<QLabel*>(QStringLiteral("sshRefused")));
        QTRY_VERIFY(dialog->isVisible());
        auto* field = dialog->findChild<QLineEdit*>();
        QVERIFY(field);
        const QString password = QStringLiteral("ab?cd$!\"'#%&*()");
        QTest::keyClicks(field, password);
        QTest::keyClick(field, Qt::Key_Return);
        QTRY_VERIFY(answered);
        QCOMPARE(answer.value_or(QString()), password);

        // "Show" shows what was typed; a question asked again says the last answer was refused.
        question.retry = true;
        answered = false;
        askSshQuestion(question, [&](std::optional<QString> a) {
            answer = std::move(a);
            answered = true;
        });
        QTRY_VERIFY((dialog = findDialog()));
        QVERIFY(dialog->findChild<QLabel*>(QStringLiteral("sshRefused")));
        field = dialog->findChild<QLineEdit*>();
        QCOMPARE(field->echoMode(), QLineEdit::Password);
        dialog->findChild<QCheckBox*>(QStringLiteral("sshShow"))->click();
        QCOMPARE(field->echoMode(), QLineEdit::Normal);
        QTest::keyClick(dialog, Qt::Key_Escape);
        QTRY_VERIFY(answered);
        QVERIFY(!answer);
    }

    // FT-03: this machine's files and folders copied into the server's folder; a name that is
    // taken gets "copy"; undone, after asking (the server has no Trash).
    void uploadAndUndo() {
        Window w;
        QVERIFY(w.openFolder(remote()));
        SideBar* bar = w.sideBar();
        QTRY_VERIFY_WITH_TIMEOUT(bar->indexOf(remote(QStringLiteral("src"))).isValid(), kTimeout);
        const QString here = tmp_.filePath(QStringLiteral("to-upload"));
        QVERIFY(writeFile(here + QStringLiteral("/pack/a.txt"), "a"));
        QVERIFY(writeFile(here + QStringLiteral("/pack/deep/b.txt"), "b"));
        QVERIFY(writeFile(here + QStringLiteral("/one.txt"), "one"));
        bar->upload({here + QStringLiteral("/pack"), here + QStringLiteral("/one.txt")}, remote(QStringLiteral("src")));
        QTRY_COMPARE_WITH_TIMEOUT(readFile(root_ + QStringLiteral("/src/one.txt")), QByteArray("one"), kTimeout);
        QTRY_COMPARE_WITH_TIMEOUT(readFile(root_ + QStringLiteral("/src/pack/deep/b.txt")), QByteArray("b"), kTimeout);
        QCOMPARE(readFile(root_ + QStringLiteral("/src/pack/a.txt")), QByteArray("a"));
        QTRY_COMPARE_WITH_TIMEOUT(bar->undoText(), QStringLiteral("Copy"), kTimeout);
        // Again: beside them, never over them.
        bar->upload({here + QStringLiteral("/one.txt")}, remote(QStringLiteral("src")));
        QTRY_COMPARE_WITH_TIMEOUT(readFile(root_ + QStringLiteral("/src/one copy.txt")), QByteArray("one"), kTimeout);
        QTRY_VERIFY_WITH_TIMEOUT(bar->indexOf(remote(QStringLiteral("src/one copy.txt"))).isValid(), kTimeout);
        // Undone: asked first, then gone; the one before it next.
        bar->undo();
        auto* box = qobject_cast<QMessageBox*>(bar->dialog());
        QVERIFY(box);
        box->button(QMessageBox::Cancel)->click();
        QTest::qWait(50);
        QVERIFY(QFileInfo::exists(root_ + QStringLiteral("/src/one copy.txt")));
        QVERIFY(bar->canUndo());  // still there to undo
        bar->undo();
        box = qobject_cast<QMessageBox*>(bar->dialog());
        QVERIFY(box);
        for (QAbstractButton* b : box->buttons())
            if (box->buttonRole(b) == QMessageBox::DestructiveRole) b->click();
        QTRY_VERIFY_WITH_TIMEOUT(!QFileInfo::exists(root_ + QStringLiteral("/src/one copy.txt")), kTimeout);
        QVERIFY(QFileInfo::exists(root_ + QStringLiteral("/src/one.txt")));
        bar->undo();
        box = qobject_cast<QMessageBox*>(bar->dialog());
        QVERIFY(box);
        for (QAbstractButton* b : box->buttons())
            if (box->buttonRole(b) == QMessageBox::DestructiveRole) b->click();
        QTRY_VERIFY_WITH_TIMEOUT(!QFileInfo::exists(root_ + QStringLiteral("/src/pack")), kTimeout);
        QTRY_VERIFY_WITH_TIMEOUT(!QFileInfo::exists(root_ + QStringLiteral("/src/one.txt")), kTimeout);
        QVERIFY(QFileInfo::exists(root_ + QStringLiteral("/src/main.cpp")));
        QVERIFY(!bar->canUndo());
    }

#ifdef PLUMACODE_TERMINAL
    // TM-05: a terminal in a server's folder runs the shell there: its output, what is typed,
    // its size, what runs in it and where, and its end.
    void terminalOnTheServer() {
        Window w;
        w.resize(900, 600);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(w.openFolder(remote()));
        QTRY_VERIFY_WITH_TIMEOUT(w.sideBar()->indexOf(remote(QStringLiteral("src"))).isValid(), kTimeout);
        plumacode::TerminalView* view = w.terminals()->newTerminal();
        QVERIFY(view);
        plumacode::TerminalSession* s = view->session();
        QCOMPARE(s->directory(), remote());
        QVERIFY(s->isRunning());
        auto all = [s] { return s->text(-s->scrollbackLines(), 0, s->rows() - 1, s->columns()); };
        s->sendText(QStringLiteral("cd src; echo re''mote $TERM_PROGRAM\r"));
        QTRY_VERIFY2_WITH_TIMEOUT(all().contains(QStringLiteral("remote PlumaCode")), qPrintable(all()), kTimeout);
        // Its size, there too.
        s->resize(13, 57);
        s->sendText(QStringLiteral("stty size\r"));
        QTRY_VERIFY2_WITH_TIMEOUT(all().contains(QStringLiteral("13 57")), qPrintable(all()), kTimeout);
        // What runs, and where (the agent says).
        s->sendText(QStringLiteral("sleep 30\r"));
        QTRY_COMPARE_WITH_TIMEOUT(s->foregroundProgram(), QStringLiteral("sleep"), kTimeout);
        QVERIFY(s->busy());
        QVERIFY2(s->currentDirectory().endsWith(QStringLiteral("/src")), qPrintable(s->currentDirectory()));
        QVERIFY(plumacode::paths::isRemote(s->currentDirectory()));
        // Control+C, and the shell's end closes the terminal.
        s->sendText(QStringLiteral("c"), 4);
        QTRY_VERIFY_WITH_TIMEOUT(!s->busy(), kTimeout);
        QPointer<plumacode::TerminalView> watched = view;
        s->sendText(QStringLiteral("exit\r"));
        QTRY_VERIFY_WITH_TIMEOUT(!watched, kTimeout);
    }

    // TK-03: a server's folder has its tasks: Configure Tasks makes the file there, saved in the
    // window they are read again, and a task runs in a terminal there, in its folder.
    void tasksOnTheServer() {
        Window w;
        w.resize(900, 600);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(w.openFolder(remote()));
        QTRY_VERIFY_WITH_TIMEOUT(w.sideBar()->indexOf(remote(QStringLiteral("src"))).isValid(), kTimeout);
        w.commands().action(QStringLiteral("configure_tasks"))->trigger();
        const QString file = root_ + QStringLiteral("/.plumacode/tasks.jsonc");
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(file), kTimeout);
        QTRY_VERIFY_WITH_TIMEOUT(w.currentDocument() && w.currentDocument()->path() == remote(QStringLiteral(".plumacode/tasks.jsonc")), kTimeout);
        DocumentTab* tab = w.currentDocument();
        QVERIFY(loaded(tab));
        const QByteArray tasks = R"js([{ "name": "Where", "command": "echo ran-in-$(basename $(pwd))", "cwd": "src" }])js";
        tab->editor()->send(SCI_SETTEXT, 0, reinterpret_cast<sptr_t>(tasks.constData()));
        w.commands().action(QStringLiteral("save"))->trigger();
        QTRY_COMPARE_WITH_TIMEOUT(readFile(file), tasks, kTimeout);
        QAction* action = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((action = w.findChild<QAction*>(QStringLiteral("task:Where"))), kTimeout);
        action->trigger();
        plumacode::TerminalView* view = w.terminals()->taskTerminal(QStringLiteral("Where"));
        QVERIFY(view);
        plumacode::TerminalSession* s = view->session();
        auto all = [s] { return s->text(-s->scrollbackLines(), 0, s->rows() - 1, s->columns()); };
        QTRY_VERIFY2_WITH_TIMEOUT(all().contains(QStringLiteral("ran-in-src")), qPrintable(all()), kTimeout);
        QVERIFY(QFile::remove(file));
        QVERIFY(QDir(root_ + QStringLiteral("/.plumacode")).removeRecursively());
    }
#endif

    void cleanupTestCase() {
        for (Connection* c : Connection::all()) c->close();
    }
};

QTEST_MAIN(TestRemoteWindow)
#include "tst_remotewindow.moc"

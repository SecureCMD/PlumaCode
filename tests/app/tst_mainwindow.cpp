// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// MainWindow: tabs (U-01), opening and saving (F-01, F-02, F-10), unsaved-changes prompts and
// the status bar (U-02, L-02). Prompts are answered by a scripted subclass.

#include <QCloseEvent>
#include <QFile>
#include <QMenu>
#include <QMimeData>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>

#include <Scintilla.h>

#include "editor/EditorView.h"
#include "ui/DocumentTab.h"
#include "ui/InfoBar.h"
#include "ui/MainWindow.h"
#include "ui/StatusBar.h"
#include "ui/TabGroup.h"

namespace {

QByteArray readFile(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

bool writeFile(const QString& path, const QByteArray& bytes) {
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
}

void type(DocumentTab* tab, const QByteArray& utf8) {
    tab->editor()->send(SCI_REPLACESEL, 0, reinterpret_cast<sptr_t>(utf8.constData()));
}

// Opens `menu` (which fills it) and triggers the action at `path` ("Submenu", "Action").
bool trigger(QMenu* menu, const QStringList& path) {
    emit menu->aboutToShow();
    for (QAction* action : menu->actions()) {
        if (action->text() != path.first()) continue;
        if (path.size() == 1) {
            action->trigger();
            return true;
        }
        return action->menu() && trigger(action->menu(), path.mid(1));
    }
    return false;
}

class ScriptedWindow : public MainWindow {
public:
    Answer saveAnswer = Answer::Cancel;
    bool saveAsUtf8 = false;
    QString savePath;
    QStringList openPaths;
    QStringList errors;
    int saveQuestions = 0;
    int savePathQuestions = 0;

    void close(QCloseEvent* event) { closeEvent(event); }

protected:
    Answer askToSave(DocumentTab*) override {
        ++saveQuestions;
        return saveAnswer;
    }
    bool askSaveAsUtf8(DocumentTab*, const QString&) override { return saveAsUtf8; }
    QString askSavePath(DocumentTab*) override {
        ++savePathQuestions;
        return savePath;
    }
    QStringList askOpenPaths() override { return openPaths; }
    void showError(const QString&, const QString& text) override { errors.append(text); }
};

}  // namespace

class TestMainWindow : public QObject {
    Q_OBJECT

private slots:
    void init();
    void startsWithOneUntitledTab();
    void openingReplacesThePristineTab();
    void openingAnOpenFileSwitchesToIt();
    void sameNamesShowTheirFolder();
    void unsavedChangesAreShown();
    void closingAsksAboutUnsavedChanges();
    void closingTheLastTabLeavesNoTabs();
    void findBarFloatsOverTheDocument();
    void windowCloseCanBeCancelled();
    void binaryFilesOpenInHex();
    void missingFileStartsANewDocumentThere();
    void untitledSaveAsksForAPath();
    void saveAsCannotTakeAnotherTabsFile();
    void unencodableSaveOffersUtf8();
    void foldersAreNotOpened();
    void statusBarShowsTheDocument();
    void statusBarMenusChangeTheDocument();
    void reopenWithEncodingDiscardsChanges();
    void droppedFilesAreOpened();
    void unmodifiedDocumentFollowsItsFile();
    void modifiedDocumentAsksBeforeReloading();
    void deletedFileIsReported();
    void ownSaveIsNotAChangeOnDisk();
    void largeFileOpensInTheBackground();

private:
    QString file(const QString& name, const QByteArray& bytes = "text\n");

    QTemporaryDir dir_;
};

void TestMainWindow::init() {
    QVERIFY(dir_.isValid());
}

QString TestMainWindow::file(const QString& name, const QByteArray& bytes) {
    const QString path = dir_.filePath(name);
    QDir().mkpath(QFileInfo(path).absolutePath());
    writeFile(path, bytes);
    return path;
}

void TestMainWindow::startsWithOneUntitledTab() {
    ScriptedWindow w;
    QCOMPARE(w.tabs()->count(), 1);
    QVERIFY(w.currentDocument()->isPristine());
    QCOMPARE(w.tabs()->tabText(0), QStringLiteral("untitled"));
    QVERIFY(w.editorViewport());
}

void TestMainWindow::openingReplacesThePristineTab() {
    ScriptedWindow w;
    QVERIFY(w.openFile(file(QStringLiteral("a.txt"))));
    QCOMPARE(w.tabs()->count(), 1);
    QCOMPARE(w.tabs()->tabText(0), QStringLiteral("a.txt"));

    // A touched untitled tab is not replaced.
    DocumentTab* untitled = w.newDocument();
    type(untitled, "draft");
    QVERIFY(w.openFile(file(QStringLiteral("b.txt"))));
    QCOMPARE(w.tabs()->count(), 3);
    QCOMPARE(w.currentDocument()->fileName(), QStringLiteral("b.txt"));
    // New tabs go next to the current one.
    QCOMPARE(w.tabs()->indexOf(w.currentDocument()), w.tabs()->indexOf(untitled) + 1);
}

void TestMainWindow::openingAnOpenFileSwitchesToIt() {
    ScriptedWindow w;
    const QString a = file(QStringLiteral("a.txt"));
    w.openFiles({a, file(QStringLiteral("b.txt"))});
    QCOMPARE(w.tabs()->count(), 2);
    // Another spelling of the same path.
    QVERIFY(w.openFile(dir_.path() + QStringLiteral("/./a.txt")));
    QCOMPARE(w.tabs()->count(), 2);
    QCOMPARE(w.currentDocument()->path(), QFileInfo(a).absoluteFilePath());
}

void TestMainWindow::sameNamesShowTheirFolder() {
    ScriptedWindow w;
    w.openFiles({file(QStringLiteral("one/notes.md")), file(QStringLiteral("two/notes.md")),
                 file(QStringLiteral("readme.txt"))});
    QCOMPARE(w.tabs()->tabText(0), QStringLiteral("notes.md — one"));
    QCOMPARE(w.tabs()->tabText(1), QStringLiteral("notes.md — two"));
    QCOMPARE(w.tabs()->tabText(2), QStringLiteral("readme.txt"));
    QVERIFY(w.tabs()->tabToolTip(0).endsWith(QDir::toNativeSeparators(QStringLiteral("one/notes.md"))));
}

void TestMainWindow::unsavedChangesAreShown() {
    ScriptedWindow w;
    const QString path = file(QStringLiteral("a.txt"));
    QVERIFY(w.openFile(path));
    QVERIFY(!w.isWindowModified());
    type(w.currentDocument(), "x");
    QCOMPARE(w.tabs()->tabText(0), QStringLiteral("a.txt ●"));
    QVERIFY(w.isWindowModified());
    QVERIFY(w.save(w.currentDocument()));
    QCOMPARE(w.tabs()->tabText(0), QStringLiteral("a.txt"));
    QVERIFY(!w.isWindowModified());
    QCOMPARE(readFile(path), QByteArray("xtext\n"));
    // Undoing back to the saved state clears the mark too.
    type(w.currentDocument(), "y");
    w.currentDocument()->editor()->send(SCI_UNDO);
    QCOMPARE(w.tabs()->tabText(0), QStringLiteral("a.txt"));
}

void TestMainWindow::closingAsksAboutUnsavedChanges() {
    ScriptedWindow w;
    const QString path = file(QStringLiteral("a.txt"));
    QVERIFY(w.openFile(path));
    DocumentTab* tab = w.currentDocument();
    QVERIFY(w.closeTab(tab));  // unmodified: closes without asking
    QCOMPARE(w.saveQuestions, 0);

    QVERIFY(w.openFile(path));
    tab = w.currentDocument();
    type(tab, "1");
    w.saveAnswer = ScriptedWindow::Answer::Cancel;
    QVERIFY(!w.closeTab(tab));
    QCOMPARE(w.documents().size(), 1);
    QCOMPARE(w.saveQuestions, 1);

    w.saveAnswer = ScriptedWindow::Answer::Save;
    QVERIFY(w.closeTab(tab));
    QCOMPARE(readFile(path), QByteArray("1text\n"));

    QVERIFY(w.openFile(path));
    type(w.currentDocument(), "2");
    w.saveAnswer = ScriptedWindow::Answer::Discard;
    QVERIFY(w.closeTab(w.currentDocument()));
    QCOMPARE(readFile(path), QByteArray("1text\n"));
}

// TT-06: as in VS Code, the last tab closes too; the window stays, empty, with the logo, until
// a document comes (a double click there makes a new one); Close Tab then closes the window.
void TestMainWindow::closingTheLastTabLeavesNoTabs() {
    ScriptedWindow w;
    w.show();
    QVERIFY(QTest::qWaitForWindowExposed(&w));
    QVERIFY(w.openFile(file(QStringLiteral("a.txt"))));
    for (DocumentTab* tab : w.documents())
        QVERIFY(w.closeTab(tab));  // the untitled one of the start too
    QCOMPARE(w.tabs()->count(), 0);
    QVERIFY(!w.currentDocument());
    QCOMPARE(w.windowTitle(), QStringLiteral("PlumaCode"));
    auto* group = qobject_cast<TabGroup*>(w.tabs());
    QVERIFY(group);
    QWidget* empty = group->emptyView();
    QVERIFY(empty->isVisible());
    QVERIFY(empty->width() > 100 && empty->height() > 100);

    // A double click there: a new document, and the logo goes.
    QTest::mouseDClick(empty, Qt::LeftButton, Qt::NoModifier, empty->rect().center());
    QCOMPARE(w.tabs()->count(), 1);
    QVERIFY(w.currentDocument() && w.currentDocument()->isUntitled());
    QVERIFY(!empty->isVisible());

    // A file opened in the empty window takes a tab of its own.
    QVERIFY(w.closeTab(w.currentDocument()));
    QVERIFY(empty->isVisible());
    QVERIFY(w.openFile(file(QStringLiteral("a.txt"))));
    QCOMPARE(w.tabs()->count(), 1);
    QVERIFY(!empty->isVisible());

    // Close Tab with no tabs closes the window.
    QVERIFY(w.closeTab(w.currentDocument()));
    QSignalSpy closed(&w, &MainWindow::closed);
    w.commands().action(QStringLiteral("close_file"))->trigger();
    QCOMPARE(closed.count(), 1);
}

// B-20: the find bar floats over the current document, at the top right of its group, not
// under the documents; with two groups it goes with the current one.
void TestMainWindow::findBarFloatsOverTheDocument() {
    ScriptedWindow w;
    QVERIFY(w.openFile(file(QStringLiteral("a.txt"))));
    w.resize(900, 420);
    w.show();
    QVERIFY(QTest::qWaitForWindowExposed(&w));
    w.commands().action(QStringLiteral("show_find"))->trigger();
    QWidget* bar = w.findChild<QWidget*>(QStringLiteral("findInDocument"));
    QVERIFY(bar && bar->isVisible());
    auto inGroup = [&](QTabWidget* group) {
        const QRect barRect(bar->mapTo(&w, QPoint(0, 0)), bar->size());
        const QRect groupRect(group->mapTo(&w, QPoint(0, 0)), group->size());
        return groupRect.contains(barRect) && barRect.right() > groupRect.center().x();
    };
    QTRY_VERIFY(inGroup(w.tabs()));
    QVERIFY(bar->height() < w.tabs()->height() / 2);  // over the text, not a band under it
    w.commands().action(QStringLiteral("split_right"))->trigger();
    QCOMPARE(w.groupCount(), 2);
    QTRY_VERIFY(inGroup(w.tabs()));
    QVERIFY(w.tabs() == w.group(1));
    w.resize(1000, 420);
    QTRY_VERIFY(inGroup(w.tabs()));
}

void TestMainWindow::windowCloseCanBeCancelled() {
    ScriptedWindow w;
    w.openFiles({file(QStringLiteral("a.txt")), file(QStringLiteral("b.txt"))});
    type(w.documents()[0], "a");
    type(w.documents()[1], "b");

    w.saveAnswer = ScriptedWindow::Answer::Cancel;
    QCloseEvent cancelled;
    w.close(&cancelled);
    QVERIFY(!cancelled.isAccepted());
    QCOMPARE(w.saveQuestions, 1);  // stops at the first cancel

    w.saveAnswer = ScriptedWindow::Answer::Discard;
    QCloseEvent accepted;
    w.close(&accepted);
    QVERIFY(accepted.isAccepted());
    QCOMPARE(w.saveQuestions, 3);  // one question per modified document
}

// HX-02: a binary file opens in the hex editor, without asking.
void TestMainWindow::binaryFilesOpenInHex() {
    ScriptedWindow w;
    const QString path = file(QStringLiteral("data.bin"), QByteArray("\0\1\2", 3));
    QVERIFY(w.openFile(path));
    QVERIFY(w.errors.isEmpty());
    QCOMPARE(w.tabs()->count(), 1);  // in place of the empty document
    QVERIFY(w.currentDocument()->isHexView());
    QCOMPARE(w.currentDocument()->content(), QByteArray("\0\1\2", 3));
}

void TestMainWindow::missingFileStartsANewDocumentThere() {
    ScriptedWindow w;
    const QString path = dir_.filePath(QStringLiteral("new.py"));
    QVERIFY(w.openFile(path));
    DocumentTab* tab = w.currentDocument();
    QCOMPARE(tab->fileName(), QStringLiteral("new.py"));
    QCOMPARE(tab->language().name, QStringLiteral("Python"));
    QVERIFY(!QFile::exists(path));
    type(tab, "print(1)\n");
    QVERIFY(w.save(tab));
    QCOMPARE(w.savePathQuestions, 0);
    QCOMPARE(readFile(path), QByteArray("print(1)\n"));
}

void TestMainWindow::untitledSaveAsksForAPath() {
    ScriptedWindow w;
    DocumentTab* tab = w.currentDocument();
    type(tab, "{}");
    w.savePath = QString();  // cancelled dialog
    QVERIFY(!w.save(tab));
    QVERIFY(tab->isUntitled());

    w.savePath = dir_.filePath(QStringLiteral("data.json"));
    QVERIFY(w.save(tab));
    QCOMPARE(w.savePathQuestions, 2);
    QCOMPARE(tab->language().name, QStringLiteral("JSON"));
    QCOMPARE(w.tabs()->tabText(0), QStringLiteral("data.json"));
    QVERIFY(w.windowTitle().startsWith(QStringLiteral("data.json")));
}

void TestMainWindow::saveAsCannotTakeAnotherTabsFile() {
    ScriptedWindow w;
    const QString a = file(QStringLiteral("a.txt"), "A");
    w.openFiles({a, file(QStringLiteral("b.txt"), "B")});
    w.savePath = a;
    QVERIFY(!w.saveAs(w.currentDocument()));  // b.txt → a.txt, which is open in another tab
    QCOMPARE(w.errors.size(), 1);
    QCOMPARE(readFile(a), QByteArray("A"));
}

void TestMainWindow::unencodableSaveOffersUtf8() {
    ScriptedWindow w;
    const QString path = file(QStringLiteral("latin.txt"), "caf\xE9");
    QVERIFY(w.openFile(path));
    type(w.currentDocument(), "日本 ");
    w.saveAsUtf8 = false;
    QVERIFY(!w.save(w.currentDocument()));
    QCOMPARE(readFile(path), QByteArray("caf\xE9"));
    QVERIFY(w.errors.isEmpty());

    w.saveAsUtf8 = true;
    QVERIFY(w.save(w.currentDocument()));
    QCOMPARE(readFile(path), QByteArray("日本 café"));
    QCOMPARE(w.currentDocument()->format().encoding, plumacode::Encoding::Utf8);
}

void TestMainWindow::foldersAreNotOpened() {
    ScriptedWindow w;
    QVERIFY(!w.openFile(dir_.path()));
    QCOMPARE(w.errors.size(), 1);
    QCOMPARE(w.tabs()->count(), 1);
}

void TestMainWindow::statusBarShowsTheDocument() {
    ScriptedWindow w;
    const QString path = file(QStringLiteral("s.py"),
                              plumacode::encodeText(u"ab\ncd\n", {plumacode::Encoding::Utf16LE,
                                                                  plumacode::LineEnding::CRLF, false})
                                  .value());
    QVERIFY(w.openFile(path));
    StatusBar* bar = w.statusBarWidget();
    QCOMPARE(bar->encodingText(), QStringLiteral("UTF-16 LE"));
    QCOMPARE(bar->lineEndingText(), QStringLiteral("CRLF"));
    QCOMPARE(bar->languageText(), QStringLiteral("Python"));
    QCOMPARE(bar->indentationText(), QStringLiteral("Spaces: 4"));
    QCOMPARE(bar->positionText(), QStringLiteral("Line 1, Column 1"));

    EditorView* e = w.currentDocument()->editor();
    e->send(SCI_GOTOPOS, 4);  // "c|d"
    QCOMPARE(bar->positionText(), QStringLiteral("Line 2, Column 2"));
    e->send(SCI_SETSEL, 0, 4);
    QCOMPARE(bar->positionText(), QStringLiteral("Line 2, Column 2 — 4 selected"));

    // Switching tabs shows the other document.
    QVERIFY(w.openFile(file(QStringLiteral("mixed.txt"), "a\r\nb\nc\n")));
    QCOMPARE(bar->encodingText(), QStringLiteral("UTF-8"));
    QCOMPARE(bar->lineEndingText(), QStringLiteral("LF (mixed)"));
    QCOMPARE(bar->languageText(), QStringLiteral("Plain Text"));
}

void TestMainWindow::statusBarMenusChangeTheDocument() {
    ScriptedWindow w;
    const QString path = file(QStringLiteral("menu.txt"), "a\n");
    QVERIFY(w.openFile(path));
    StatusBar* bar = w.statusBarWidget();
    DocumentTab* tab = w.currentDocument();

    QVERIFY(trigger(bar->languageMenu(), {QStringLiteral("Rust")}));
    QCOMPARE(tab->language().name, QStringLiteral("Rust"));
    QCOMPARE(bar->languageText(), QStringLiteral("Rust"));
    QVERIFY(!tab->isModified());  // the language is not part of the file

    QVERIFY(trigger(bar->lineEndingMenu(), {QStringLiteral("CRLF (Windows)")}));
    QCOMPARE(bar->lineEndingText(), QStringLiteral("CRLF"));
    QVERIFY(trigger(bar->encodingMenu(), {QStringLiteral("Save with Encoding"), QStringLiteral("UTF-8 with BOM")}));
    QCOMPARE(bar->encodingText(), QStringLiteral("UTF-8 with BOM"));
    QVERIFY(tab->isModified());
    QCOMPARE(w.tabs()->tabText(0), QStringLiteral("menu.txt ●"));
    QVERIFY(w.save(tab));
    QCOMPARE(readFile(path), QByteArray("\xEF\xBB\xBF" "a\r\n"));

    QVERIFY(trigger(bar->indentationMenu(), {QStringLiteral("Width: 2")}));
    QVERIFY(trigger(bar->indentationMenu(), {QStringLiteral("Indent Using Spaces")}));  // toggles to tabs
    QCOMPARE(bar->indentationText(), QStringLiteral("Tab Size: 2"));
    QVERIFY(tab->editor()->usesTabs());
}

void TestMainWindow::reopenWithEncodingDiscardsChanges() {
    ScriptedWindow w;
    const QString path = file(QStringLiteral("enc.txt"), "a\xC3\xB1o");
    QVERIFY(w.openFile(path));
    DocumentTab* tab = w.currentDocument();
    type(tab, "zzz");

    w.saveAnswer = ScriptedWindow::Answer::Cancel;
    QVERIFY(!w.reopen(tab, plumacode::Encoding::Latin1));
    QCOMPARE(tab->format().encoding, plumacode::Encoding::Utf8);

    w.saveAnswer = ScriptedWindow::Answer::Discard;
    QVERIFY(trigger(w.statusBarWidget()->encodingMenu(), {QStringLiteral("Reopen with Encoding"), QStringLiteral("Latin-1")}));
    QCOMPARE(w.saveQuestions, 2);
    QCOMPARE(tab->format().encoding, plumacode::Encoding::Latin1);
    QCOMPARE(QString::fromUtf8(tab->editor()->content()), QStringLiteral("aÃ±o"));
    QVERIFY(!tab->isModified());
}

void TestMainWindow::droppedFilesAreOpened() {
    ScriptedWindow w;
    w.show();
    QVERIFY(QTest::qWaitForWindowExposed(&w));
    const QString a = file(QStringLiteral("drop-a.txt"));
    const QString b = file(QStringLiteral("drop-b.txt"));
    QMimeData mime;
    mime.setUrls({QUrl::fromLocalFile(a), QUrl::fromLocalFile(b)});
    QWidget* target = w.editorViewport();
    const QPoint at = target->rect().center();

    QDragEnterEvent enter(at, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(target, &enter);
    QVERIFY(enter.isAccepted());
    QDropEvent drop(at, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(target, &drop);
    QVERIFY(drop.isAccepted());

    QCOMPARE(w.tabs()->count(), 2);  // the pristine tab was reused for the first file
    QCOMPARE(w.currentDocument()->fileName(), QStringLiteral("drop-b.txt"));
    QVERIFY(w.documents()[0]->editor()->content() == "text\n");  // the paths were not inserted
}


// F-05. The file watcher reports asynchronously; QTRY_ waits for it (and the debounce).
void TestMainWindow::unmodifiedDocumentFollowsItsFile() {
    ScriptedWindow w;
    const QString path = file(QStringLiteral("follow.txt"), "first\n");
    QVERIFY(w.openFile(path));
    DocumentTab* tab = w.currentDocument();
    QVERIFY(writeFile(path, "changed elsewhere\n"));
    QTRY_COMPARE_WITH_TIMEOUT(tab->editor()->content(), QByteArray("changed elsewhere\n"), 5000);
    QVERIFY(!tab->isModified());
    QVERIFY(tab->infoBar()->isHidden());  // silently

    // Atomic replacement (write elsewhere, rename over), as many editors save.
    const QString temp = dir_.filePath(QStringLiteral("follow.tmp"));
    QVERIFY(writeFile(temp, "replaced atomically\n"));
    QVERIFY(QFile::remove(path));
    QVERIFY(QFile::rename(temp, path));
    QTRY_COMPARE_WITH_TIMEOUT(tab->editor()->content(), QByteArray("replaced atomically\n"), 5000);
    QVERIFY(!tab->isModified());
    // And the replaced file is still watched.
    QVERIFY(writeFile(path, "third version\n"));
    QTRY_COMPARE_WITH_TIMEOUT(tab->editor()->content(), QByteArray("third version\n"), 5000);
}

void TestMainWindow::modifiedDocumentAsksBeforeReloading() {
    ScriptedWindow w;
    const QString path = file(QStringLiteral("ask.txt"), "disk\n");
    QVERIFY(w.openFile(path));
    DocumentTab* tab = w.currentDocument();
    type(tab, "mine ");
    QVERIFY(writeFile(path, "disk changed\n"));
    QTRY_VERIFY_WITH_TIMEOUT(!tab->infoBar()->isHidden(), 5000);
    QCOMPARE(tab->infoBar()->actionTexts(), (QStringList{QStringLiteral("Reload"), QStringLiteral("Keep Mine")}));
    QCOMPARE(tab->editor()->content(), QByteArray("mine disk\n"));  // nothing was lost

    QVERIFY(tab->infoBar()->trigger(QStringLiteral("Keep Mine")));
    QVERIFY(tab->isModified());
    QTest::qWait(400);
    QVERIFY(tab->infoBar()->isHidden());  // not asked again for the same change

    QVERIFY(writeFile(path, "disk changed again\n"));
    QTRY_VERIFY_WITH_TIMEOUT(!tab->infoBar()->isHidden(), 5000);
    QVERIFY(tab->infoBar()->trigger(QStringLiteral("Reload")));
    QCOMPARE(tab->editor()->content(), QByteArray("disk changed again\n"));
    QVERIFY(!tab->isModified());
}

void TestMainWindow::deletedFileIsReported() {
    ScriptedWindow w;
    const QString path = file(QStringLiteral("gone.txt"), "keep me\n");
    QVERIFY(w.openFile(path));
    DocumentTab* tab = w.currentDocument();
    QVERIFY(QFile::remove(path));
    QTRY_VERIFY_WITH_TIMEOUT(tab->isMissingOnDisk(), 5000);
    QVERIFY(tab->isModified());  // closing it now asks to save
    QVERIFY(w.tabs()->tabText(0).endsWith(QStringLiteral("●")));
    QCOMPARE(tab->editor()->content(), QByteArray("keep me\n"));
    QVERIFY(tab->infoBar()->trigger(QStringLiteral("Save")));
    QCOMPARE(readFile(path), QByteArray("keep me\n"));
    QVERIFY(!tab->isModified());

    // A file that comes back unchanged (e.g. restored by git) is simply found again.
    QVERIFY(QFile::rename(path, path + QStringLiteral(".bak")));
    QTRY_VERIFY_WITH_TIMEOUT(tab->isMissingOnDisk(), 5000);
    QVERIFY(QFile::rename(path + QStringLiteral(".bak"), path));
    w.checkAllDisks();
    QVERIFY(!tab->isMissingOnDisk());
    QVERIFY(!tab->isModified());
}

void TestMainWindow::ownSaveIsNotAChangeOnDisk() {
    ScriptedWindow w;
    const QString path = file(QStringLiteral("own.txt"), "x\n");
    QVERIFY(w.openFile(path));
    DocumentTab* tab = w.currentDocument();
    type(tab, "edit ");
    QVERIFY(w.save(tab));
    type(tab, "more ");
    QTest::qWait(600);  // the watcher reports our own save
    QVERIFY(tab->infoBar()->isHidden());
    QCOMPARE(tab->editor()->content(), QByteArray("edit more x\n"));
}

void TestMainWindow::largeFileOpensInTheBackground() {
    DocumentTab::setBackgroundLoadThreshold(1024);
    auto restore = qScopeGuard([] { DocumentTab::setBackgroundLoadThreshold(1024 * 1024); });
    ScriptedWindow w;
    QByteArray bytes;
    for (int i = 0; i < 50000; ++i) bytes += "row " + QByteArray::number(i) + "\n";
    const QString path = file(QStringLiteral("large.txt"), bytes);
    QVERIFY(w.openFile(path));
    DocumentTab* tab = w.currentDocument();
    QVERIFY(tab->isLoading());
    QCOMPARE(w.tabs()->count(), 1);  // it took the pristine tab
    QCOMPARE(w.tabs()->tabText(0), QStringLiteral("large.txt"));
    QVERIFY(w.openFile(path));  // opening it again while it loads goes to the same tab
    QCOMPARE(w.tabs()->count(), 1);
    QTRY_VERIFY_WITH_TIMEOUT(!tab->isLoading(), 10000);
    QCOMPARE(tab->editor()->content(), bytes);
    QCOMPARE(w.statusBarWidget()->encodingText(), QStringLiteral("UTF-8"));

    // A file that cannot be read in the background reports it and its new tab goes away.
    const QString bad = file(QStringLiteral("bad.txt"), QByteArray(5000, '\xF1'));  // not UTF-8
    DocumentTab* fresh = w.newDocument();
    QCOMPARE(fresh->load(bad, nullptr, false, plumacode::Encoding::Utf8), DocumentTab::LoadResult::Loading);
    QTRY_COMPARE_WITH_TIMEOUT(w.errors.size(), 1, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(w.tabs()->count(), 1, 1000);
}

QTEST_MAIN(TestMainWindow)
#include "tst_mainwindow.moc"

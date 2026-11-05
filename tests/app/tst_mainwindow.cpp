// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD
//
// MainWindow: tabs (U-01), opening and saving (F-01, F-02, F-10), unsaved-changes prompts and
// the status bar (U-02, L-02). Prompts are answered by a scripted subclass.

#include <QCloseEvent>
#include <QFile>
#include <QMenu>
#include <QMimeData>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>

#include <Scintilla.h>

#include "editor/EditorView.h"
#include "ui/DocumentTab.h"
#include "ui/MainWindow.h"
#include "ui/StatusBar.h"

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
    using MainWindow::Answer;
    Answer saveAnswer = Answer::Cancel;
    bool openBinary = false;
    bool saveAsUtf8 = false;
    QString savePath;
    QStringList openPaths;
    QStringList errors;
    int saveQuestions = 0;
    int binaryQuestions = 0;
    int savePathQuestions = 0;

    void close(QCloseEvent* event) { closeEvent(event); }

protected:
    Answer askToSave(DocumentTab*) override {
        ++saveQuestions;
        return saveAnswer;
    }
    bool askOpenBinary(const QString&) override {
        ++binaryQuestions;
        return openBinary;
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
    void closingTheLastTabLeavesAnEmptyDocument();
    void windowCloseCanBeCancelled();
    void binaryFilesAsk();
    void missingFileStartsANewDocumentThere();
    void untitledSaveAsksForAPath();
    void saveAsCannotTakeAnotherTabsFile();
    void unencodableSaveOffersUtf8();
    void foldersAreNotOpened();
    void statusBarShowsTheDocument();
    void statusBarMenusChangeTheDocument();
    void reopenWithEncodingDiscardsChanges();
    void droppedFilesAreOpened();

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

void TestMainWindow::closingTheLastTabLeavesAnEmptyDocument() {
    ScriptedWindow w;
    QVERIFY(w.openFile(file(QStringLiteral("a.txt"))));
    QVERIFY(w.closeTab(w.currentDocument()));
    QCOMPARE(w.tabs()->count(), 1);
    QVERIFY(w.currentDocument()->isPristine());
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

void TestMainWindow::binaryFilesAsk() {
    ScriptedWindow w;
    const QString path = file(QStringLiteral("data.bin"), QByteArray("\0\1\2", 3));
    w.openBinary = false;
    QVERIFY(!w.openFile(path));
    QCOMPARE(w.binaryQuestions, 1);
    QVERIFY(w.errors.isEmpty());  // declining is not an error
    QCOMPARE(w.tabs()->count(), 1);
    QVERIFY(w.currentDocument()->isPristine());

    w.openBinary = true;
    QVERIFY(w.openFile(path));
    QCOMPARE(w.currentDocument()->editor()->content(), QByteArray("\0\1\2", 3));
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

QTEST_MAIN(TestMainWindow)
#include "tst_mainwindow.moc"

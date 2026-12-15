// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Markdown in the editor's tabs (phase 2, block 5): the live preview in a tab and Cmd/Ctrl+E
// (MD-06), no Markdown work at startup (MD-NF-1), large files as source (MD-NF-6), links
// (MD-08), the outline (MD-11), no network without permission (NF-06), and find, go to line
// and the Edit menu in the Markdown view.

#include <QAction>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QLineEdit>
#include <QMenuBar>
#include <QPushButton>
#include <QScrollBar>
#include <QToolButton>
#include <QTextCursor>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBlock>
#include <QTreeWidget>
#include <QUrl>

#include <Scintilla.h>

#include "app/RecoveryStore.h"
#include "app/SettingsStore.h"
#include "editor/EditorView.h"
#include "markdown/MarkdownView.h"
#include "markdown/MdImages.h"
#include "markdown/MdLayout.h"
#include "markdown/MdOutline.h"
#include "ui/DocumentTab.h"
#include "ui/FindBar.h"
#include "ui/GoToLineBar.h"
#include "ui/InfoBar.h"
#include "ui/MainWindow.h"
#include "ui/StatusBar.h"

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

QAction* menuAction(QMainWindow* w, const QString& action) {
    for (QAction* m : w->menuBar()->actions()) {
        if (!m->menu()) continue;
        for (QAction* a : m->menu()->actions())
            if (a->text().remove(u'&') == action) return a;
    }
    return nullptr;
}

class Window : public MainWindow {
public:
    QList<QUrl> external;
    QStringList errors;

protected:
    Answer askToSave(DocumentTab*) override { return Answer::Discard; }
    bool askSaveAsUtf8(DocumentTab*, const QString&) override { return false; }
    QString askSavePath(DocumentTab*) override { return savePath; }
    void showError(const QString& title, const QString& text) override { errors << title + QStringLiteral(": ") + text; }
    void openExternal(const QUrl& url) override { external << url; }

public:
    QString savePath;
};

}  // namespace

class TestMarkdownTabs : public QObject {
    Q_OBJECT

private slots:
    void init() {
        QVERIFY(dir_.isValid());
        settings_ = dir_.filePath(QStringLiteral("config/settings.jsonc"));
        QFile::remove(settings_);
        SettingsStore::setUserPathForTesting(settings_);
        DocumentTab::setMarkdownSizeLimit(5 * 1024 * 1024);
    }

    // First: nothing has created a Markdown view in this process yet.
    void startupDoesNoMarkdownWork() {
        QCOMPARE(plumamd::MarkdownView::instancesCreated(), 0);
        Window w;
        w.show();
        QVERIFY(w.openFile(file(QStringLiteral("a.txt"), "text\n")));
        QVERIFY(w.openFile(file(QStringLiteral("b.cpp"), "int x;\n")));
        menuAction(&w, QStringLiteral("Find…"))->trigger();
        QCOMPARE(plumamd::MarkdownView::instancesCreated(), 0);
        QVERIFY(!plumamd::MarkdownView::fontsPrepared());
        // The first Markdown file creates one, and prepares its fonts.
        QVERIFY(w.openFile(file(QStringLiteral("c.md"), "# C\n")));
        QCOMPARE(plumamd::MarkdownView::instancesCreated(), 1);
        QVERIFY(plumamd::MarkdownView::fontsPrepared());
    }

    void markdownOpensInThePreview() {
        Window w;
        const QByteArray bytes = "\xEF\xBB\xBF# Title\r\n\r\nSome *text*.\r\n";
        const QString path = file(QStringLiteral("notes.md"), bytes);
        QVERIFY(w.openFile(path));
        DocumentTab* tab = w.currentDocument();
        QVERIFY(tab->isMarkdownView());
        QVERIFY(!tab->markdownSourceMode());
        QCOMPARE(tab->content(), QByteArray("# Title\n\nSome *text*.\n"));
        QCOMPARE(tab->editor()->send(SCI_GETLENGTH), 0);  // no second copy in the code editor
        QVERIFY(!tab->isModified());
        QCOMPARE(w.statusBarWidget()->languageText(), QStringLiteral("Markdown — Preview"));
        // Saved byte for byte, BOM and CRLF included.
        QVERIFY(w.save(tab));
        QCOMPARE(readFile(path), bytes);
        // An edit marks it modified, and is saved in the file's format.
        QTextCursor c(tab->markdownView()->document());
        c.movePosition(QTextCursor::End);
        c.insertText(QStringLiteral("More.\n"));
        QVERIFY(tab->isModified());
        QVERIFY(w.tabs()->tabText(w.tabs()->currentIndex()).endsWith(QStringLiteral("●")));
        QVERIFY(w.save(tab));
        QCOMPARE(readFile(path), QByteArray("\xEF\xBB\xBF# Title\r\n\r\nSome *text*.\r\nMore.\r\n"));
        QVERIFY(!tab->isModified());
    }

    void toggleIsRememberedPerFile() {
        Window w;
        const QString a = file(QStringLiteral("a.md"), "# A\n");
        const QString b = file(QStringLiteral("b.md"), "# B\n");
        QAction* toggle = menuAction(&w, QStringLiteral("Toggle Markdown Preview"));
        QVERIFY(toggle);
        QCOMPARE(toggle->shortcut(), QKeySequence(Qt::CTRL | Qt::Key_E));
        QVERIFY(w.openFile(a));
        toggle->trigger();
        QVERIFY(w.currentDocument()->markdownSourceMode());
        QCOMPARE(w.statusBarWidget()->languageText(), QStringLiteral("Markdown — Source"));
        QVERIFY(w.closeTab(w.currentDocument()));
        QVERIFY(w.openFile(b));
        QVERIFY(!w.currentDocument()->markdownSourceMode());  // another file: the default
        QVERIFY(w.openFile(a));
        QVERIFY(w.currentDocument()->markdownSourceMode());  // remembered
    }

    void defaultModeComesFromTheSettings() {
        QVERIFY(writeFile(settings_, R"({"markdown": {"defaultMode": "source"}})"));
        Window w;
        QVERIFY(w.openFile(file(QStringLiteral("s.md"), "# S\n")));
        QVERIFY(w.currentDocument()->isMarkdownView());
        QVERIFY(w.currentDocument()->markdownSourceMode());
    }

    void codeEditorMovesToThePreview() {
        Window w;
        DocumentTab* tab = w.currentDocument();
        tab->editor()->setContent("# Draft\n");
        tab->editor()->send(SCI_APPENDTEXT, 6, reinterpret_cast<sptr_t>("more.\n"));  // an unsaved change
        QVERIFY(!w.toggleMarkdownMode());  // plain text: nothing to do
        tab->setLanguage(LanguageRegistry::forPath(QStringLiteral("x.md")));
        QVERIFY(w.toggleMarkdownMode());
        QVERIFY(tab->isMarkdownView());
        QCOMPARE(tab->content(), QByteArray("# Draft\nmore.\n"));
        QVERIFY(tab->isModified());  // the change came along
        // Another language takes it back to the code editor.
        tab->setLanguage(LanguageRegistry::forPath(QStringLiteral("x.txt")));
        QVERIFY(!tab->isMarkdownView());
        QCOMPARE(tab->editor()->content(), QByteArray("# Draft\nmore.\n"));
        QVERIFY(tab->isModified());
    }

    void saveAsMarkdownKeepsTheCodeEditor() {
        Window w;
        DocumentTab* tab = w.currentDocument();
        tab->editor()->setContent("# New\n");
        w.savePath = dir_.filePath(QStringLiteral("new.md"));
        QVERIFY(w.saveAs(tab));
        QCOMPARE(tab->language().name, QStringLiteral("Markdown"));
        QVERIFY(!tab->isMarkdownView());  // Cmd+E moves it when wanted
        QVERIFY(w.toggleMarkdownMode());
        QVERIFY(tab->isMarkdownView());
        QVERIFY(!tab->isModified());
    }

    void largeMarkdownOpensAsSource() {
        DocumentTab::setMarkdownSizeLimit(64);
        Window w;
        QByteArray big = "# Big\n";
        while (big.size() < 200) big += "Some text in a long Markdown file.\n";
        QVERIFY(w.openFile(file(QStringLiteral("big.md"), big)));
        DocumentTab* tab = w.currentDocument();
        QVERIFY(!tab->isMarkdownView());
        QCOMPARE(tab->editor()->content(), big);
        QVERIFY2(tab->infoBar()->text().contains(QStringLiteral("source code")), qPrintable(tab->infoBar()->text()));
        tab->infoBar()->dismiss();
        QVERIFY(!w.toggleMarkdownMode());
        QVERIFY(!tab->isMarkdownView());
        QVERIFY(!tab->infoBar()->text().isEmpty());
        // MD-NF-6: the preview can still be asked for.
        QPushButton* anyway = nullptr;
        for (QPushButton* b : tab->infoBar()->findChildren<QPushButton*>())
            if (b->text() == QStringLiteral("Show Preview Anyway")) anyway = b;
        QVERIFY(anyway);
        anyway->click();
        QVERIFY(tab->isMarkdownView());
        QCOMPARE(tab->content(), big);
    }

    // MD-02: the status bar switches too, and the switch keeps the caret, the selection, the
    // scroll and the undo history.
    void statusBarSwitchKeepsTheState() {
        Window w;
        w.resize(600, 300);
        w.show();
        QByteArray text;
        for (int i = 1; i <= 200; ++i) text += "Line " + QByteArray::number(i) + " of some *text*.\n\n";
        QVERIFY(w.openFile(file(QStringLiteral("state.md"), text)));
        DocumentTab* tab = w.currentDocument();
        plumamd::MarkdownView* view = tab->markdownView();
        QVERIFY(view);
        QToolButton* mode = nullptr;
        for (QToolButton* b : w.statusBarWidget()->findChildren<QToolButton*>())
            if (b->text() == QStringLiteral("Preview")) mode = b;
        QVERIFY(mode);
        QVERIFY(mode->isVisible());

        QTextCursor cursor = view->textCursor();
        cursor.setPosition(1000);
        view->setTextCursor(cursor);
        view->insertPlainText(QStringLiteral("typed "));
        cursor = view->textCursor();
        cursor.setPosition(1500);
        cursor.setPosition(1520, QTextCursor::KeepAnchor);
        view->setTextCursor(cursor);
        view->verticalScrollBar()->setValue(view->verticalScrollBar()->maximum() / 2);
        QVERIFY(view->verticalScrollBar()->value() > 0);
        // The modes have different heights: what stays is the text at the top.
        const int top = view->cursorForPosition(QPoint(0, 0)).blockNumber();

        mode->click();
        QVERIFY(tab->markdownSourceMode());
        QCOMPARE(mode->text(), QStringLiteral("Source"));
        QCOMPARE(view->cursorForPosition(QPoint(0, 0)).blockNumber(), top);
        mode->click();
        QVERIFY(!tab->markdownSourceMode());
        QCOMPARE(mode->text(), QStringLiteral("Preview"));
        QCOMPARE(tab->markdownView(), view);
        QCOMPARE(view->textCursor().anchor(), 1500);
        QCOMPARE(view->textCursor().position(), 1520);
        QCOMPARE(view->cursorForPosition(QPoint(0, 0)).blockNumber(), top);
        QVERIFY(view->document()->isUndoAvailable());
        view->document()->undo();
        QVERIFY(!view->text().contains(QStringLiteral("typed ")));

        // Not Markdown: no button.
        QVERIFY(w.openFile(file(QStringLiteral("plain.txt"), "x\n")));
        QVERIFY(!mode->isVisible());
    }

    // MD-10: pasted images go to the folder the settings name.
    void attachmentsFolderSetting() {
        QVERIFY(writeFile(settings_, R"({"markdown": {"attachmentsFolder": "img/pasted"}})"));
        Window w;
        QVERIFY(w.openFile(file(QStringLiteral("att.md"), "# A\n")));
        QCOMPARE(w.currentDocument()->markdownView()->attachmentsFolder(), QStringLiteral("img/pasted"));
    }

    void links() {
        Window w;
        file(QStringLiteral("docs/other.md"), "# Other\n");
        file(QStringLiteral("docs/pic.png"), QByteArray("\x89PNG\r\n\x1A\n\0\0\0\rIHDR", 16));
        const QString main = file(QStringLiteral("docs/main.md"), "# Main\n\nText\n\n## Second Heading\n\nEnd\n");
        QVERIFY(w.openFile(main));
        DocumentTab* tab = w.currentDocument();

        w.openLink(tab, QStringLiteral("https://example.com/page"));
        QCOMPARE(w.external, QList<QUrl>{QUrl(QStringLiteral("https://example.com/page"))});

        w.openLink(tab, QStringLiteral("#second-heading"));
        QCOMPARE(tab->caretLine(), 5);

        w.openLink(tab, QStringLiteral("pic.png"));  // not text: its own application
        QCOMPARE(w.external.last(), QUrl::fromLocalFile(QFileInfo(dir_.filePath(QStringLiteral("docs/pic.png"))).absoluteFilePath()));

        w.openLink(tab, QStringLiteral("missing.md"));
        QVERIFY(tab->infoBar()->text().startsWith(QStringLiteral("Cannot find")));

        w.openLink(tab, QStringLiteral("other.md#other"));
        QCOMPARE(w.currentDocument()->fileName(), QStringLiteral("other.md"));
        QVERIFY(w.currentDocument()->isMarkdownView());
        QCOMPARE(w.tabs()->count(), 2);
    }

    // TB-11: Edit > Insert Table, in the preview and in the source.
    void insertTableCommand() {
        Window w;
        QVERIFY(w.openFile(file(QStringLiteral("table.md"), "# Title\n")));
        DocumentTab* tab = w.currentDocument();
        QVERIFY(tab->isMarkdownView());
        QAction* insert = w.commands().action(QStringLiteral("insert_table"));
        QVERIFY(insert);
        tab->textTarget()->goToLine(1, 1);
        insert->trigger();
        QVERIFY(QString::fromUtf8(tab->content()).contains(QStringLiteral("| Column 1 | Column 2 | Column 3 |")));

        // The source mode of the preview: the same.
        QVERIFY(w.toggleMarkdownMode());
        QVERIFY(tab->markdownView()->sourceMode());
        insert->trigger();
        QCOMPARE(QString::fromUtf8(tab->content()).count(QStringLiteral("| Column 1 |")), 2);

        // The code editor (a Markdown document that is not in the preview): after the current
        // line, apart from it, the first header selected.
        Window plain;
        tab = plain.currentDocument();
        tab->editor()->setContent("> Quote\n");
        tab->setLanguage(LanguageRegistry::forPath(QStringLiteral("x.md")));
        QVERIFY(tab->isMarkdown() && !tab->isMarkdownView());
        tab->editor()->send(SCI_GOTOPOS, 0);
        insert = plain.commands().action(QStringLiteral("insert_table"));
        insert->trigger();
        QCOMPARE(QString::fromUtf8(tab->content()),
                 QStringLiteral("> Quote\n> \n> | Column 1 | Column 2 | Column 3 |\n> | --- | --- | --- |\n> |  |  |  |\n> |  |  |  |\n"));
        QByteArray selected(tab->editor()->send(SCI_GETSELTEXT, 0, 0) + 1, '\0');
        tab->editor()->send(SCI_GETSELTEXT, 0, reinterpret_cast<sptr_t>(selected.data()));
        QCOMPARE(QByteArray(selected.constData()), QByteArray("Column 1"));
        tab->editor()->send(SCI_UNDO);
        QCOMPARE(QString::fromUtf8(tab->content()), QStringLiteral("> Quote\n"));

        // Not Markdown: said, nothing inserted.
        tab->setLanguage(LanguageRegistry::forPath(QStringLiteral("x.txt")));
        insert->trigger();
        QCOMPARE(QString::fromUtf8(tab->content()), QStringLiteral("> Quote\n"));
    }

    // TB-09: "markdown.wrapTables" wraps every table; the table menu's "Wrap Text in All
    // Tables" writes it, and the open views follow.
    void wrapTablesSetting() {
        QVERIFY(writeFile(settings_, R"({"markdown": {"wrapTables": true}})"));
        Window w;
        QVERIFY(w.openFile(file(QStringLiteral("wrap.md"), "| a | b |\n| --- | --- |\n| c | d |\n")));
        plumamd::MarkdownView* view = w.currentDocument()->markdownView();
        QVERIFY(view->mdLayout()->tablesWrapByDefault());
        emit view->tablesWrapByDefaultRequested(false);
        QVERIFY(QString::fromUtf8(readFile(settings_)).contains(QStringLiteral("\"wrapTables\": false")));
        QTRY_VERIFY(!view->mdLayout()->tablesWrapByDefault());
    }

    // MD-21: following links to other Markdown documents, as on GitHub.
    void linksToOtherDocuments() {
        Window w;
        QVERIFY(QDir(dir_.path()).mkpath(QStringLiteral("repo/.git")));
        file(QStringLiteral("repo/guide/README.md"), "# Guide\n");
        file(QStringLiteral("repo/notes.md"), "# Notes\n\nIntro\n\n## Set Up\n\nSteps\n");
        const QString main = file(QStringLiteral("repo/docs/main.md"), "# Main\n");
        QVERIFY(w.openFile(main));
        DocumentTab* tab = w.currentDocument();

        // At a heading of the other document.
        w.openLink(tab, QStringLiteral("../notes.md#set-up"));
        QCOMPARE(w.currentDocument()->fileName(), QStringLiteral("notes.md"));
        QVERIFY(w.currentDocument()->isMarkdownView());
        QCOMPARE(w.currentDocument()->caretLine(), 5);

        // Already open: the same tab, at the heading.
        w.currentDocument()->textTarget()->goToLine(1, 1);
        w.openLink(tab, QStringLiteral("../notes.md#Set%20Up"));
        QCOMPARE(w.currentDocument()->caretLine(), 5);
        QCOMPARE(w.tabs()->count(), 2);

        // From the root of the repository; without extension.
        w.openLink(tab, QStringLiteral("/notes"));
        QCOMPARE(w.currentDocument()->fileName(), QStringLiteral("notes.md"));
        QCOMPARE(w.tabs()->count(), 2);

        // A folder: its README.
        w.openLink(tab, QStringLiteral("/guide/"));
        QCOMPARE(QFileInfo(w.currentDocument()->path()).absoluteFilePath(),
                 QFileInfo(dir_.filePath(QStringLiteral("repo/guide/README.md"))).absoluteFilePath());

        // A heading that is not there: said in the other document.
        w.openLink(tab, QStringLiteral("../notes.md#nowhere"));
        QVERIFY(w.currentDocument()->infoBar()->text().contains(QStringLiteral("nowhere")));
    }

    void cmdClickActivatesALink() {
        Window w;
        w.resize(800, 600);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        const QString path = file(QStringLiteral("click.md"), "Intro line\n\nSee [the site](https://example.org/x) now.\n");
        QVERIFY(w.openFile(path));
        plumamd::MarkdownView* view = w.currentDocument()->markdownView();
        QVERIFY(view);
        QCOMPARE(view->linkAt(view->document()->findBlockByNumber(2).position() + 8), QStringLiteral("https://example.org/x"));
        QCOMPARE(view->linkAt(1), QString());
        // Click the middle of "the site" with Cmd/Ctrl.
        QTextCursor c(view->document()->findBlockByNumber(2));
        c.setPosition(c.position() + 8);
        const QPoint at = view->cursorRect(c).center();
        QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::ControlModifier, at);
        QCOMPARE(w.external, QList<QUrl>{QUrl(QStringLiteral("https://example.org/x"))});
        // A plain click only moves the caret.
        QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, at);
        QCOMPARE(w.external.size(), 1);
    }

    void referenceLinks() {
        const QString text = QStringLiteral("Go to [the docs][ref].\n\nMore text.\n\n[ref]: https://example.com/docs\n");
        QCOMPARE(plumamd::linkAt(text, 9), QStringLiteral("https://example.com/docs"));
        Window w;
        QVERIFY(w.openFile(file(QStringLiteral("ref.md"), text.toUtf8())));
        QCOMPARE(w.currentDocument()->markdownView()->linkAt(9), QStringLiteral("https://example.com/docs"));
    }

    void outline() {
        Window w;
        const QString md = file(QStringLiteral("o.md"), "---\ntitle: x\n---\n# One\n\ntext\n\n## Two *em*\n\n### Three\n\n# Four\n");
        QVERIFY(w.openFile(md));
        QAction* action = menuAction(&w, QStringLiteral("Outline"));
        QVERIFY(action);
        action->trigger();
        QVERIFY(w.outlinePanel()->isVisibleTo(&w));
        QTreeWidget* tree = w.outlineTree();
        QCOMPARE(tree->topLevelItemCount(), 2);
        QCOMPARE(tree->topLevelItem(0)->text(0), QStringLiteral("One"));
        QCOMPARE(tree->topLevelItem(0)->child(0)->text(0), QStringLiteral("Two *em*"));
        QCOMPARE(tree->topLevelItem(0)->child(0)->child(0)->text(0), QStringLiteral("Three"));
        QCOMPARE(tree->topLevelItem(1)->text(0), QStringLiteral("Four"));
        // Clicking a heading goes there.
        emit tree->itemActivated(tree->topLevelItem(1), 0);
        QCOMPARE(w.currentDocument()->caretLine(), 12);
        // It follows edits.
        QTextCursor c(w.currentDocument()->markdownView()->document());
        c.movePosition(QTextCursor::End);
        c.insertText(QStringLiteral("\n# Five\n"));
        QTRY_COMPARE(tree->topLevelItemCount(), 3);
        // Other documents have no outline.
        w.newDocument();
        QCOMPARE(tree->topLevelItemCount(), 1);
        QVERIFY(!(tree->topLevelItem(0)->flags() & Qt::ItemIsEnabled));
    }

    void findAndReplaceInThePreview() {
        Window w;
        w.show();
        QVERIFY(w.openFile(file(QStringLiteral("f.md"), "# Café\n\nUn café, otro café y más CAFÉ.\n")));
        DocumentTab* tab = w.currentDocument();
        FindBar* bar = w.findBar();
        QCOMPARE(bar->target(), tab->textTarget());
        bar->showReplace();
        bar->findField()->setText(QStringLiteral("café"));  // QTest cannot type "é"
        emit bar->findField()->textEdited(bar->findField()->text());
        QCOMPARE(bar->status(), QStringLiteral("1 of 4"));
        QCOMPARE(tab->markdownView()->textCursor().selectedText(), QStringLiteral("Café"));
        QTest::keyClick(bar->findField(), Qt::Key_Return);
        QCOMPARE(bar->status(), QStringLiteral("2 of 4"));
        QCOMPARE(tab->markdownView()->textCursor().selectionStart(), 11);  // UTF-16 position
        bar->replaceField()->setText(QStringLiteral("té"));
        QCOMPARE(bar->replaceAll(), 4);
        QCOMPARE(tab->content(), QByteArray("# té\n\nUn té, otro té y más té.\n"));
        // One undo step, through the Edit menu.
        tab->markdownView()->setFocus();
        menuAction(&w, QStringLiteral("Undo"))->trigger();
        QCOMPARE(tab->content(), QByteArray("# Café\n\nUn café, otro café y más CAFÉ.\n"));
    }

    void goToLineInThePreview() {
        Window w;
        QByteArray text;
        for (int i = 1; i <= 300; ++i) text += "Line " + QByteArray::number(i) + "\n\n";
        QVERIFY(w.openFile(file(QStringLiteral("g.md"), text)));
        w.goToLineBar()->open();
        QTest::keyClicks(w.goToLineBar()->field(), QStringLiteral("201:3"));
        QTest::keyClick(w.goToLineBar()->field(), Qt::Key_Return);
        QCOMPARE(w.currentDocument()->caretLine(), 201);
        QCOMPARE(w.currentDocument()->caretColumn(), 3);
    }

    void remoteImagesNeedPermission() {
        const QByteArray md = "# Pics\n\n![remote](https://example.com/a.png)\n";
        {
            Window w;
            w.show();
            QVERIFY(w.openFile(file(QStringLiteral("r.md"), md)));
            plumamd::ImageStore* images = w.currentDocument()->markdownView()->mdLayout()->imageStore();
            QTest::qWait(50);
            QVERIFY(!images->remoteAllowed());
            QCOMPARE(images->remoteRequests(), 0);  // NF-06: nothing went to the network
        }
        QVERIFY(writeFile(settings_, R"({"markdown": {"remoteImages": "always"}})"));
        Window w;
        QVERIFY(w.openFile(file(QStringLiteral("r2.md"), md)));
        QVERIFY(w.currentDocument()->markdownView()->mdLayout()->imageStore()->remoteAllowed());
    }

    // MD-07 and B-04: from the menu (and so the palette), in this document or always.
    void remoteImagesFromTheMenu() {
        const QByteArray md = "![remote](https://example.com/a.png)\n";
        QVERIFY(writeFile(settings_, "{\n    // mine\n}\n"));
        Window w;
        QVERIFY(w.openFile(file(QStringLiteral("m1.md"), md)));
        DocumentTab* first = w.currentDocument();
        QVERIFY(w.openFile(file(QStringLiteral("m2.md"), md)));
        DocumentTab* second = w.currentDocument();
        auto allowed = [](DocumentTab* tab) { return tab->markdownView()->mdLayout()->imageStore()->remoteAllowed(); };
        QVERIFY(!allowed(first) && !allowed(second));
        for (DocumentTab* tab : {first, second})  // nothing goes to the network
            tab->markdownView()->mdLayout()->imageStore()->setFetcher([](const QUrl&, std::function<void(QByteArray, QString)>) {});
        w.commands().action(QStringLiteral("load_remote_images"))->trigger();
        QVERIFY(allowed(second));
        QVERIFY(!allowed(first));  // only this document
        w.commands().action(QStringLiteral("always_load_remote_images"))->trigger();
        QTRY_VERIFY(allowed(first));
        QFile f(settings_);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray content = f.readAll();
        QVERIFY2(content.contains("\"remoteImages\": \"always\"") && content.contains("// mine"), content.constData());
    }

    void appearanceFollowsSettingsAndZoom() {
        QVERIFY(writeFile(settings_, R"({"theme": "dark", "markdown": {"maxWidth": 600, "fontSize": 16}})"));
        Window w;
        QVERIFY(w.openFile(file(QStringLiteral("z.md"), "# Z\n")));
        plumamd::MdLayout* layout = w.currentDocument()->markdownView()->mdLayout();
        QVERIFY(layout->theme().dark);
        QCOMPARE(layout->theme().markdown.maxWidth, 600.0);
        QCOMPARE(layout->theme().markdown.fontSize, 16.0);
        w.setZoom(2);
        QCOMPARE(layout->theme().markdown.fontSize, 18.0);
        w.setZoom(0);
        QCOMPARE(layout->theme().markdown.fontSize, 16.0);
    }

    // MD-18: the preview light or dark whatever the theme, from its button or the View menu,
    // in every Markdown document of the window; the theme's own appearance is no override.
    void lightOrDarkPreview() {
        QVERIFY(writeFile(settings_, R"({"theme": "dark"})"));
        Window w;
        w.resize(900, 600);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(w.openFile(file(QStringLiteral("p1.md"), "# One\n\n```cpp\nint x;\n```\n")));
        plumamd::MarkdownView* one = w.currentDocument()->markdownView();
        QVERIFY(one->isDark());
        QToolButton* button = one->appearanceButton();
        QVERIFY(button && button->isVisible());
        QCOMPARE(button->toolTip(), QStringLiteral("Light Preview"));
        // Near the top right of the page.
        QVERIFY(button->geometry().right() > one->viewport()->width() - 50);
        QVERIFY(button->geometry().top() < 30);

        button->click();
        QVERIFY(!one->isDark());
        const plumacode::Theme& light = plumacode::Theme::builtin(false);
        QCOMPARE(one->palette().color(QPalette::Base), QColor::fromRgb(QRgb(light.markdown.colors.background)));
        // What is painted, not only the palette: the page's background at the bottom left.
        QCOMPARE(one->viewport()->grab().toImage().pixelColor(5, one->viewport()->height() - 5),
                 QColor::fromRgb(QRgb(light.markdown.colors.background)));
        QCOMPARE(one->mdLayout()->theme().syntax[0].color, light.syntax[0].color);  // code too
        QCOMPARE(button->toolTip(), QStringLiteral("Dark Preview"));
        QCOMPARE(w.workspace().markdownDark, std::optional<bool>(false));
        // Another document of the window follows; the code editor does not change.
        QVERIFY(w.openFile(file(QStringLiteral("p2.md"), "# Two\n")));
        QVERIFY(!w.currentDocument()->markdownView()->isDark());

        // The View menu turns it back, which is the theme's again: no override.
        menuAction(&w, QStringLiteral("Light or Dark Preview"))->trigger();
        QVERIFY(one->isDark());
        QVERIFY(w.currentDocument()->markdownView()->isDark());
        QVERIFY(!w.workspace().markdownDark);

        // The session keeps it.
        button->click();
        MainWindow::Workspace saved = w.workspace();
        Window w2;
        w2.restoreWorkspace(saved);
        QVERIFY(w2.openFile(file(QStringLiteral("p3.md"), "# Three\n")));
        QVERIFY(!w2.currentDocument()->markdownView()->isDark());
    }

    void changesOnDiskReloadThePreview() {
        Window w;
        const QString path = file(QStringLiteral("d.md"), "# One\n");
        QVERIFY(w.openFile(path));
        QTest::qWait(1100);  // a different modification time
        QVERIFY(writeFile(path, "# Two\n"));
        w.checkAllDisks();
        QVERIFY(w.currentDocument()->isMarkdownView());
        QCOMPARE(w.currentDocument()->content(), QByteArray("# Two\n"));
        QVERIFY(!w.currentDocument()->isModified());
    }

    void unsavedMarkdownIsBackedUp() {
        QTemporaryDir recoveryRoot;
        RecoveryStore store(recoveryRoot.path());
        QVERIFY(store.open());
        Window w;
        store.watch(&w);
        QVERIFY(w.openFile(file(QStringLiteral("backup.md"), "# Saved\n")));
        QTextCursor c(w.currentDocument()->markdownView()->document());
        c.movePosition(QTextCursor::End);
        c.insertText(QStringLiteral("Unsaved line\n"));
        store.flush();
        QStringList texts;
        for (const QFileInfo& f : QDir(store.sessionPath()).entryInfoList({QStringLiteral("*.txt")}, QDir::Files))
            texts << QString::fromUtf8(readFile(f.absoluteFilePath()));
        QCOMPARE(texts, QStringList{QStringLiteral("# Saved\nUnsaved line\n")});
    }

    void newMarkdownFileFromTheCommandLine() {
        Window w;
        QVERIFY(w.openFile(dir_.filePath(QStringLiteral("brand-new.md"))));
        QVERIFY(w.currentDocument()->isMarkdownView());
        QVERIFY(w.currentDocument()->content().isEmpty());
    }

private:
    QString file(const QString& name, const QByteArray& bytes) {
        const QString path = dir_.filePath(name);
        writeFile(path, bytes);
        return path;
    }

    QTemporaryDir dir_;
    QString settings_;
};

QTEST_MAIN(TestMarkdownTabs)
#include "tst_markdowntabs.moc"

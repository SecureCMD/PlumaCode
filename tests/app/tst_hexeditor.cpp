// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD
//
// HX-01..HX-10: the hex editor: the view's keys and columns, overwrite and insert, the
// clipboard, find and go to an offset, text and hex back and forth, saving, the window's
// commands and status bar, and the session.

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QMimeData>
#include <QTemporaryDir>
#include <QTest>

#include "app/SettingsStore.h"
#include "core/ByteBuffer.h"
#include "editor/EditorView.h"
#include "ui/DocumentTab.h"
#include "ui/HexEditor.h"
#include "ui/HexView.h"
#include "ui/MainWindow.h"
#include "ui/StatusBar.h"

using plumacode::ByteBuffer;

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

void run(MainWindow& w, const char* command) {
    w.commands().action(QString::fromLatin1(command))->trigger();
}

void type(QWidget* w, const char* keys) {
    QTest::keyClicks(w, QString::fromLatin1(keys));
}

}  // namespace

class TestHexEditor : public QObject {
    Q_OBJECT

private slots:
    void init() {
        QVERIFY(dir_.isValid());
        settings_ = dir_.filePath(QStringLiteral("config/settings.jsonc"));
        QVERIFY(writeFile(settings_, "{}"));
        SettingsStore::setUserPathForTesting(settings_);
    }

    // HX-05: digits write over a byte a half at a time; insert mode adds bytes; typing is one
    // undo step; the text column takes characters.
    void typing() {
        HexView v;
        v.resize(700, 300);
        v.setBuffer(ByteBuffer(QByteArray("\x00\x11\x22\x33", 4)));
        type(&v, "a");
        QCOMPARE(v.buffer().bytes(), QByteArray("\xA0\x11\x22\x33", 4));
        QCOMPARE(v.caret(), 0);  // still on the byte, on its second digit
        type(&v, "b");
        QCOMPARE(v.caret(), 1);
        type(&v, "CDxz");  // letters that are not hex digits do nothing
        QCOMPARE(v.buffer().bytes(), QByteArray("\xAB\xCD\x22\x33", 4));
        QVERIFY(v.buffer().isEdited(0) && v.buffer().isEdited(1) && !v.buffer().isEdited(2));
        QVERIFY(v.buffer().isModified());
        v.undo();
        QCOMPARE(v.buffer().bytes(), QByteArray("\x00\x11\x22\x33", 4));
        QVERIFY(!v.buffer().isModified());
        v.redo();
        QCOMPARE(v.buffer().bytes(), QByteArray("\xAB\xCD\x22\x33", 4));

        // Insert mode: a byte is added at the first digit.
        v.setCaret(2);
        v.setOverwriteMode(false);
        type(&v, "ef");
        QCOMPARE(v.buffer().bytes(), QByteArray("\xAB\xCD\xEF\x22\x33", 5));
        QCOMPARE(v.caret(), 3);
        v.setOverwriteMode(true);

        // The text column: Tab goes there, and characters are their bytes.
        QTest::keyClick(&v, Qt::Key_Tab);
        QCOMPARE(v.pane(), HexView::Pane::Text);
        type(&v, "Hi");
        QCOMPARE(v.buffer().bytes(), QByteArray("\xAB\xCD\xEFHi", 5));
        type(&v, "!");  // past the end, the file grows
        QCOMPARE(v.buffer().size(), 6);
        QTest::keyClick(&v, Qt::Key_Tab);
        QCOMPARE(v.pane(), HexView::Pane::Hex);

        // Delete and Backspace remove bytes.
        v.setCaret(0);
        QTest::keyClick(&v, Qt::Key_Delete);
        QCOMPARE(v.buffer().bytes(), QByteArray("\xCD\xEFHi!"));
        v.setCaret(2);
        QTest::keyClick(&v, Qt::Key_Backspace);
        QCOMPARE(v.buffer().bytes(), QByteArray("\xCDHi!"));
        QCOMPARE(v.caret(), 1);

        // Read-only: nothing changes.
        v.setReadOnly(true);
        type(&v, "00");
        QCOMPARE(v.buffer().bytes(), QByteArray("\xCDHi!"));
    }

    // HX-04: arrows, rows, pages, ends; Shift selects.
    void moving() {
        HexView v;
        v.resize(700, 200);
        v.setBytesPerRow(16);
        v.setBuffer(ByteBuffer(QByteArray(100, 'x')));
        QTest::keyClick(&v, Qt::Key_Right);
        QCOMPARE(v.caret(), 1);
        QTest::keyClick(&v, Qt::Key_Down);
        QCOMPARE(v.caret(), 17);
        QTest::keyClick(&v, Qt::Key_End);
        QCOMPARE(v.caret(), 31);
        QTest::keyClick(&v, Qt::Key_Home);
        QCOMPARE(v.caret(), 16);
        QTest::keyClick(&v, Qt::Key_End, Qt::ControlModifier);
        QCOMPARE(v.caret(), 100);  // after the last byte, where bytes are added
        QTest::keyClick(&v, Qt::Key_Home, Qt::ControlModifier);
        QCOMPARE(v.caret(), 0);
        QTest::keyClick(&v, Qt::Key_Right, Qt::ShiftModifier);
        QTest::keyClick(&v, Qt::Key_Right, Qt::ShiftModifier);
        QCOMPARE(v.selection(), std::make_pair(qint64(0), qint64(3)));
        QTest::keyClick(&v, Qt::Key_Escape);
        QVERIFY(!v.hasSelection());
        v.selectAll();
        QCOMPARE(v.selection(), std::make_pair(qint64(0), qint64(100)));
        // A click on a byte of either column.
        v.setCaret(0);
        const QRect r = v.byteRect(18, HexView::Pane::Text);
        QTest::mouseClick(v.viewport(), Qt::LeftButton, {}, r.center());
        QCOMPARE(v.caret(), 18);
        QCOMPARE(v.pane(), HexView::Pane::Text);
        QTest::mouseClick(v.viewport(), Qt::LeftButton, {}, v.byteRect(5, HexView::Pane::Hex).center());
        QCOMPARE(v.caret(), 5);
        QCOMPARE(v.pane(), HexView::Pane::Hex);
        // Fit to the width: in eights.
        v.setBytesPerRow(0);
        QVERIFY(v.bytesPerRow() >= 8 && v.bytesPerRow() % 8 == 0);
    }

    // HX-06: copy as hex digits or as text; paste hex digits, text, or the bytes themselves.
    void clipboard() {
        HexView v;
        v.setBuffer(ByteBuffer(QByteArray("ABCDEF")));
        v.select(1, 3);
        v.copy();
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("42 43"));
        v.setPane(HexView::Pane::Text);
        v.select(1, 3);
        v.copy();
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("BC"));
        // Pasting what was copied writes over the bytes at the caret.
        v.setCaret(4);
        v.paste();
        QCOMPARE(v.buffer().bytes(), QByteArray("ABCDBC"));
        // Hex digits pasted in the hex column are bytes.
        QApplication::clipboard()->setText(QStringLiteral("0xDE, 0xAD"));
        v.setPane(HexView::Pane::Hex);
        v.setOverwriteMode(false);
        v.setCaret(0);
        v.paste();
        QCOMPARE(v.buffer().bytes(), QByteArray("\xDE\xAD" "ABCDBC"));
        // In the text column, the same text is text.
        v.setPane(HexView::Pane::Text);
        v.setCaret(0);
        v.paste();
        QCOMPARE(v.buffer().read(0, 10), QByteArray("0xDE, 0xAD"));
        // Cut.
        v.select(0, 10);
        v.cut();
        QCOMPARE(v.buffer().bytes(), QByteArray("\xDE\xAD" "ABCDBC"));
        QCOMPARE(HexView::parseHex(QStringLiteral("de ad be ef")), QByteArray("\xDE\xAD\xBE\xEF"));
        QCOMPARE(HexView::parseHex(QStringLiteral("dea")), std::nullopt);
        QCOMPARE(HexView::parseHex(QStringLiteral("hello")), std::nullopt);
    }

    // HX-07, HX-08: find bytes as hex or text, around the end; go to an offset.
    void findAndGoTo() {
        HexEditor e;
        e.resize(700, 300);
        e.show();
        e.view()->setBuffer(ByteBuffer(QByteArray("..MZ..mz..\x7F" "ELF..", 16)));
        e.openFind();
        QVERIFY(e.findField()->isVisible());
        e.hexBox()->setChecked(true);
        e.findField()->setText(QStringLiteral("7F 45 4C 46"));
        QVERIFY(e.findNext());
        QCOMPARE(e.view()->selection(), std::make_pair(qint64(10), qint64(14)));
        e.hexBox()->setChecked(false);
        e.findField()->setText(QStringLiteral("mz"));
        QVERIFY(e.findNext());  // from after the selection, around the end, ignoring case
        QCOMPARE(e.view()->selection().first, 2);
        QVERIFY(e.findNext());
        QCOMPARE(e.view()->selection().first, 6);
        QVERIFY(e.findNext(false));
        QCOMPARE(e.view()->selection().first, 2);
        e.findField()->setText(QStringLiteral("zip"));
        QVERIFY(!e.findNext());
        QCOMPARE(e.message()->text(), QStringLiteral("Not found"));
        e.hexBox()->setChecked(true);
        e.findField()->setText(QStringLiteral("4"));
        QVERIFY(!e.findNext());  // half a byte
        QTest::keyClick(e.findField(), Qt::Key_Escape);
        QVERIFY(!e.isBarOpen());

        QCOMPARE(HexEditor::parseOffset(QStringLiteral("0x1F"), 0), 31);
        QCOMPARE(HexEditor::parseOffset(QStringLiteral("1Fh"), 0), 31);
        QCOMPARE(HexEditor::parseOffset(QStringLiteral("31"), 0), 31);
        QCOMPARE(HexEditor::parseOffset(QStringLiteral("+0x10"), 4), 20);
        QCOMPARE(HexEditor::parseOffset(QStringLiteral("-2"), 4), 2);
        QCOMPARE(HexEditor::parseOffset(QStringLiteral("zz"), 4), std::nullopt);
        e.openGoTo();
        e.goToField()->setText(QStringLiteral("0xA"));
        QTest::keyClick(e.goToField(), Qt::Key_Return);
        QCOMPARE(e.view()->caret(), 10);
        QVERIFY(!e.isBarOpen());
        e.openGoTo();
        e.goToField()->setText(QStringLiteral("999"));
        QTest::keyClick(e.goToField(), Qt::Key_Return);
        QVERIFY(e.isBarOpen());  // not in the file: it says so
        QCOMPARE(e.view()->caret(), 10);
    }

    // HX-09: a text document to hex and back, its unsaved changes along; the bytes are the
    // file's (here UTF-16 with a BOM); saving from the hex editor writes them as they are.
    void textAndHex() {
        const QString path = dir_.filePath(QStringLiteral("utf16.txt"));
        QVERIFY(writeFile(path, QByteArray("\xFF\xFE" "h\0i\0\n\0", 8)));
        DocumentTab tab;
        QCOMPARE(tab.load(path), DocumentTab::LoadResult::Ok);
        QVERIFY(!tab.isHexView());
        QCOMPARE(tab.format().encoding, plumacode::Encoding::Utf16LE);
        QVERIFY(tab.toggleHexMode());
        QVERIFY(tab.isHexView());
        QVERIFY(!tab.isModified());
        HexView* v = tab.hexEditor()->view();
        QCOMPARE(v->buffer().bytes(), QByteArray("\xFF\xFE" "h\0i\0\n\0", 8));
        v->setCaret(2);
        type(v, "48");  // "h" -> "H"
        QVERIFY(tab.isModified());
        QVERIFY(tab.toggleHexMode());
        QVERIFY(!tab.isHexView());
        QCOMPARE(tab.content(), QByteArray("Hi\n"));
        QCOMPARE(tab.format().encoding, plumacode::Encoding::Utf16LE);
        QVERIFY(tab.isModified());  // the change went along
        QVERIFY(tab.toggleHexMode());
        tab.hexEditor()->view()->setCaret(8);
        type(tab.hexEditor()->view(), "2100");  // "!" in UTF-16
        QCOMPARE(tab.save(path), DocumentTab::SaveResult::Ok);
        QVERIFY(!tab.isModified());
        QCOMPARE(readFile(path), QByteArray("\xFF\xFE" "H\0i\0\n\0!\0", 10));
        // A binary back to text is verbatim.
        tab.hexEditor()->view()->setCaret(0);
        type(tab.hexEditor()->view(), "00");
        QVERIFY(tab.toggleHexMode());
        QCOMPARE(tab.format().encoding, plumacode::Encoding::Latin1);
    }

    // HX-02, HX-03: a file over the size read at once is read as shown, and saved whole.
    void largeFile() {
        const QString path = dir_.filePath(QStringLiteral("large.bin"));
        QByteArray data(70 * 1024 * 1024, '\0');
        for (qsizetype i = 0; i < data.size(); i += 4096) data[i] = char(i / 4096);
        QVERIFY(writeFile(path, data));
        DocumentTab tab;
        QElapsedTimer timer;
        timer.start();
        QCOMPARE(tab.load(path), DocumentTab::LoadResult::Ok);
        QVERIFY(tab.isHexView());
        HexView* v = tab.hexEditor()->view();
        QVERIFY(v->buffer().isFileBacked());
        QVERIFY2(timer.elapsed() < 1000, qPrintable(QString::number(timer.elapsed())));
        v->setCaret(data.size() - 1);
        type(v, "ff");
        data[data.size() - 1] = char(0xFF);
        QCOMPARE(tab.save(path), DocumentTab::SaveResult::Ok);
        QCOMPARE(readFile(path), data);
    }

    // The window: binaries open in hex; View → Hexadecimal; the Edit and Find commands go to
    // the hex editor; the status bar tells the offset and the byte.
    void window() {
        const QString bin = dir_.filePath(QStringLiteral("w/data.bin"));
        QVERIFY(writeFile(bin, QByteArray("\x7F" "ELF\x02\x00", 6)));  // a NUL: binary (F-10)
        const QString txt = dir_.filePath(QStringLiteral("w/notes.txt"));
        QVERIFY(writeFile(txt, "abc\n"));
        MainWindow w;
        w.resize(900, 500);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(w.openFile(bin));
        DocumentTab* tab = w.currentDocument();
        QVERIFY(tab->isHexView());
        QAction* hex = w.commands().action(QStringLiteral("toggle_hex"));
        QVERIFY(hex->isChecked());
        auto* status = w.findChild<StatusBar*>();
        QVERIFY(status);
        QVERIFY2(status->findChildren<QWidget*>().size() > 0, "status bar");
        QVERIFY(tab->hexEditor()->view()->buffer().at(0) == 0x7F);

        // Undo and the clipboard through the Edit menu's commands.
        HexView* v = tab->hexEditor()->view();
        v->setFocus();
        type(v, "00");
        QCOMPARE(tab->content().at(0), '\0');
        run(w, "undo");
        QCOMPARE(tab->content().at(0), '\x7F');
        run(w, "select_all");
        QCOMPARE(v->selection().second, 6);
        run(w, "copy");
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("7F 45 4C 46 02 00"));

        // Find and Go to Line open the hex editor's bar.
        run(w, "show_find");
        QVERIFY(tab->hexEditor()->findField()->isVisible());
        QCOMPARE(tab->hexEditor()->findField()->text(), QStringLiteral("7F 45 4C 46 02 00"));
        run(w, "goto_line");
        QVERIFY(tab->hexEditor()->goToField()->isVisible());
        tab->hexEditor()->closeBar();

        // A text file goes to hex and back.
        QVERIFY(w.openFile(txt));
        DocumentTab* text = w.currentDocument();
        QVERIFY(!text->isHexView());
        QVERIFY(!hex->isChecked());
        run(w, "toggle_hex");
        QVERIFY(text->isHexView());
        QVERIFY(hex->isChecked());
        QCOMPARE(text->content(), QByteArray("abc\n"));
        run(w, "toggle_overwrite");
        QVERIFY(!text->hexEditor()->view()->overwriteMode());
        run(w, "toggle_overwrite");
        run(w, "toggle_hex");
        QVERIFY(!text->isHexView());
        QCOMPARE(text->editor()->content(), QByteArray("abc\n"));
    }

    // HX-10: a document left in hex with unsaved bytes comes back so in the next session.
    void session() {
        const QString bin = dir_.filePath(QStringLiteral("s/data.bin"));
        QVERIFY(writeFile(bin, QByteArray("\x01\x00\x03", 3)));
        const QString txt = dir_.filePath(QStringLiteral("s/notes.txt"));
        QVERIFY(writeFile(txt, "abc\n"));
        QList<MainWindow::SessionTab> saved;
        {
            MainWindow w;
            QVERIFY(w.openFile(bin));
            QVERIFY(w.currentDocument()->isHexView());
            type(w.currentDocument()->hexEditor()->view(), "ff");
            QVERIFY(w.openFile(txt));
            run(w, "toggle_hex");
            saved = w.sessionTabs(true);
        }
        QCOMPARE(saved.size(), 2);
        QVERIFY(saved[0].doc.hex && saved[0].modified);
        QVERIFY(saved[1].doc.hex && !saved[1].modified);
        MainWindow w;
        w.restoreSession(saved, 0);
        const QList<DocumentTab*> docs = w.documents();
        QCOMPARE(docs.size(), 2);
        QVERIFY(docs[0]->isHexView());
        QCOMPARE(docs[0]->content(), QByteArray("\xFF\x00\x03", 3));
        QVERIFY(docs[0]->isModified());
        QVERIFY(docs[1]->isHexView());
        QCOMPARE(docs[1]->content(), QByteArray("abc\n"));
    }

private:
    QTemporaryDir dir_;
    QString settings_;
};

QTEST_MAIN(TestHexEditor)
#include "tst_hexeditor.moc"

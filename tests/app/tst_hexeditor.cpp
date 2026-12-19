// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// HX-01..HX-10: the hex editor: the view's keys and columns, overwrite and insert, the
// clipboard, find and go to an offset, text and hex back and forth, saving, the window's
// commands and status bar, and the session.
// HX-11, HX-13..HX-15: the data inspector, checksums, the operations on bytes, copy as code.
// HX-18, HX-19: grouping, decimal offsets and the text column's encoding; find with wildcards
// or numbers, find all, replace. HX-12: two files compared byte by byte. HX-17: bookmarks.
// HX-20: the entropy map, statistics and strings. HX-22: what a screen reader hears. HX-16: the
// structure tab.

#include <QAccessible>
#include <QAction>
#include <QApplication>
#include <QBuffer>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDialog>
#include <QClipboard>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QSpinBox>
#include <QWheelEvent>
#include <QLineEdit>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QTemporaryDir>
#include <QTest>
#include <QTabWidget>
#include <QTimer>
#include <QTreeWidget>

#include "app/SessionStore.h"
#include "app/SettingsStore.h"
#include "core/ByteBuffer.h"
#include "core/HexRecords.h"
#include "editor/EditorView.h"
#include "ui/DocumentTab.h"
#include "ui/HexDisassembly.h"
#include "ui/HexEditor.h"
#include "ui/HexInspector.h"
#include "ui/HexMinimap.h"
#include "ui/HexPicture.h"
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

// A character QTest has no key for (é, €): a key press with that text.
void typeChar(QWidget* w, const QString& text) {
    QKeyEvent press(QEvent::KeyPress, Qt::Key_unknown, Qt::NoModifier, text);
    QApplication::sendEvent(w, &press);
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

    // SS-03: a trackpad scrolls the hex view by pixels; the scroll bar, the keys or a wheel's
    // notches go back to whole rows; off, it goes by rows.
    void smoothScroll() {
        HexView v;
        v.resize(700, 300);
        v.setBuffer(ByteBuffer(QByteArray(64 * 1024, 'x')));
        v.show();
        QVERIFY(QTest::qWaitForWindowExposed(&v));
        auto trackpad = [&v](int dy) {
            const QPointF at(v.viewport()->width() / 2.0, 20);
            QWheelEvent event(at, v.mapToGlobal(at.toPoint()), QPoint(0, dy), QPoint(0, dy * 3), Qt::NoButton, Qt::NoModifier,
                              Qt::ScrollUpdate, false);
            QApplication::sendEvent(v.viewport(), &event);
        };
        QScrollBar* bar = v.verticalScrollBar();
        trackpad(-5);  // down 5 px
        QCOMPARE(bar->value(), 0);
        QCOMPARE(v.scrollOffset(), 5.0);
        for (int i = 0; i < 20; ++i) trackpad(-5);  // 105 px: some rows, and a part of one
        QVERIFY(bar->value() > 0);
        QVERIFY(v.scrollOffset() >= 0);
        const int row = bar->value();
        // Up past the top: stops there.
        for (int i = 0; i < 100; ++i) trackpad(10);
        QCOMPARE(bar->value(), 0);
        QCOMPARE(v.scrollOffset(), 0.0);
        // The scroll bar: whole rows.
        trackpad(-7);
        QVERIFY(v.scrollOffset() > 0);
        bar->setValue(row);
        QCOMPARE(v.scrollOffset(), 0.0);
        // Off: by rows only.
        v.setSmoothScrolling(false);
        trackpad(-7);
        QCOMPARE(v.scrollOffset(), 0.0);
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
        e.setFindMode(int(HexEditor::FindMode::Hex));
        e.findField()->setText(QStringLiteral("7F 45 4C 46"));
        QVERIFY(e.findNext());
        QCOMPARE(e.view()->selection(), std::make_pair(qint64(10), qint64(14)));
        e.setFindMode(int(HexEditor::FindMode::Text));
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
        e.setFindMode(int(HexEditor::FindMode::Hex));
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

    // HX-18: bytes grouped in the hex column, offsets in decimal, the text column's encoding
    // for what is typed, copied and pasted.
    void display() {
        HexView v;
        v.resize(900, 300);
        v.setBytesPerRow(16);
        v.setBuffer(ByteBuffer(QByteArray("Hello, world! \xC3\xA9 and more bytes after them", 39)));
        auto gap = [&](int a) { return v.byteRect(a + 1, HexView::Pane::Hex).left() - v.byteRect(a, HexView::Pane::Hex).right(); };
        const int narrow = gap(0);  // a space between bytes
        QVERIFY(gap(7) > narrow);   // and one more every eight
        v.setDisplay({4, false, plumacode::hextools::TextEncoding::Ascii});
        QVERIFY(gap(0) < narrow);  // digits together within a group
        QCOMPARE(gap(3), narrow);
        QVERIFY(gap(7) > narrow);
        v.setDisplay({8, false, plumacode::hextools::TextEncoding::Ascii});
        QCOMPARE(gap(7), narrow);
        QVERIFY(gap(6) < narrow);
        // The text column moves left as the hex one narrows, and clicks still hit their byte.
        QVERIFY(v.byteRect(0, HexView::Pane::Text).left() < HexView().byteRect(0, HexView::Pane::Text).left() + 1000);
        for (const int b : {0, 5, 13}) {
            const QRect r = v.byteRect(b, HexView::Pane::Hex);
            QTest::mouseClick(v.viewport(), Qt::LeftButton, {}, r.center());
            QCOMPARE(v.caret(), b);
        }

        QCOMPARE(v.offsetText(4096), QStringLiteral("00001000"));
        v.setDisplay({1, true, plumacode::hextools::TextEncoding::Ascii});
        QCOMPARE(v.offsetText(4096), QStringLiteral("00004096"));

        // Typing in the text column: EBCDIC bytes; a character it lacks does nothing.
        v.setDisplay({1, false, plumacode::hextools::TextEncoding::Ebcdic});
        v.setCaret(0);
        v.setPane(HexView::Pane::Text);
        type(&v, "Hi");
        QCOMPARE(v.buffer().read(0, 2), QByteArray::fromHex("C889"));
        typeChar(&v, QStringLiteral("€"));
        QCOMPARE(v.caret(), 2);
        v.select(0, 2);
        v.copy();
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("Hi"));
        // Latin-1: é is one byte; UTF-8: two.
        v.setDisplay({1, false, plumacode::hextools::TextEncoding::Latin1});
        v.setCaret(0);
        typeChar(&v, QStringLiteral("é"));
        QCOMPARE(v.buffer().read(0, 2), QByteArray::fromHex("E989"));
        v.setDisplay({1, false, plumacode::hextools::TextEncoding::Utf8});
        v.setCaret(0);
        typeChar(&v, QStringLiteral("é"));
        QCOMPARE(v.buffer().read(0, 2), QByteArray("\xC3\xA9"));
        v.select(14, 16);
        v.copy();
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("é"));
        QApplication::clipboard()->setText(QStringLiteral("ñ"));
        v.setCaret(0);
        v.paste();
        QCOMPARE(v.buffer().read(0, 2), QByteArray("\xC3\xB1"));
        v.grab();  // paints every encoding's cells without trouble
    }

    // HX-19: find with wildcards or as a number, find all with a list, replace one and all.
    void searchAndReplace() {
        HexEditor e;
        e.resize(1000, 500);
        e.show();
        QVERIFY(QTest::qWaitForWindowExposed(&e));
        HexView* v = e.view();
        v->setBuffer(ByteBuffer(QByteArray::fromHex("4D5A9000 E8030000 4D5B9100 4D5A9F00 E8030000")));
        e.openFind();
        e.setFindMode(int(HexEditor::FindMode::Hex));
        e.findField()->setText(QStringLiteral("4D ?? 9?"));
        QVERIFY(e.findNext());
        QCOMPARE(v->selection(), std::make_pair(qint64(0), qint64(3)));
        QVERIFY(e.findNext());
        QCOMPARE(v->selection().first, 8);
        QVERIFY(e.findNext());
        QCOMPARE(v->selection().first, 12);
        QVERIFY(e.findNext(false));
        QCOMPARE(v->selection().first, 8);
        e.findField()->setText(QStringLiteral("4D ?"));
        QVERIFY(!e.findNext());
        QVERIFY(e.message()->text().contains(QLatin1String("??")));

        // A number: 1000 as uint32 is E8 03 00 00 in little endian.
        e.setFindMode(int(plumacode::hextools::Value::UInt32));
        QVERIFY(e.bigEndianBox()->isVisibleTo(&e));
        e.findField()->setText(QStringLiteral("1000"));
        v->setCaret(0);
        QVERIFY(e.findNext());
        QCOMPARE(v->selection(), std::make_pair(qint64(4), qint64(8)));
        e.bigEndianBox()->setChecked(true);
        QVERIFY(!e.findNext());
        e.bigEndianBox()->setChecked(false);
        e.findField()->setText(QStringLiteral("-1"));
        QVERIFY(!e.findNext());
        QCOMPARE(e.message()->text(), QStringLiteral("Not a uint32 value."));

        // Find all: listed; choosing one selects it.
        e.setFindMode(int(HexEditor::FindMode::Hex));
        e.findField()->setText(QStringLiteral("4D ?? 9?"));
        QCOMPARE(e.findAll(), 3);
        QTreeWidget* list = e.results();
        QVERIFY(list->isVisible());
        QCOMPARE(list->topLevelItemCount(), 3);
        QCOMPARE(list->topLevelItem(2)->text(0), QStringLiteral("0x0000000C"));
        QCOMPARE(list->topLevelItem(2)->text(1), QStringLiteral("4D 5A 9F"));
        QCOMPARE(e.message()->text(), QStringLiteral("Matches: 3."));
        list->setCurrentItem(list->topLevelItem(1));
        QCOMPARE(v->selection(), std::make_pair(qint64(8), qint64(11)));

        // Replace: the selected match, then on to the next.
        e.openReplace();
        QVERIFY(e.replaceField()->isVisible());
        QCOMPARE(e.findField()->text(), QStringLiteral("4D 5B 91"));  // the selection, as in Find
        e.findField()->setText(QStringLiteral("4D ?? 9?"));
        e.replaceField()->setText(QStringLiteral("00 00 00"));
        v->select(8, 11);
        QVERIFY(e.replaceNext());
        QCOMPARE(v->buffer().read(8, 3), QByteArray(3, '\0'));
        QCOMPARE(v->selection().first, 12);
        // Not a match selected: it only finds.
        v->setCaret(1);
        QVERIFY(!e.replaceNext());
        QCOMPARE(v->selection().first, 12);
        v->undo();
        QCOMPARE(v->buffer().read(8, 3), QByteArray::fromHex("4D5B91"));

        // Replace all: one step; an empty replacement removes them.
        e.replaceField()->setText(QStringLiteral("AA"));
        QCOMPARE(e.replaceAll(), 3);
        QCOMPARE(v->buffer().bytes(), QByteArray::fromHex("AA00 E8030000 AA00 AA00 E8030000"));
        QCOMPARE(e.message()->text(), QStringLiteral("Replaced: 3."));
        v->undo();
        QCOMPARE(v->buffer().bytes(), QByteArray::fromHex("4D5A9000 E8030000 4D5B9100 4D5A9F00 E8030000"));
        QVERIFY(!v->buffer().isModified());
        e.replaceField()->clear();
        QCOMPARE(e.replaceAll(), 3);
        QCOMPARE(v->buffer().size(), 20 - 9);
        v->undo();
        // Text, in the text column's encoding, and as typed in the replace field (Enter).
        v->setBuffer(ByteBuffer(QByteArray("one Two three two")));
        e.setFindMode(int(HexEditor::FindMode::Text));
        e.findField()->setText(QStringLiteral("two"));
        e.replaceField()->setText(QStringLiteral("2"));
        v->setCaret(0);
        QVERIFY(e.findNext());
        QTest::keyClick(e.replaceField(), Qt::Key_Return);
        QCOMPARE(v->buffer().bytes(), QByteArray("one 2 three two"));
        QCOMPARE(v->selection().first, 12);
        QTest::keyClick(e.replaceField(), Qt::Key_Escape);
        QVERIFY(!e.isBarOpen());
        QVERIFY(!e.results()->isVisible());
    }

    // HX-12: two views compared: differences found both ways, by runs; they scroll together.
    void compare() {
        HexView a;
        HexView b;
        for (HexView* v : {&a, &b}) {
            v->resize(700, 200);
            v->setBytesPerRow(16);
        }
        QByteArray left(4000, 'x');
        QByteArray right = left;
        right[10] = 'y';
        right[11] = 'y';
        right[3000] = 'z';
        right.append("tail");  // only the right has these
        a.setBuffer(ByteBuffer(left));
        b.setBuffer(ByteBuffer(right));
        QVERIFY(!a.goToDifference(true));  // not compared yet
        a.setPartner(&b);
        QCOMPARE(b.partner(), &a);
        QCOMPARE(a.differenceCount(), 3 + 4);
        QCOMPARE(a.difference(0, true), std::optional<qint64>(10));
        QCOMPARE(a.difference(12, true), std::optional<qint64>(3000));
        QCOMPARE(a.difference(3001, true), std::optional<qint64>(4000));
        QCOMPARE(a.difference(3000, false), std::optional<qint64>(11));
        QCOMPARE(b.difference(4004, false), std::optional<qint64>(4003));

        QVERIFY(a.goToDifference(true));
        QCOMPARE(a.selection(), std::make_pair(qint64(10), qint64(12)));
        QVERIFY(a.goToDifference(true));
        QCOMPARE(a.selection(), std::make_pair(qint64(3000), qint64(3001)));
        QVERIFY(b.goToDifference(true));  // b from its caret (0)
        QCOMPARE(b.selection(), std::make_pair(qint64(10), qint64(12)));
        b.setCaret(3500);
        QVERIFY(b.goToDifference(true));
        QCOMPARE(b.selection(), std::make_pair(qint64(4000), qint64(4004)));
        QVERIFY(!b.goToDifference(true));
        QVERIFY(b.goToDifference(false));
        QCOMPARE(b.selection(), std::make_pair(qint64(3000), qint64(3001)));
        QVERIFY(b.goToDifference(false));
        QCOMPARE(b.selection(), std::make_pair(qint64(10), qint64(12)));
        QVERIFY(!b.goToDifference(false));
        // From inside a run: the next one, not the rest of it.
        a.setCaret(10);
        QVERIFY(a.goToDifference(true));
        QCOMPARE(a.selection().first, 3000);

        // Scrolling together, both ways; an edit repaints the other.
        a.verticalScrollBar()->setValue(100);
        QCOMPARE(b.verticalScrollBar()->value(), 100);
        b.verticalScrollBar()->setValue(20);
        QCOMPARE(a.verticalScrollBar()->value(), 20);
        b.setCaret(3000);
        type(&b, "78");
        QCOMPARE(a.differenceCount(), 2 + 4);
        a.grab();
        b.grab();

        a.setPartner(nullptr);
        QVERIFY(!b.partner());
        const int kept = b.verticalScrollBar()->value();
        a.verticalScrollBar()->setValue(kept == 50 ? 60 : 50);
        QCOMPARE(b.verticalScrollBar()->value(), kept);
        {
            HexView c;
            c.setBuffer(ByteBuffer(left));
            c.setPartner(&a);
        }
        QVERIFY(!a.partner());  // the other is gone
        a.grab();
    }

    // HX-12 in the window: Compare With… a binary file opens it in hex beside the document (in
    // hex too), and Next Change goes from difference to difference.
    void compareWindow() {
        const QString one = dir_.filePath(QStringLiteral("c/one.bin"));
        const QString two = dir_.filePath(QStringLiteral("c/two.bin"));
        QVERIFY(writeFile(one, QByteArray::fromHex("00010203040506070809")));
        QVERIFY(writeFile(two, QByteArray::fromHex("000102FF040506EEEE09")));
        const QString txt = dir_.filePath(QStringLiteral("c/notes.txt"));
        QVERIFY(writeFile(txt, "0123456789"));
        MainWindow w;
        w.resize(1200, 500);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(w.openFile(txt));
        DocumentTab* text = w.currentDocument();
        QVERIFY(w.compareWith(two));  // a text file and a binary one: both in hex
        DocumentTab* right = w.currentDocument();
        QVERIFY(right != text);
        QVERIFY(text->isHexView() && right->isHexView());
        QCOMPARE(text->hexEditor()->view()->partner(), right->hexEditor()->view());
        // A text document compared with another: still as text.
        w.closeTab(right);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(!text->hexEditor()->view()->partner());

        QVERIFY(w.openFile(one));
        DocumentTab* left = w.currentDocument();
        QVERIFY(w.compareWith(two));
        right = w.currentDocument();
        HexView* v = right->hexEditor()->view();
        QCOMPARE(v->partner(), left->hexEditor()->view());
        run(w, "next_change");
        QCOMPARE(v->selection(), std::make_pair(qint64(3), qint64(4)));
        run(w, "next_change");
        QCOMPARE(v->selection(), std::make_pair(qint64(7), qint64(9)));
        run(w, "prev_change");
        QCOMPARE(v->selection(), std::make_pair(qint64(3), qint64(4)));
        // Back to text: the comparison ends.
        run(w, "toggle_hex");
        QVERIFY(!right->isHexView());
        QVERIFY(!left->hexEditor()->view()->partner());
    }

    // HX-17: bookmarks: added from the bar (the selection, or the byte at the caret), listed in
    // order, gone to, renamed and removed in the list.
    void bookmarks() {
        HexEditor e;
        e.resize(1100, 400);
        e.show();
        QVERIFY(QTest::qWaitForWindowExposed(&e));
        HexView* v = e.view();
        v->setBuffer(ByteBuffer(QByteArray(512, 'x')));
        v->select(0x40, 0x48);
        e.openBookmarkBar();
        QVERIFY(e.bookmarkNoteField()->isVisible());
        e.bookmarkNoteField()->setText(QStringLiteral("header"));
        e.bookmarkColourBox()->setCurrentIndex(2);
        QTest::keyClick(e.bookmarkNoteField(), Qt::Key_Return);
        QVERIFY(!e.isBarOpen());
        v->setCaret(0x10);
        QVERIFY(e.addBookmark(QString(), 0));
        QCOMPARE(v->bookmarks().size(), 2);
        QCOMPARE(v->bookmarks()[0], (plumacode::hextools::Bookmark{0x10, 1, 0, QString()}));
        QCOMPARE(v->bookmarks()[1], (plumacode::hextools::Bookmark{0x40, 8, 2, QStringLiteral("header")}));
        QTreeWidget* list = e.bookmarkList();
        QCOMPARE(list->topLevelItemCount(), 2);
        QCOMPARE(list->topLevelItem(1)->text(0), QStringLiteral("0x00000040"));
        QCOMPARE(list->topLevelItem(1)->text(1), QStringLiteral("8"));
        QCOMPARE(list->topLevelItem(1)->text(2), QStringLiteral("header"));
        v->setCaret(v->buffer().size());
        QVERIFY(!e.addBookmark(QString(), 0));  // after the last byte: nothing to mark

        v->setCaret(0);
        QVERIFY(v->goToBookmark(true));
        QCOMPARE(v->selection(), std::make_pair(qint64(0x10), qint64(0x11)));
        QVERIFY(v->goToBookmark(true));
        QCOMPARE(v->selection(), std::make_pair(qint64(0x40), qint64(0x48)));
        QVERIFY(!v->goToBookmark(true));
        QVERIFY(v->goToBookmark(false));
        QCOMPARE(v->selection().first, 0x10);
        QVERIFY(!v->goToBookmark(false));

        // In the list: the note edited there, Enter goes, Delete removes.
        list->topLevelItem(1)->setText(2, QStringLiteral("the header"));
        QCOMPARE(v->bookmarks()[1].note, QStringLiteral("the header"));
        list->setFocus();
        list->setCurrentItem(list->topLevelItem(1), 0);
        emit list->itemActivated(list->topLevelItem(1), 0);
        QCOMPARE(v->selection(), std::make_pair(qint64(0x40), qint64(0x48)));
        list->setFocus();
        list->setCurrentItem(list->topLevelItem(0), 0);
        QTest::keyClick(list, Qt::Key_Delete);
        QCOMPARE(v->bookmarks().size(), 1);
        QCOMPARE(v->bookmarks()[0].start, 0x40);
        QVERIFY(e.sidePanel()->tabText(1).contains(QLatin1String("1")));
        v->grab();
    }

    // HX-20: the entropy map follows the bytes; statistics of the selection or all; the strings
    // listed, and choosing one selects it.
    void analysis() {
        HexEditor e;
        e.resize(1100, 500);
        e.show();
        QVERIFY(QTest::qWaitForWindowExposed(&e));
        HexView* v = e.view();
        QByteArray bytes(64 * 1024, '\0');
        bytes.replace(100, 13, "Hello, world!");
        for (int i = 32 * 1024; i < bytes.size(); ++i) bytes[i] = char((i * 2654435761u) >> 13);  // noise
        v->setBuffer(ByteBuffer(bytes));
        HexMinimap* map = e.minimap();
        QVERIFY(map->isVisible());
        map->refresh();
        const auto& entropies = map->entropies();
        QCOMPARE(int(entropies.size()), map->height());
        QVERIFY(entropies.front() < 1.0);
        QVERIFY(entropies.back() > 6.0);
        QVERIFY(HexMinimap::colour(0) != HexMinimap::colour(8));
        // A click near the bottom scrolls there.
        QTest::mouseClick(map, Qt::LeftButton, {}, QPoint(5, map->height() - 2));
        QVERIFY(v->verticalScrollBar()->value() > v->verticalScrollBar()->maximum() / 2);
        map->grab();
        e.setMinimapVisible(false);
        QVERIFY(!map->isVisible());

        v->select(0, 4);
        e.showStatistics();
        QDialog* d = e.statisticsDialog();
        QVERIFY(d && d->isVisible());
        QVERIFY(d->findChild<QLabel*>(QStringLiteral("hexEntropy"))->text().startsWith(QStringLiteral("Entropy: %1 bits").arg(QLocale().toString(0.0, 'f', 3))));
        QVERIFY(d->findChild<QWidget*>(QStringLiteral("hexHistogram")));
        d->grab();
        v->setCaret(0);
        e.showStatistics();
        QVERIFY(e.statisticsDialog()->findChild<QLabel*>(QStringLiteral("hexEntropy"))->text().contains(QLatin1String("bits per byte")));
        e.statisticsDialog()->close();

        e.showStrings();
        QVERIFY(e.stringList()->isVisible());
        QTreeWidget* list = e.stringList();
        QVERIFY(list->topLevelItemCount() >= 1);
        QCOMPARE(list->topLevelItem(0)->text(0), QStringLiteral("0x00000064"));
        QCOMPARE(list->topLevelItem(0)->text(1), QStringLiteral("Hello, world!"));
        list->setCurrentItem(list->topLevelItem(0));
        QCOMPARE(v->selection(), std::make_pair(qint64(100), qint64(113)));
        // In the selection only, and longer ones only.
        e.stringMinimum()->setValue(20);
        v->setCaret(0);
        QCOMPARE(e.extractStrings(), 0);
    }

    // HX-22: the caret's offset, byte and character, or the selection, as a screen reader says
    // them; announced once the caret stops, with the focus.
    void screenReader() {
        HexView v;
        v.resize(700, 200);
        v.setBuffer(ByteBuffer(QByteArray("Az \x01", 4)));
        QCOMPARE(v.describeCaret(), QStringLiteral("Offset 0x0: 41, A"));
        v.setCaret(2);
        QCOMPARE(v.describeCaret(), QStringLiteral("Offset 0x2: 20, space"));
        v.setCaret(3);
        QCOMPARE(v.describeCaret(), QStringLiteral("Offset 0x3: 01, not a character"));
        v.setCaret(4);
        QCOMPARE(v.describeCaret(), QStringLiteral("End of the bytes, offset 0x4"));
        v.select(1, 3);
        QCOMPARE(v.describeCaret(), QStringLiteral("Selection from offset 0x1 to 0x2, length 2"));
        v.setDisplay({1, true, plumacode::hextools::TextEncoding::Ascii});
        QCOMPARE(v.describeCaret(), QStringLiteral("Selection from offset 1 to 2, length 2"));

        v.show();
        QVERIFY(QTest::qWaitForWindowExposed(&v));
        v.activateWindow();
        if (!QTest::qWaitForWindowActive(&v, 1000)) QSKIP("the window cannot become active on this desktop");
        v.setFocus();
        QVERIFY(v.hasFocus());
        static QStringList heard;
        heard.clear();
        QAccessible::installUpdateHandler([](QAccessibleEvent* event) {
            if (event->type() == QAccessible::Announcement)
                heard << static_cast<QAccessibleAnnouncementEvent*>(event)->message();
        });
        QAccessible::setActive(true);
        v.setCaret(0);
        QTest::keyClick(&v, Qt::Key_Right);
        QTest::keyClick(&v, Qt::Key_Right);
        QTRY_COMPARE(heard.size(), 1);  // once, where it stopped
        QCOMPARE(heard.first(), QStringLiteral("Offset 2: 20, space"));
        QAccessible::installUpdateHandler(nullptr);
        QAccessible::setActive(false);
    }

    // HX-16: a PNG's structure, read when it opens (its parts tinted), in the tree; choosing a
    // part selects its bytes; read again after an edit; another format, or none.
    void structure() {
        QImage image(4, 3, QImage::Format_ARGB32);
        image.fill(Qt::red);
        QByteArray png;
        QBuffer out(&png);
        QVERIFY(out.open(QIODevice::WriteOnly));
        QVERIFY(image.save(&out, "PNG"));
        HexEditor e;
        e.resize(1200, 500);
        e.show();
        QVERIFY(QTest::qWaitForWindowExposed(&e));
        HexView* v = e.view();
        v->setBuffer(ByteBuffer(png));
        QCOMPARE(e.sidePanel()->tabText(3), QStringLiteral("Structure (PNG)"));
        QTRY_VERIFY(!v->regions().isEmpty());  // read at once, for the colours
        QCOMPARE(v->regions().first().start, 0);
        QCOMPARE(v->regions().first().length, 8);  // the signature

        e.showStructure();
        QTreeWidget* tree = e.structureTree();
        QVERIFY(tree->isVisible());
        QVERIFY(tree->topLevelItemCount() >= 4);  // signature, IHDR, IDAT…, IEND
        QTreeWidgetItem* ihdr = tree->topLevelItem(1);
        QCOMPARE(ihdr->text(0), QStringLiteral("Chunk IHDR"));
        QCOMPARE(ihdr->text(2), QStringLiteral("0x00000008"));
        tree->expandItem(ihdr);
        QTreeWidgetItem* data = nullptr;
        for (int i = 0; i < ihdr->childCount(); ++i)
            if (ihdr->child(i)->text(0) == QLatin1String("Data")) data = ihdr->child(i);
        QVERIFY(data);
        tree->expandItem(data);
        QCOMPARE(data->child(0)->text(0), QStringLiteral("Width"));
        QCOMPARE(data->child(0)->text(1), QStringLiteral("4"));
        tree->setCurrentItem(data->child(1));  // Height
        QCOMPARE(v->selection(), std::make_pair(qint64(20), qint64(24)));
        QCOMPARE(tree->topLevelItem(tree->topLevelItemCount() - 1)->text(0), QStringLiteral("Chunk IEND"));
        tree->grab();

        // A changed byte: its chunk's CRC no longer matches, after a pause.
        v->setCaret(16);
        type(v, "ff");
        QTRY_VERIFY(e.structureTree()->topLevelItemCount() > 0 &&
                    e.structureTree()->topLevelItem(1)->foreground(0).color() == QColor(0xE0, 0x40, 0x40));

        // Without colours; read as another format.
        e.structureColours()->setChecked(false);
        QVERIFY(v->regions().isEmpty());
        e.structureColours()->setChecked(true);
        QVERIFY(!v->regions().isEmpty());
        e.structureFormat()->setCurrentIndex(e.structureFormat()->findData(int(plumacode::templates::Format::Elf)));
        QCOMPARE(tree->topLevelItemCount(), 0);
        QVERIFY(v->regions().isEmpty());
        e.structureFormat()->setCurrentIndex(0);
        QVERIFY(tree->topLevelItemCount() >= 4);
        // Bytes of no known format.
        v->setBuffer(ByteBuffer(QByteArray("just text")));
        QCOMPARE(e.sidePanel()->tabText(3), QStringLiteral("Structure"));
        QCOMPARE(e.readStructure(), 0);
    }

    // HX-11: the inspector shows the bytes at the caret, in either order, and writes a value
    // typed over one, as one undo step, keeping the caret.
    void inspector() {
        using plumacode::hextools::Value;
        HexEditor e;
        e.resize(1000, 400);
        HexView* v = e.view();
        v->setBuffer(ByteBuffer(QByteArray::fromHex("0100000000000000FF")));
        HexInspector* i = e.inspector();
        QCOMPARE(i->valueText(Value::UInt8), QStringLiteral("1"));
        QCOMPARE(i->valueText(Value::UInt32), QStringLiteral("1"));
        QCOMPARE(i->valueText(Value::Binary), QStringLiteral("00000001"));
        i->setBigEndian(true);
        QCOMPARE(i->valueText(Value::UInt32), QStringLiteral("16777216"));
        QCOMPARE(i->valueText(Value::UInt16), QStringLiteral("256"));
        i->setBigEndian(false);
        v->setCaret(8);
        QCOMPARE(i->valueText(Value::Int8), QStringLiteral("-1"));
        QCOMPARE(i->valueText(Value::UInt16), QString());  // a single byte left

        v->setCaret(0);
        QVERIFY(i->setValue(Value::Int32, QStringLiteral("-2")));
        QCOMPARE(v->buffer().bytes(), QByteArray::fromHex("FEFFFFFF00000000FF"));
        QCOMPARE(v->caret(), 0);
        QCOMPARE(i->valueText(Value::Int32), QStringLiteral("-2"));
        QVERIFY(v->buffer().isModified());
        // Through the table, as typed there.
        QTreeWidget* t = i->table();
        QTreeWidgetItem* row = nullptr;
        for (int r = 0; r < t->topLevelItemCount(); ++r)
            if (t->topLevelItem(r)->text(0) == QLatin1String("uint16")) row = t->topLevelItem(r);
        QVERIFY(row && (row->flags() & Qt::ItemIsEditable));
        row->setText(1, QStringLiteral("0x4D5A"));
        QCOMPARE(v->buffer().read(0, 2), QByteArray::fromHex("5A4D"));
        // A UTF-8 character takes its own bytes, replacing the one there.
        QVERIFY(i->setValue(Value::Utf8, QStringLiteral("€")));
        QCOMPARE(v->buffer().read(0, 4), QByteArray::fromHex("E282AC4D"));
        // Not a value: nothing changes, and it says so.
        QVERIFY(!i->setValue(Value::UInt8, QStringLiteral("300")));
        QVERIFY(!i->message()->isHidden());
        QCOMPARE(v->buffer().read(0, 1), QByteArray::fromHex("E2"));
        v->undo();
        QCOMPARE(v->buffer().read(0, 3), QByteArray::fromHex("5A4DFF"));
        v->undo();
        v->undo();
        QCOMPARE(v->buffer().bytes(), QByteArray::fromHex("0100000000000000FF"));
        QVERIFY(!v->buffer().isModified());
        // Read-only (loading): not editable.
        v->setReadOnly(true);
        i->refresh();
        QVERIFY(!(row->flags() & Qt::ItemIsEditable));
        e.setInspectorVisible(false);
        QVERIFY(!e.isInspectorVisible());
    }

    // HX-14: fill, insert, the operations, reverse and swap: one undo step each, the result
    // selected; without a selection they say what is missing.
    void bytesTools() {
        using plumacode::hextools::Operation;
        HexEditor e;
        e.resize(1000, 400);
        e.show();
        QVERIFY(QTest::qWaitForWindowExposed(&e));
        HexView* v = e.view();
        v->setBuffer(ByteBuffer(QByteArray::fromHex("00112233445566778899")));
        QVERIFY(!e.fillSelection(QByteArray::fromHex("AA")));
        QCOMPARE(e.message()->text(), QStringLiteral("Select the bytes first."));
        v->select(2, 7);
        QVERIFY(e.fillSelection(QByteArray::fromHex("AB CD")));
        QCOMPARE(v->buffer().bytes(), QByteArray::fromHex("0011ABCDABCDAB778899"));
        QCOMPARE(v->selection(), std::make_pair(qint64(2), qint64(7)));
        v->undo();
        QCOMPARE(v->buffer().bytes(), QByteArray::fromHex("00112233445566778899"));

        v->select(0, 4);
        QVERIFY(e.applyOperation(Operation::Xor, QByteArray::fromHex("FF")));
        QCOMPARE(v->buffer().read(0, 5), QByteArray::fromHex("FFEEDDCC44"));
        QVERIFY(e.applyOperation(Operation::Xor, QByteArray::fromHex("FF")));  // the result stays selected
        QCOMPARE(v->buffer().read(0, 5), QByteArray::fromHex("0011223344"));
        QVERIFY(e.applyOperation(Operation::Add, QByteArray::fromHex("01")));
        QCOMPARE(v->buffer().read(0, 4), QByteArray::fromHex("01122334"));
        v->undo();
        v->undo();
        v->undo();
        QVERIFY(!v->buffer().isModified());

        v->select(0, 4);
        QVERIFY(e.reverseSelection());
        QCOMPARE(v->buffer().read(0, 4), QByteArray::fromHex("33221100"));
        v->undo();
        v->select(0, 4);
        QVERIFY(e.swapSelection(2));
        QCOMPARE(v->buffer().read(0, 4), QByteArray::fromHex("11003322"));
        v->undo();
        v->select(0, 3);
        QVERIFY(!e.swapSelection(2));
        QCOMPARE(e.message()->text(), QStringLiteral("The selection is not a whole number of 16-bit values."));

        // Insert: at the caret (or the selection's start), even when writing over.
        v->setCaret(1);
        QVERIFY(e.insertBytes(3, QByteArray::fromHex("EE")));
        QCOMPARE(v->buffer().read(0, 6), QByteArray::fromHex("00EEEEEE1122"));
        QCOMPARE(v->buffer().size(), 13);
        v->undo();
        QCOMPARE(v->buffer().size(), 10);

        // Through the bar: Enter applies, and it closes.
        v->select(8, 10);
        e.openBytesBar(HexEditor::BytesTool::Fill);
        QVERIFY(e.bytesPatternField()->isVisible());
        QVERIFY(!e.bytesCountField()->isVisible());
        e.bytesPatternField()->setText(QStringLiteral("4"));  // half a byte
        QTest::keyClick(e.bytesPatternField(), Qt::Key_Return);
        QVERIFY(e.isBarOpen());
        QVERIFY(e.message()->text().contains(QLatin1String("pairs of hex digits")));
        e.bytesPatternField()->setText(QStringLiteral("42"));
        QTest::keyClick(e.bytesPatternField(), Qt::Key_Return);
        QVERIFY(!e.isBarOpen());
        QCOMPARE(v->buffer().read(8, 2), QByteArray("BB"));
        v->setCaret(0);
        e.openBytesBar(HexEditor::BytesTool::Insert);
        QVERIFY(e.bytesCountField()->isVisible());
        QCOMPARE(e.bytesPatternField()->text(), QStringLiteral("42"));
        e.bytesPatternField()->setText(QStringLiteral("00"));
        e.bytesCountField()->setText(QStringLiteral("0x2"));
        QVERIFY(e.applyBytesBar());
        QCOMPARE(v->buffer().read(0, 3), QByteArray::fromHex("000000"));
        QCOMPARE(v->buffer().size(), 12);
        e.openBytesBar(HexEditor::BytesTool::Insert);
        e.bytesCountField()->setText(QStringLiteral("-2"));
        QVERIFY(!e.applyBytesBar());
        QTest::keyClick(e.bytesCountField(), Qt::Key_Escape);
        QVERIFY(!e.isBarOpen());
    }

    // HX-13, HX-15: checksums of the selection or of all, and the selection as code.
    void checksumsAndCopyAs() {
        using plumacode::hextools::CodeFormat;
        HexEditor e;
        e.resize(1000, 400);
        HexView* v = e.view();
        const QByteArray bytes("The quick brown fox jumps over the lazy dog");
        v->setBuffer(ByteBuffer(bytes));
        QVERIFY(!e.copyAs(CodeFormat::C));
        v->select(0, 3);
        QVERIFY(e.copyAs(CodeFormat::C));
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("unsigned char data[3] = {\n    0x54, 0x68, 0x65\n};"));
        QVERIFY(e.copyAs(CodeFormat::Base64));
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("VGhl"));

        e.showChecksums();
        QDialog* d = e.checksumsDialog();
        QVERIFY(d && d->isVisible());
        auto* table = d->findChild<QTreeWidget*>(QStringLiteral("hexChecksumsTable"));
        QVERIFY(table);
        QCOMPARE(table->topLevelItemCount(), 5);
        QCOMPARE(table->topLevelItem(1)->text(0), QStringLiteral("MD5"));
        QCOMPARE(table->topLevelItem(1)->text(1), QString::fromLatin1(QCryptographicHash::hash("The", QCryptographicHash::Md5).toHex()));
        // Nothing selected: the whole document.
        v->setCaret(0);
        e.showChecksums();
        QVERIFY(e.checksumsDialog() != d || !d);
        table = e.checksumsDialog()->findChild<QTreeWidget*>(QStringLiteral("hexChecksumsTable"));
        QCOMPARE(table->topLevelItem(0)->text(1), QStringLiteral("414fa339"));
        QCOMPARE(table->topLevelItem(3)->text(1), QStringLiteral("d7a8fbb307d7809469ca9abcb0082e4f8d5651e46d3cdb762d02d0bf37c9e592"));
        e.checksumsDialog()->close();
    }

    // HX-11..HX-15 in the window: the Bytes menu only for a document in hex; the inspector
    // shown or hidden in all documents, as the setting says until changed in the window, and
    // then kept in the session.
    void windowTools() {
        const QString bin = dir_.filePath(QStringLiteral("t/data.bin"));
        QVERIFY(writeFile(bin, QByteArray::fromHex("0102030400")));
        const QString txt = dir_.filePath(QStringLiteral("t/notes.txt"));
        QVERIFY(writeFile(txt, "abc\n"));
        MainWindow w;
        w.resize(1000, 500);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QAction* fill = w.commands().action(QStringLiteral("hex_fill"));
        QAction* inspector = w.commands().action(QStringLiteral("toggle_hex_inspector"));
        QVERIFY(fill && inspector);
        QVERIFY(inspector->isChecked());
        QVERIFY(w.openFile(txt));
        QVERIFY(!fill->isEnabled());
        QVERIFY(w.openFile(bin));
        QVERIFY(fill->isEnabled());
        HexEditor* h = w.currentDocument()->hexEditor();
        QVERIFY(h->isInspectorVisible());
        run(w, "select_all");
        run(w, "hex_swap_32");  // 5 bytes are not 32-bit values
        QCOMPARE(w.currentDocument()->content(), QByteArray::fromHex("0102030400"));
        QVERIFY(h->message()->isVisible());
        h->view()->select(0, 4);
        run(w, "hex_swap_32");
        QCOMPARE(w.currentDocument()->content(), QByteArray::fromHex("0403020100"));
        run(w, "hex_operation");
        QVERIFY(h->bytesPatternField()->isVisible());
        QCOMPARE(h->bytesToolBox()->currentText(), QStringLiteral("XOR with"));
        h->closeBar();
        run(w, "hex_copy_as_hex");
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("04030201"));

        run(w, "toggle_hex_inspector");
        QVERIFY(!inspector->isChecked());
        QVERIFY(!h->isInspectorVisible());
        QCOMPARE(w.workspace().hexInspector, std::optional<bool>(false));
        // To text and back: the palette does not offer the Bytes menu for text.
        run(w, "toggle_hex");
        QVERIFY(!fill->isEnabled());
        run(w, "toggle_hex");
        QVERIFY(fill->isEnabled());
        QVERIFY(!w.currentDocument()->hexEditor()->isInspectorVisible());

        MainWindow w2;
        w2.restoreWorkspace(w.workspace());
        QVERIFY(!w2.commands().action(QStringLiteral("toggle_hex_inspector"))->isChecked());
        QVERIFY(w2.openFile(bin));
        QVERIFY(!w2.currentDocument()->hexEditor()->isInspectorVisible());

        // HX-18: grouping, offsets and encoding, for the window's documents, kept likewise.
        QAction* group4 = w.commands().action(QStringLiteral("hex_group_4"));
        QVERIFY(w.commands().action(QStringLiteral("hex_group_1"))->isChecked());
        run(w, "hex_group_4");
        QVERIFY(group4->isChecked() && !w.commands().action(QStringLiteral("hex_group_1"))->isChecked());
        run(w, "hex_decimal_offsets");
        run(w, "hex_encoding_ebcdic");
        QVERIFY(w.commands().action(QStringLiteral("hex_encoding_ebcdic"))->isChecked());
        const auto display = w.currentDocument()->hexEditor()->view()->display();
        QCOMPARE(display.group, 4);
        QVERIFY(display.decimalOffsets);
        QCOMPARE(display.encoding, plumacode::hextools::TextEncoding::Ebcdic);
        QVERIFY(!display.binary && !display.byteClasses);
        run(w, "hex_binary");
        run(w, "hex_byte_colours");
        QVERIFY(w.commands().action(QStringLiteral("hex_binary"))->isChecked());
        QVERIFY(w.currentDocument()->hexEditor()->view()->display().binary);
        QVERIFY(w.currentDocument()->hexEditor()->view()->display().byteClasses);
        run(w, "hex_binary");
        run(w, "hex_byte_colours");
        QCOMPARE(w.workspace().hexDisplay, std::optional(display));
        MainWindow w4;
        w4.restoreWorkspace(w.workspace());
        QVERIFY(w4.commands().action(QStringLiteral("hex_group_4"))->isChecked());
        QVERIFY(w4.openFile(bin));
        QCOMPARE(w4.currentDocument()->hexEditor()->view()->display(), display);

        // The settings, when the window has not chosen.
        QVERIFY(writeFile(settings_, R"({"hexInspector": false, "hexGroupSize": 2, "hexOffsets": "decimal", "hexTextEncoding": "utf8"})"));
        MainWindow w3;
        QVERIFY(!w3.commands().action(QStringLiteral("toggle_hex_inspector"))->isChecked());
        QVERIFY(w3.openFile(bin));
        QVERIFY(!w3.currentDocument()->hexEditor()->isInspectorVisible());
        QCOMPARE(w3.currentDocument()->hexEditor()->view()->display(),
                 (plumacode::hextools::Display{2, true, plumacode::hextools::TextEncoding::Utf8}));
        QVERIFY(w3.commands().action(QStringLiteral("hex_encoding_utf8"))->isChecked());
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

    // HX-26: a base address for the offsets and Go to; following pointers, back and forward.
    void addressesAndPointers() {
        HexEditor e;
        e.resize(1000, 400);
        e.show();
        QVERIFY(QTest::qWaitForWindowExposed(&e));
        HexView* v = e.view();
        QByteArray bytes(64, '\0');
        bytes.replace(0, 4, QByteArray::fromHex("10000008"));   // 0x08000010, little endian
        bytes.replace(4, 4, QByteArray::fromHex("08000020"));   // 0x08000020, big endian
        bytes.replace(8, 2, QByteArray::fromHex("3000"));       // 0x0030
        bytes.replace(16, 4, QByteArray::fromHex("FFFFFFFF"));  // nowhere
        v->setBuffer(ByteBuffer(bytes));
        QCOMPARE(v->offsetText(16), QStringLiteral("00000010"));

        v->setCaret(8);
        QVERIFY(e.followPointer(2));  // 0x0030
        QCOMPARE(v->caret(), 0x30);
        QVERIFY(v->back());
        QCOMPARE(v->caret(), 8);
        QVERIFY(v->forward());
        QCOMPARE(v->caret(), 0x30);
        QVERIFY(!v->forward());

        v->setBaseAddress(0x08000000);
        QCOMPARE(v->offsetText(16), QStringLiteral("08000010"));
        QCOMPARE(HexEditor::parseOffset(QStringLiteral("0x08000010"), 0, 0x08000000), 16);
        QCOMPARE(HexEditor::parseOffset(QStringLiteral("0x10"), 0, 0x08000000), std::nullopt);
        QCOMPARE(HexEditor::parseOffset(QStringLiteral("+4"), 8, 0x08000000), 12);
        v->setCaret(0);
        QVERIFY(e.followPointer(4));
        QCOMPARE(v->caret(), 16);
        QVERIFY(!e.followPointer(4));  // FFFFFFFF
        QVERIFY(e.message()->text().contains(QStringLiteral("FFFFFFFF")));
        QCOMPARE(v->caret(), 16);
        v->setCaret(4);
        e.inspector()->setBigEndian(true);
        QVERIFY(e.followPointer(4));
        QCOMPARE(v->caret(), 32);
        v->setCaret(62);
        QVERIFY(!e.followPointer(4));  // not 4 bytes left

        // Go to takes addresses; the same bar sets the base.
        e.openGoTo();
        e.goToField()->setText(QStringLiteral("0x08000004"));
        QTest::keyClick(e.goToField(), Qt::Key_Return);
        QCOMPARE(v->caret(), 4);
        QVERIFY(v->back());
        QCOMPARE(v->caret(), 62);
        e.openBaseAddress();
        QCOMPARE(e.goToField()->text(), QStringLiteral("0x8000000"));
        e.goToField()->setText(QStringLiteral("0"));
        QTest::keyClick(e.goToField(), Qt::Key_Return);
        QCOMPARE(v->baseAddress(), quint64(0));
        e.openBaseAddress();
        e.goToField()->setText(QStringLiteral("1000h"));
        QTest::keyClick(e.goToField(), Qt::Key_Return);
        QCOMPARE(v->baseAddress(), quint64(0x1000));
        QVERIFY(v->describeCaret().contains(QStringLiteral("0x103E")));
    }

    // HX-37: the bytes in binary, edited a bit at a time. HX-35: coloured by kind. HX-36: the
    // bytes typed are tinted until saved.
    void bitsAndColours() {
        HexView v;
        v.resize(900, 300);
        v.setBytesPerRow(8);
        v.setBuffer(ByteBuffer(QByteArray::fromHex("00FF41200A")));
        const int hexWidth = v.byteRect(0, HexView::Pane::Hex).width();
        plumacode::hextools::Display d;
        d.binary = true;
        v.setDisplay(d);
        QCOMPARE(v.byteRect(0, HexView::Pane::Hex).width(), hexWidth * 4);
        QVERIFY(v.byteRect(1, HexView::Pane::Hex).left() > v.byteRect(0, HexView::Pane::Hex).right());
        v.setCaret(0);
        type(&v, "1");
        QCOMPARE(uchar(v.buffer().at(0)), uchar(0x80));
        type(&v, "01");
        QCOMPARE(uchar(v.buffer().at(0)), uchar(0xA0));
        type(&v, "2");  // not a bit
        QCOMPARE(uchar(v.buffer().at(0)), uchar(0xA0));
        QCOMPARE(v.caret(), 0);
        type(&v, "00001");
        QCOMPARE(uchar(v.buffer().at(0)), uchar(0xA1));
        QCOMPARE(v.caret(), 1);  // the eighth bit goes on to the next byte
        type(&v, "0");
        QCOMPARE(uchar(v.buffer().at(1)), uchar(0x7F));
        v.undo();
        QCOMPARE(v.buffer().bytes(), QByteArray::fromHex("00FF41200A"));
        // Clicks hit their byte in binary too.
        for (const int b : {0, 3, 4}) {
            QTest::mouseClick(v.viewport(), Qt::LeftButton, {}, v.byteRect(b, HexView::Pane::Hex).center());
            QCOMPARE(v.caret(), b);
        }
        d.byteClasses = true;
        v.setDisplay(d);
        v.grab();
        d.binary = false;
        v.setDisplay(d);
        QCOMPARE(v.byteRect(0, HexView::Pane::Hex).width(), hexWidth);

        // HX-36.
        v.setCaret(0);
        type(&v, "12");
        QVERIFY(v.buffer().isEdited(0));
        QVERIFY(!v.buffer().isEdited(1));
        v.buffer().markSaved();
        QVERIFY(!v.buffer().isEdited(0));
        type(&v, "34");
        QVERIFY(!v.buffer().isEdited(0));
        QVERIFY(v.buffer().isEdited(1));
        v.grab();
    }

    // HX-28: the selection (or the file) decompressed or decoded, in a new document.
    void convert() {
        const QByteArray text("hello hello hello PlumaCode");
        const QByteArray zlib = QByteArray::fromHex("789ccb48cdc9c957c8402203724a73139df35352018dac0a17");
        HexEditor e;
        HexView* v = e.view();
        v->setBuffer(ByteBuffer(QByteArray("ab") + zlib));
        QCOMPARE(e.convert(std::nullopt, true), std::nullopt);  // "ab" first: not compressed
        QVERIFY(e.message()->text().contains(QStringLiteral("zlib")));
        v->select(2, 2 + zlib.size());
        plumacode::codecs::Codec used{};
        QCOMPARE(e.convert(std::nullopt, true, &used), std::optional(text));
        QCOMPARE(used, plumacode::codecs::Codec::Zlib);
        QCOMPARE(e.convert(plumacode::codecs::Codec::Base64, false), std::optional(zlib.toBase64()));

        const QString bin = dir_.filePath(QStringLiteral("c/packed.bin"));
        QVERIFY(writeFile(bin, zlib));
        MainWindow w;
        QVERIFY(w.openFile(bin));
        DocumentTab* packed = w.currentDocument();
        if (!packed->isHexView()) run(w, "toggle_hex");  // no zero byte: opened as text
        run(w, "hex_decode_auto");  // nothing selected: the whole file
        DocumentTab* unpacked = w.currentDocument();
        QVERIFY(unpacked != packed);
        QVERIFY(unpacked->isHexView() && unpacked->isUntitled() && unpacked->isModified());
        QCOMPARE(unpacked->hexEditor()->view()->buffer().bytes(), text);
        QVERIFY(unpacked->fileName().contains(QStringLiteral("zlib")));
        run(w, "hex_encode_gzip");
        QCOMPARE(plumacode::codecs::decode(plumacode::codecs::Codec::Gzip, w.currentDocument()->hexEditor()->view()->buffer().bytes()).bytes,
                 text);
        run(w, "hex_decode_xz");  // not xz: no document, a message
        QCOMPARE(w.currentDocument()->hexEditor()->view()->buffer().bytes().left(2), QByteArray::fromHex("1F8B"));
    }

    // HX-29: XOR keys, single-byte or from known text, lined up with the file's start.
    void xorKeys() {
        const QByteArray plain("..The quick brown fox jumps over the lazy dog, and PlumaCode shows the bytes.");
        const QByteArray secret("K3y!");
        QByteArray data = plain;
        for (qsizetype i = 0; i < data.size(); ++i) data[i] = char(data[i] ^ secret[i % secret.size()]);
        HexEditor e;
        e.resize(900, 400);
        HexView* v = e.view();
        v->setBuffer(ByteBuffer(data));
        v->select(3, data.size());  // the key still lines up with the file's start
        const auto keys = e.findXorKeys("quick brown", 8);
        QVERIFY(!keys.empty());
        QCOMPARE(keys[0].key, secret);
        QCOMPARE(keys[0].offset, 6);
        QVERIFY(e.applyXorKey(secret));
        QCOMPARE(v->buffer().bytes().mid(3), plain.mid(3));
        v->undo();
        QCOMPARE(v->buffer().bytes(), data);
        v->setCaret(0);
        QVERIFY(e.applyXorKey(secret));  // nothing selected: the whole file
        QCOMPARE(v->buffer().bytes(), plain);
        v->undo();

        QByteArray single = plain;
        for (char& c : single) c = char(c ^ 0x21);
        v->setBuffer(ByteBuffer(single));
        QCOMPARE(e.findXorKeys({}).front().key, QByteArray("\x21"));

        // The window: known text, Find, the list, XOR.
        e.showXorKeys();
        QDialog* dialog = e.xorDialog();
        QVERIFY(dialog);
        auto* list = dialog->findChild<QTreeWidget*>(QStringLiteral("hexXorList"));
        QPushButton* find = nullptr;
        QPushButton* apply = nullptr;
        for (QPushButton* b : dialog->findChildren<QPushButton*>()) {
            if (b->text() == QStringLiteral("&Find")) find = b;
            if (b->text() == QStringLiteral("&XOR with the Key")) apply = b;
        }
        QVERIFY(list && find && apply);
        find->click();
        QVERIFY(list->topLevelItemCount() > 0);
        QCOMPARE(list->topLevelItem(0)->text(0), QStringLiteral("21"));
        QVERIFY(list->topLevelItem(0)->text(3).startsWith(QStringLiteral("..The quick")));
        apply->click();
        QCOMPARE(v->buffer().bytes(), plain);
        dialog->close();
    }

    // HX-33: inserting a file, saving the selection, patches made and applied.
    void filesAndPatches() {
        const QString part = dir_.filePath(QStringLiteral("p/part.bin"));
        QVERIFY(writeFile(part, "PART"));
        const QByteArray original = QByteArray::fromHex("00112233445566778899");
        HexEditor e;
        HexView* v = e.view();
        v->setBuffer(ByteBuffer(original));
        const QString ips = dir_.filePath(QStringLiteral("p/changes.ips"));
        QVERIFY(!e.exportPatch(ips, plumacode::patches::Format::Ips));
        QVERIFY(e.message()->text().contains(QStringLiteral("Nothing")));
        v->setCaret(2);
        QVERIFY(e.insertFile(part));
        QCOMPARE(v->buffer().bytes(), QByteArray::fromHex("0011") + "PART" + QByteArray::fromHex("2233445566778899"));
        v->select(0, 2);
        QVERIFY(e.insertFile(part));  // in place of the selection
        QCOMPARE(v->buffer().bytes().left(8), QByteArray("PARTPART"));
        v->undo();
        v->select(2, 6);
        const QString saved = dir_.filePath(QStringLiteral("p/selection.bin"));
        QVERIFY(e.saveSelection(saved));
        QCOMPARE(readFile(saved), QByteArray("PART"));
        QVERIFY(!e.insertFile(dir_.filePath(QStringLiteral("p/missing.bin"))));

        const QString bps = dir_.filePath(QStringLiteral("p/changes.bps"));
        QVERIFY(e.exportPatch(ips, plumacode::patches::Format::Ips));
        QVERIFY(e.exportPatch(bps, plumacode::patches::Format::Bps));
        const QByteArray modified = v->buffer().bytes();
        for (const QString& patch : {ips, bps}) {
            HexEditor other;
            other.view()->setBuffer(ByteBuffer(original));
            QVERIFY(other.applyPatch(patch));
            QCOMPARE(other.view()->buffer().bytes(), modified);
            other.view()->undo();  // one step
            QCOMPARE(other.view()->buffer().bytes(), original);
        }
        HexEditor wrong;
        wrong.view()->setBuffer(ByteBuffer(QByteArray("other bytes")));
        QVERIFY(!wrong.applyPatch(bps));
        QVERIFY(wrong.message()->text().contains(QStringLiteral("CRC")));
        QCOMPARE(wrong.view()->buffer().bytes(), QByteArray("other bytes"));
    }

    // HX-32: an Intel HEX file opened as its bytes at its base address, and exported again.
    void firmware() {
        QByteArray image(300, '\0');
        for (int i = 0; i < image.size(); ++i) image[i] = char(i * 7);
        const QString path = dir_.filePath(QStringLiteral("f/app.hex"));
        QVERIFY(writeFile(path, plumacode::records::write(plumacode::records::Format::IntelHex, image, 0x08000000, 0x08000101).text));
        MainWindow w;
        DocumentTab* tab = w.openRecords(path);
        QVERIFY(tab);
        QCOMPARE(w.currentDocument(), tab);
        QVERIFY(tab->isHexView());
        QVERIFY(tab->fileName().contains(QStringLiteral("app.hex")));
        HexEditor* h = tab->hexEditor();
        QCOMPARE(h->view()->buffer().bytes(), image);
        QCOMPARE(h->view()->baseAddress(), quint64(0x08000000));
        QCOMPARE(h->recordsPath(), QFileInfo(path).absoluteFilePath());
        QVERIFY(w.commands().action(QStringLiteral("hex_export_srec"))->isEnabled());
        // Edited, then written back as S-records: the same addresses and start.
        h->view()->replaceRange(0, 1, "Z");
        const QString srec = dir_.filePath(QStringLiteral("f/app.srec"));
        QVERIFY(h->exportRecords(srec, plumacode::records::Format::SRecord));
        const plumacode::records::ReadResult back = plumacode::records::read(readFile(srec));
        QVERIFY(back.ok());
        QCOMPARE(back.image.base, quint64(0x08000000));
        QCOMPARE(back.image.start, std::optional<quint64>(0x08000101));
        QCOMPARE(back.image.bytes, QByteArray("Z") + image.mid(1));
        // Not firmware: no document.
        const QString text = dir_.filePath(QStringLiteral("f/notes.txt"));
        QVERIFY(writeFile(text, "hello\n"));
        const int before = int(w.documents().size());
        QTimer::singleShot(0, [] {
            if (QWidget* box = QApplication::activeModalWidget()) box->close();
        });
        QVERIFY(!w.openRecords(text));
        QCOMPARE(int(w.documents().size()), before);
    }

    // HX-34: a character table for the text column, kept by the session; relative search.
    void characterTables() {
        const QString tbl = dir_.filePath(QStringLiteral("t/game.tbl"));
        QVERIFY(writeFile(tbl, "80=A\n81=B\n82=C\n90= \nA0=the\n*FE\n"));
        QByteArray data = QByteArray::fromHex("A0908081828090FE00");
        HexEditor e;
        e.resize(900, 300);
        HexView* v = e.view();
        v->setBuffer(ByteBuffer(data));
        QVERIFY(!e.loadCharTable(dir_.filePath(QStringLiteral("t/missing.tbl"))));
        QVERIFY(e.loadCharTable(tbl));
        QVERIFY(v->charTable());
        QCOMPARE(v->charTablePath(), tbl);
        QCOMPARE(v->decodeText(data.left(7)), QStringLiteral("the ABCA "));
        QVERIFY(v->describeCaret().contains(QStringLiteral("t")));
        // Typing and finding text in the table's bytes.
        v->setPane(HexView::Pane::Text);
        v->setCaret(2);
        type(v, "C");
        QCOMPARE(uchar(v->buffer().at(2)), uchar(0x82));
        v->undo();
        e.openFind();
        e.setFindMode(int(HexEditor::FindMode::Text));
        e.findField()->setText(QStringLiteral("BC"));
        QVERIFY(e.findNext());
        QCOMPARE(v->selection(), std::make_pair(qint64(3), qint64(5)));
        v->copy();
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("BC"));
        v->grab();
        v->setCharTable(nullptr);
        QVERIFY(!v->charTable());
        e.closeBar();

        // Relative search finds "ABCA" without a table, and its table reads it.
        const auto found = e.relativeSearch(QStringLiteral("ABCA"));
        QVERIFY(found);
        QCOMPARE(found->size(), size_t(1));
        QCOMPARE(found->front().offset, 2);
        QVERIFY(e.useRelativeTable(QStringLiteral("ABCA"), found->front().shift));
        QCOMPARE(v->decodeText(data.mid(2, 4)), QStringLiteral("ABCA"));
        v->setCharTable(nullptr);
        e.showRelativeSearch();
        QDialog* dialog = e.relativeDialog();
        QVERIFY(dialog);
        auto* text = dialog->findChild<QLineEdit*>(QStringLiteral("hexRelativeText"));
        auto* list = dialog->findChild<QTreeWidget*>(QStringLiteral("hexRelativeList"));
        text->setText(QStringLiteral("ABC"));
        QTest::keyClick(text, Qt::Key_Return);
        QCOMPARE(list->topLevelItemCount(), 1);
        QVERIFY(list->topLevelItem(0)->text(2).startsWith(QStringLiteral("ABCA")));
        emit list->itemActivated(list->topLevelItem(0), 0);
        QCOMPARE(v->selection(), std::make_pair(qint64(2), qint64(5)));
        dialog->close();

        // Through the session.
        const QString bin = dir_.filePath(QStringLiteral("t/rom.bin"));
        QVERIFY(writeFile(bin, data));
        QList<MainWindow::SessionTab> saved;
        {
            MainWindow w;
            QVERIFY(w.openFile(bin));
            QVERIFY(w.currentDocument()->hexEditor()->loadCharTable(tbl));
            saved = w.sessionTabs(true);
        }
        QCOMPARE(saved[0].charTable, tbl);
        MainWindow w;
        w.restoreSession(saved, 0);
        QCOMPARE(w.currentDocument()->hexEditor()->view()->charTablePath(), tbl);
        run(w, "hex_no_char_table");
        QVERIFY(!w.currentDocument()->hexEditor()->view()->charTable());
    }

    // HX-31: the bytes as an image in the side panel; a click goes to the byte.
    void picture() {
        HexEditor e;
        e.resize(1100, 500);
        e.show();
        QVERIFY(QTest::qWaitForWindowExposed(&e));
        HexView* v = e.view();
        QByteArray bytes;
        for (int i = 0; i < 64; ++i) bytes.append(char(i * 4));
        bytes.append(QByteArray::fromHex("FF0000" "00FF00" "0000FF"));
        v->setBuffer(ByteBuffer(bytes));
        e.showPicture();
        HexPicture* p = e.picture();
        QVERIFY(p->isVisible());
        p->setImageWidth(8);
        QCOMPARE(p->image().size(), QSize(8, (int(bytes.size()) + 7) / 8));
        QCOMPARE(p->image().pixel(1, 0), qRgb(4, 4, 4));
        QCOMPARE(p->image().pixel(0, 1), qRgb(32, 32, 32));
        QCOMPARE(p->offsetAt(3, 2), 19);
        QCOMPARE(p->offsetAt(100, 0), -1);
        // A click (×2 zoom) puts the caret there.
        p->setZoom(2);
        QTest::mouseClick(p->canvas(), Qt::LeftButton, {}, QPoint(3 * 2 + 1, 2 * 2 + 1));
        QCOMPARE(v->caret(), 19);
        // RGB from the three colours; the start at the selection.
        p->setMode(HexPicture::Mode::Rgb);
        p->setImageWidth(3);
        v->select(64, 73);
        e.showPicture();
        QCOMPARE(p->start(), 64);
        QCOMPARE(p->image().size(), QSize(3, 1));
        QCOMPARE(p->image().pixel(0, 0), qRgb(255, 0, 0));
        QCOMPARE(p->image().pixel(2, 0), qRgb(0, 0, 255));
        QCOMPARE(p->offsetAt(1, 0), 67);
        p->setMode(HexPicture::Mode::Bits);
        p->setStart(64);
        QCOMPARE(p->image().pixel(0, 0), qRgb(255, 255, 255));  // FF
        QCOMPARE(p->image().pixel(0, 3), qRgb(0, 0, 0));        // the 9th bit: 00
        // It follows edits.
        p->setMode(HexPicture::Mode::Grey);
        p->setStart(0);
        p->setImageWidth(8);
        v->replaceRange(0, 1, QByteArray(1, char(200)), false);
        p->refresh();
        QCOMPARE(p->image().pixel(0, 0), qRgb(200, 200, 200));
        p->grab();
    }

    // HX-25: aligned, bytes inserted do not make the rest differ; runs one by one; scrolling
    // through the alignment; edits align again.
    void alignedCompare() {
        HexView a;
        HexView b;
        for (HexView* v : {&a, &b}) {
            v->resize(700, 200);
            v->setBytesPerRow(16);
        }
        QByteArray left;
        for (int i = 0; i < 20000; ++i) left.append(char((i * 7919) % 251));
        QByteArray right = left;
        right.insert(100, QByteArray(32, 'I'));  // inserted
        right.remove(5000 + 32, 16);              // deleted
        right[9000] = char(right[9000] ^ 0xFF);   // changed
        a.setBuffer(ByteBuffer(left));
        b.setBuffer(ByteBuffer(right));
        a.setPartner(&b);
        QVERIFY(a.alignWithPartner());
        QVERIFY(a.alignment() && b.alignment());
        const HexView::DiffSummary d = a.diffSummary();
        QCOMPARE(d.changed, 1);
        QCOMPARE(d.deleted, 16);
        QCOMPARE(d.inserted, 32);
        QCOMPARE(b.diffSummary().inserted, 16);  // from the right's side, the other way
        QCOMPARE(a.differenceCount(), 1 + 16 + 32);
        QCOMPARE(a.mapToPartner(200), 232);
        QCOMPARE(b.mapToPartner(232), 200);
        QCOMPARE(a.mapToPartner(8000), 8000 + 32 - 16);

        // Next Change: the insertion (a bar at 100 here, the bytes there), the deletion, the change.
        a.setCaret(0);
        QVERIFY(a.goToDifference(true));
        QCOMPARE(a.caret(), 100);
        QVERIFY(!a.hasSelection());
        QCOMPARE(b.selection(), std::make_pair(qint64(100), qint64(132)));
        QVERIFY(a.goToDifference(true));
        QCOMPARE(a.selection(), std::make_pair(qint64(5000), qint64(5016)));
        QCOMPARE(b.caret(), 5032);
        QVERIFY(a.goToDifference(true));
        QCOMPARE(a.selection().first, 9000 - 32 + 16);
        QVERIFY(!a.goToDifference(true));
        QVERIFY(a.goToDifference(false));
        QCOMPARE(a.selection(), std::make_pair(qint64(5000), qint64(5016)));
        QVERIFY(b.goToDifference(false));  // from the other side too
        QCOMPARE(b.selection(), std::make_pair(qint64(100), qint64(132)));

        // Scrolling the right to its row of 8000 shows the left's row of the same bytes.
        b.verticalScrollBar()->setValue(int((8000 + 16) / 16));
        QCOMPARE(a.verticalScrollBar()->value(), 8000 / 16);
        a.grab();
        b.grab();

        // An edit aligns again after a pause.
        b.replaceRange(0, 0, "NEW", false);
        QTRY_COMPARE(a.diffSummary().inserted, 35);
        // Too large to align: offset by offset.
        HexView::setAlignLimit(1000);
        QVERIFY(!a.alignWithPartner());
        QVERIFY(!a.alignment() && !b.alignment());
        HexView::setAlignLimit(qint64(64) << 20);
        a.setPartner(nullptr);
        QVERIFY(!b.alignment());
    }

    // HX-24: the Disassembly tab: an executable from its entry point, an architecture chosen,
    // instructions selecting their bytes, Go to Target.
    void disassembly() {
        HexEditor e;
        e.resize(1100, 500);
        e.show();
        QVERIFY(QTest::qWaitForWindowExposed(&e));
        HexView* v = e.view();
        QFile self(QCoreApplication::applicationFilePath());
        QVERIFY(self.open(QIODevice::ReadOnly));
        v->setBuffer(ByteBuffer(self.readAll()));
        e.showDisassembly();  // the caret at 0: from the entry point
        HexDisassembly* d = e.disassembly();
        QVERIFY(d->isVisible());
        QVERIFY(d->executable() && d->executable()->entryOffset);
        QVERIFY(!d->instructions().empty());
        QCOMPARE(d->instructions().front().offset, *d->executable()->entryOffset);
        QCOMPARE(d->list()->topLevelItemCount(), int(d->instructions().size()));
        d->list()->setCurrentItem(d->list()->topLevelItem(1));
        QCOMPARE(v->selection().first, d->instructions()[1].offset);

        // Plain bytes: no architecture until one is chosen; x86-64 with a call 5 bytes on.
        v->setBuffer(ByteBuffer(QByteArray::fromHex("90E80500000090909090909090C3")));
        e.showDisassembly();
        QVERIFY(d->instructions().empty());
        QVERIFY(d->message()->text().contains(QStringLiteral("architecture")));
        d->setArch(plumacode::disasm::Arch::X86_64);
        QCOMPARE(d->instructions().size(), size_t(10));
        QCOMPARE(d->list()->topLevelItem(1)->text(2), QStringLiteral("call 0xb"));
        d->list()->setCurrentItem(d->list()->topLevelItem(1));
        QVERIFY(d->goToTarget());
        QCOMPARE(v->caret(), 11);
        QCOMPARE(d->instructions().front().offset, 11);
        QVERIFY(v->back());  // Go Back returns to the call
        QVERIFY(v->caret() >= 1 && v->caret() <= 6);
        // With a base address, the addresses follow it.
        v->setBaseAddress(0x400000);
        d->disassembleFrom(0);
        QCOMPARE(d->list()->topLevelItem(1)->text(2), QStringLiteral("call 0x40000b"));
        d->list()->setCurrentItem(d->list()->topLevelItem(1));
        QVERIFY(d->goToTarget());
        QCOMPARE(v->caret(), 11);
    }

    // HX-27: YARA rules over the file or the selection, their window, bookmarks of the matches.
    void yaraRules() {
        HexEditor e;
        e.resize(1000, 400);
        HexView* v = e.view();
        QByteArray data(200, '\0');
        data.replace(0, 2, "MZ");
        data.replace(50, 5, "EVIL!");
        data.replace(150, 5, "evil?");
        v->setBuffer(ByteBuffer(data));
        const QString rules = QStringLiteral("rule Bad : test { strings: $e = \"evil\" nocase condition: uint16(0) == 0x5A4D and #e == 2 }\n"
                                             "rule Other { condition: filesize > 1MB }");
        auto results = e.runYara(rules);
        QVERIFY(results);
        QCOMPARE(results->size(), size_t(2));
        QVERIFY((*results)[0].matched);
        QVERIFY(!(*results)[1].matched);
        QCOMPARE((*results)[0].matches.size(), size_t(2));
        QCOMPARE((*results)[0].matches[1].offset, 150);
        QCOMPARE(e.bookmarkYara(*results), 2);
        QCOMPARE(v->bookmarks().size(), 2);
        QCOMPARE(v->bookmarks()[0].note, QStringLiteral("Bad: $e"));
        // The selection: offsets still in the file; "MZ" is not in it.
        v->select(100, 200);
        results = e.runYara(rules);
        QVERIFY(!(*results)[0].matched);
        QCOMPARE((*results)[0].matches.size(), size_t(1));
        QCOMPARE((*results)[0].matches[0].offset, 150);
        // Errors say the line.
        QVERIFY(!e.runYara(QStringLiteral("rule a {\n condition: $x\n}")));
        QVERIFY(e.message()->text().contains(QStringLiteral("Line 2")));

        // The window.
        v->setCaret(0);
        e.showYara();
        QDialog* dialog = e.yaraDialog();
        QVERIFY(dialog);
        auto* editor = dialog->findChild<QPlainTextEdit*>(QStringLiteral("hexYaraRules"));
        auto* list = dialog->findChild<QTreeWidget*>(QStringLiteral("hexYaraResults"));
        QVERIFY(editor->toPlainText().contains(QStringLiteral("rule a")));  // the last ones run
        editor->setPlainText(rules);
        QPushButton* scan = nullptr;
        for (QPushButton* b : dialog->findChildren<QPushButton*>())
            if (b->text() == QStringLiteral("&Scan")) scan = b;
        QVERIFY(scan);
        scan->click();
        QCOMPARE(list->topLevelItemCount(), 2);
        QCOMPARE(list->topLevelItem(0)->childCount(), 2);
        emit list->itemActivated(list->topLevelItem(0)->child(0), 0);
        QCOMPARE(v->selection(), std::make_pair(qint64(50), qint64(54)));
        dialog->close();
    }

    // HX-23: templates of one's own in the Structure tab: from the window's folders (chosen by
    // their magic), or any file; errors with the line; and the window's folders.
    void userTemplates() {
        const QString folder = dir_.filePath(QStringLiteral("tpl/templates"));
        QVERIFY(writeFile(folder + QStringLiteral("/demo.hexstruct"),
                          "#pragma name \"Demo format\"\n#pragma magic 44 45 4D 4F\n"
                          "struct H { char magic[4]; u16 count; u8 items[count]; }\nH header;\n"));
        QVERIFY(writeFile(folder + QStringLiteral("/broken.hexstruct"), "struct H {\n  u8 a;\n  nonsense b;\n}\nH h;\n"));
        QWidget window;
        window.setProperty(HexEditor::kTemplateFoldersProperty, QStringList{folder});
        auto* e = new HexEditor(&window);
        window.resize(1000, 400);
        HexView* v = e->view();
        v->setBuffer(ByteBuffer(QByteArray("DEMO\x03\x00" "abc", 9)));
        QCOMPARE(e->templateFolders(), QStringList{folder});
        e->showStructure();
        QTreeWidget* tree = e->structureTree();
        QCOMPARE(tree->topLevelItemCount(), 1);
        QCOMPARE(tree->topLevelItem(0)->text(0), QStringLiteral("header"));
        tree->topLevelItem(0)->setExpanded(true);  // its parts are made when expanded
        QCOMPARE(tree->topLevelItem(0)->childCount(), 3);
        QVERIFY(e->structureFormat()->findText(QStringLiteral("Demo format")) >= 0);
        QVERIFY(e->structureFormat()->findText(QStringLiteral("broken")) >= 0);
        // A broken one says where.
        e->structureFormat()->setCurrentIndex(e->structureFormat()->findText(QStringLiteral("broken")));
        QCOMPARE(tree->topLevelItemCount(), 0);
        QVERIFY(e->structureMessage()->text().contains(QStringLiteral("line 3")));
        // Any file, by hand; it stays listed.
        const QString other = dir_.filePath(QStringLiteral("tpl/elsewhere/pair.hexstruct"));
        QVERIFY(writeFile(other, "u8 a;\nu8 b;\n"));
        QVERIFY(e->useTemplate(other));
        QCOMPARE(tree->topLevelItemCount(), 2);
        QCOMPARE(tree->topLevelItem(1)->text(1), QStringLiteral("69"));  // 'E'
        e->refreshTemplates();
        QVERIFY(e->structureFormat()->findText(QStringLiteral("pair")) >= 0);
        QCOMPARE(e->structureFormat()->currentText(), QStringLiteral("pair"));

        // The window names its settings' folder and the open folder's.
        MainWindow w;
        const QStringList folders = w.property(HexEditor::kTemplateFoldersProperty).toStringList();
        QCOMPARE(folders.size(), 1);
        QVERIFY(folders[0].endsWith(QStringLiteral("/templates")));
        const QString project = dir_.filePath(QStringLiteral("tpl/project"));
        QVERIFY(QDir().mkpath(project));
        QVERIFY(w.openFolder(project));
        QCOMPARE(w.property(HexEditor::kTemplateFoldersProperty).toStringList().size(), 2);
        QCOMPARE(w.property(HexEditor::kTemplateFoldersProperty).toStringList()[1], project + QStringLiteral("/.plumacode/templates"));
    }

    // HX-17: the bookmarks and the caret of a document in hex, through the session.
    void sessionBookmarks() {
        const QString bin = dir_.filePath(QStringLiteral("b/data.bin"));
        QVERIFY(writeFile(bin, QByteArray(300, '\0')));
        QList<MainWindow::SessionTab> saved;
        SessionStore store(dir_.filePath(QStringLiteral("b/session")));
        const QList<plumacode::hextools::Bookmark> marks{{4, 2, 1, QStringLiteral("magic")}, {200, 16, 5, QString()}};
        {
            MainWindow w;
            QVERIFY(w.openFile(bin));
            HexView* v = w.currentDocument()->hexEditor()->view();
            v->setBookmarks(marks);
            v->setBaseAddress(0x400000);  // HX-26
            v->select(100, 110);
            run(w, "hex_next_bookmark");
            QCOMPARE(v->selection().first, 200);
            run(w, "hex_prev_bookmark");
            QCOMPARE(v->selection().first, 4);
            v->setCaret(150);
            saved = w.sessionTabs(true);
            QVERIFY(store.save(&w, true));  // through the session file's JSON too
        }
        QCOMPARE(saved.size(), 1);
        QCOMPARE(saved[0].bookmarks, marks);
        const std::optional<SessionStore::Session> loaded = store.load();
        QVERIFY(loaded);
        QCOMPARE(loaded->tabs.size(), 1);
        MainWindow w;
        w.restoreSession(loaded->tabs, 0);
        HexView* v = w.currentDocument()->hexEditor()->view();
        QCOMPARE(v->bookmarks(), marks);
        QCOMPARE(v->baseAddress(), quint64(0x400000));
        QCOMPARE(v->caret(), 150);
        run(w, "hex_clear_bookmarks");
        QVERIFY(v->bookmarks().isEmpty());
    }

private:
    QTemporaryDir dir_;
    QString settings_;
};

QTEST_MAIN(TestHexEditor)
#include "tst_hexeditor.moc"

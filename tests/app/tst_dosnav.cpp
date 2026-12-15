// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// K-01 to K-09: moving around the window as in an MS-DOS program. F10 opens the menu (and, on
// macOS, the menu bar inside the window copies the system's, with letters that work without
// Alt); F6 goes zone by zone and the zone with the focus is framed; Esc goes back to the
// document; the status bar works with the arrows; the line of function keys follows the zone
// and its keys work with a click; F5 lists the open documents.

#include <QAction>
#include <QApplication>
#include <QDialog>
#include <QDir>
#include <QListWidget>
#include <QLineEdit>
#include <QFile>
#include <QMenu>
#include <QMenuBar>
#include <QTemporaryDir>
#include <QLabel>
#include <QTest>
#include <QTimeZone>
#include <QToolButton>
#include <QTreeView>

#include <Scintilla.h>

#include "app/SettingsStore.h"
#include "editor/EditorView.h"
#include "ui/DocumentTab.h"
#include "ui/DosFileDialog.h"
#include "ui/FunctionKeyBar.h"
#include "ui/MainWindow.h"
#include "ui/MenuBarExtras.h"
#ifdef Q_OS_MACOS
#include "macos/MacClock.h"
#endif
#include "ui/QuickPanel.h"
#include "ui/SideBar.h"
#include "ui/StatusBar.h"

namespace {

bool writeFile(const QString& path, const QByteArray& bytes = "x\n") {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
}

void run(MainWindow& w, const char* command) {
    w.commands().action(QString::fromLatin1(command))->trigger();
}

QStringList keyTexts(const FunctionKeyBar* bar) {
    QStringList out;
    for (const FunctionKeyBar::Key& k : bar->keys()) out << k.key + u' ' + k.label;
    return out;
}

}  // namespace

class TestDosNavigation : public QObject {
    Q_OBJECT

private slots:
    void init() {
        QVERIFY(dir_.isValid());
        ++count_;
        folder_ = dir_.filePath(QStringLiteral("project-%1").arg(count_));
        QVERIFY(writeFile(folder_ + QStringLiteral("/a.txt")));
        QVERIFY(writeFile(folder_ + QStringLiteral("/b.txt")));
        settings_ = dir_.filePath(QStringLiteral("config-%1/settings.jsonc").arg(count_));
        QVERIFY(writeFile(settings_, R"({"theme": "dos"})"));
        SettingsStore::setUserPathForTesting(settings_);
    }

    void cleanup() {
        if (QWidget* popup = QApplication::activePopupWidget()) popup->close();
    }

    // K-01, K-09: F10 opens the first menu of the menu bar inside the window.
    void menuFromTheKeyboard() {
        MainWindow w;
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QMenuBar* bar = w.windowMenuBar();
        QVERIFY(!bar->isNativeMenuBar());
        QCOMPARE(bar->actions().size(), w.menuBar()->actions().size());
        run(w, "show_menu_bar");
        QTRY_VERIFY(qobject_cast<QMenu*>(QApplication::activePopupWidget()));
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        QCOMPARE(menu->title(), w.menuBar()->actions().first()->menu()->title());
        // The same commands as the system's menu.
        QVERIFY(menu->actions().contains(w.commands().action(QStringLiteral("new_file"))));
#ifdef Q_OS_MACOS
        // macOS: the copy is the window's own, and letters choose without Option.
        QVERIFY(bar != w.menuBar());
        const int before = int(w.documents().size());
        QTest::keyClick(menu, Qt::Key_N);
        QCOMPARE(w.documents().size(), before + 1);
#endif
#ifdef Q_OS_MACOS
        // AB-02: About once in the window's Help menu.
        QMenu* help = bar->actions().last()->menu();
        emit help->aboutToShow();
        int abouts = 0;
        for (const QAction* a : help->actions())
            if (a->text().remove(u'&') == QLatin1String("About PlumaCode")) ++abouts;
        QCOMPARE(abouts, 1);
#endif
    }

    // K-03, K-05, K-14: F6 and Shift+F6 go zone by zone; the zone with the focus is framed; Esc
    // goes back to the document.
    void zones() {
        MainWindow w;
        w.resize(1100, 700);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        if (!w.isActiveWindow()) QSKIP("needs an active window (run offscreen)");
        QVERIFY(w.openFolder(folder_));
        QVERIFY(w.openFile(folder_ + QStringLiteral("/a.txt")));
        run(w, "split_right");
        QCOMPARE(w.groupCount(), 2);
        run(w, "focus_group_1");
        QCOMPARE(w.zoneOf(QApplication::focusWidget()), MainWindow::Zone::Editors);
        run(w, "next_zone");
        QCOMPARE(w.activeGroup(), 1);  // the groups one by one
        run(w, "next_zone");
        QCOMPARE(w.zoneOf(QApplication::focusWidget()), MainWindow::Zone::StatusBar);
        QVERIFY(qobject_cast<QToolButton*>(QApplication::focusWidget()));
        QVERIFY(w.statusBarWidget()->property("zoneFocus").toBool());
        // K-04: the arrows go from button to button.
        QWidget* first = QApplication::focusWidget();
        QTest::keyClick(first, Qt::Key_Right);
        QVERIFY(QApplication::focusWidget() != first);
        QCOMPARE(w.zoneOf(QApplication::focusWidget()), MainWindow::Zone::StatusBar);
        run(w, "next_zone");
        QCOMPARE(w.zoneOf(QApplication::focusWidget()), MainWindow::Zone::SideBar);
        QVERIFY(w.sideBar()->property("zoneFocus").toBool());
        QVERIFY(!w.statusBarWidget()->property("zoneFocus").toBool());
        QVERIFY(!w.group(0)->property("activeGroup").toBool());  // the documents are not the zone
        // Esc: back to the document.
        QTest::keyClick(w.sideBar()->tree(), Qt::Key_Escape);
        QCOMPARE(w.zoneOf(QApplication::focusWidget()), MainWindow::Zone::Editors);
        QVERIFY(!w.sideBar()->property("zoneFocus").toBool());
        // Back: the side bar, then the status bar.
        run(w, "focus_group_1");
        run(w, "prev_zone");
        QCOMPARE(w.zoneOf(QApplication::focusWidget()), MainWindow::Zone::SideBar);
        run(w, "prev_zone");
        QCOMPARE(w.zoneOf(QApplication::focusWidget()), MainWindow::Zone::StatusBar);
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Escape);
        QCOMPARE(w.zoneOf(QApplication::focusWidget()), MainWindow::Zone::Editors);
    }

    // K-06, K-07: the line of function keys, by zone; a click runs the key's command.
    void functionKeyBar() {
        MainWindow w;
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        FunctionKeyBar* bar = w.functionKeyBar();
        QVERIFY(bar->isVisible());  // with the DOS theme
        const QStringList keys = keyTexts(bar);
        for (const char* expected : {"F1 Help", "F2 Save", "F3 Next", "F5 Documents", "F6 Zone", "F7 Find", "F8 Split",
                                     "F9 Open", "F10 Menu"})
            QVERIFY2(keys.contains(QLatin1String(expected)), qPrintable(keys.join(u'|')));
        // A click on F8 splits.
        const int split = int(keys.indexOf(QStringLiteral("F8 Split")));
        qobject_cast<QToolButton*>(bar->buttons()[split])->click();
        QCOMPARE(w.groupCount(), 2);
        // In the side bar, what Enter and Esc do there.
        if (w.isActiveWindow()) {
            QVERIFY(w.openFolder(folder_));
            w.sideBar()->tree()->setFocus();
            QTRY_VERIFY(keyTexts(bar).contains(QStringLiteral("Esc Editor")));
            QVERIFY(keyTexts(bar).contains(QStringLiteral("Enter Open")));
        }
        // "functionKeyBar": false hides it, whatever the theme.
        QVERIFY(writeFile(settings_, R"({"theme": "dos", "functionKeyBar": false})"));
        w.settings()->reload();
        QTRY_VERIFY(!bar->isVisible());
        QVERIFY(writeFile(settings_, R"({"theme": "light", "functionKeyBar": true})"));
        w.settings()->reload();
        QTRY_VERIFY(bar->isVisible());
        QVERIFY(writeFile(settings_, R"({"theme": "light"})"));
        w.settings()->reload();
        QTRY_VERIFY(!bar->isVisible());
    }

    // MB-01 to MB-04: the clock at the right of the menu bar, from the settings, live.
    void menuBarClock() {
        // The text: the system's short day, month and time, or the format given.
        const QLocale es(QLocale::Spanish, QLocale::Spain);
        const QDateTime at(QDate(2026, 11, 24), QTime(14, 5, 30, 250));
        const QString text = MenuBarExtras::clockText(at, QString(), es);
        QVERIFY2(text.startsWith(QLatin1String("mar 24 nov ")) && text.endsWith(QLatin1String("14:05")), qPrintable(text));
        QCOMPARE(MenuBarExtras::clockText(at, QStringLiteral("HH:mm:ss"), es), QStringLiteral("14:05:30"));
        QCOMPARE(MenuBarExtras::clockText(at, QStringLiteral("'Hoy es' d"), es), QStringLiteral("Hoy es 24"));
        // It changes right at the next minute, or second when the format has seconds.
        QCOMPARE(MenuBarExtras::msUntilChange(at, QString()), 29750);
        QCOMPARE(MenuBarExtras::msUntilChange(at, QStringLiteral("HH:mm:ss")), 750);
        QCOMPARE(MenuBarExtras::msUntilChange(at, QStringLiteral("'s' HH:mm")), 29750);  // quoted

        MainWindow w;
        w.resize(800, 500);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        MenuBarExtras* extras = w.menuBarExtras();
        QVERIFY(extras);
        QTRY_VERIFY(extras->isVisible());  // the clock, by default
        QLabel* clock = extras->clock();
        QVERIFY(clock);
        QVERIFY(!clock->text().isEmpty());
        QVERIFY(writeFile(settings_, R"({"menuBarItems": ["clock"], "clockFormat": "HH:mm:ss"})"));
        w.settings()->reload();
        QTRY_VERIFY(QTime::fromString(clock->text(), QStringLiteral("HH:mm:ss")).isValid());
        QCOMPARE(clock->accessibleName(), QStringLiteral("Clock"));
        QVERIFY(!clock->toolTip().isEmpty());
        // It shows the time now, and keeps it.
        const QString first = clock->text();
        QVERIFY2(QTime::fromString(first, QStringLiteral("HH:mm:ss")).isValid(), qPrintable(first));
        QTRY_VERIFY_WITH_TIMEOUT(clock->text() != first, 2500);
        // At the right of the menu bar, inside the window.
        auto* bar = qobject_cast<QMenuBar*>(extras->parentWidget());
        QVERIFY(bar);
        QCOMPARE(bar->cornerWidget(Qt::TopRightCorner), extras);
        QTRY_VERIFY(extras->width() > 0);
        QVERIFY(extras->geometry().right() >= bar->width() - 20);
        // Its own format; then gone.
        QVERIFY(writeFile(settings_, R"({"menuBarItems": ["clock"], "clockFormat": "'reloj'"})"));
        w.settings()->reload();
        QTRY_COMPARE(clock->text(), QStringLiteral("reloj"));
        QVERIFY(writeFile(settings_, R"({"menuBarItems": []})"));
        w.settings()->reload();
        QTRY_VERIFY(!extras->isVisible());
        QVERIFY(!extras->clock());
    }

#ifdef Q_OS_MACOS
    // MB-05: on macOS, as the system's clock: its options, the region's order, the time zone.
    void macClock() {
        const QDateTime utc(QDate(2026, 11, 24), QTime(13, 5, 30), QTimeZone::UTC);
        mac::ClockOptions o;
        QCOMPARE(mac::clockText(utc, o, QStringLiteral("es_ES"), QStringLiteral("Europe/Madrid")), QStringLiteral("mar 24 nov 14:05"));
        QCOMPARE(mac::clockText(utc, o, QStringLiteral("es_ES"), QStringLiteral("Asia/Tokyo")), QStringLiteral("mar 24 nov 22:05"));
        QCOMPARE(mac::clockText(utc, o, QStringLiteral("es_ES"), QStringLiteral("Pacific/Kiritimati")), QStringLiteral("mié 25 nov 3:05"));
        o.date = false;
        o.seconds = true;
        QCOMPARE(mac::clockText(utc, o, QStringLiteral("es_ES"), QStringLiteral("Europe/Madrid")), QStringLiteral("mar 14:05:30"));
        o = {};
        o.hours24 = 0;  // 12 hours, with AM/PM and without
        const QString pm = mac::clockText(utc, o, QStringLiteral("en_US"), QStringLiteral("Europe/Madrid"));
        QVERIFY2(pm.startsWith(QLatin1String("Tue Nov 24 2:05")) && pm.endsWith(QLatin1String("PM")), qPrintable(pm));
        o.amPm = false;
        QCOMPARE(mac::clockText(utc, o, QStringLiteral("en_US"), QStringLiteral("Europe/Madrid")), QStringLiteral("Tue Nov 24 2:05"));
        o = {};
        o.hours24 = 1;
        o.dayOfWeek = false;
        QCOMPARE(mac::clockText(utc, o, QStringLiteral("en_US"), QStringLiteral("America/New_York")), QStringLiteral("Nov 24 08:05"));
    }
#endif

    // K-11: F5 lists the window's open documents; choosing one shows it.
    void openDocuments() {
        MainWindow w;
        w.resize(900, 600);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(w.openFile(folder_ + QStringLiteral("/a.txt")));
        QVERIFY(w.openFile(folder_ + QStringLiteral("/b.txt")));
        run(w, "show_open_documents");
        QuickPanel* panel = w.openDocumentsPanel();
        QVERIFY(panel && panel->isOpen());
        QCOMPARE(panel->shown().size(), 2);
#ifdef Q_OS_MACOS
        // Below the window's own menu bar (K-09), not over it.
        QMenuBar* bar = w.windowMenuBar();
        QVERIFY(bar->isVisible());
        QVERIFY(panel->geometry().top() >= bar->mapTo(&w, QPoint(0, bar->height())).y());
#endif
        QTest::keyClicks(panel->field(), QStringLiteral("a.txt"));
        QTest::keyClick(panel->field(), Qt::Key_Return);
        QCOMPARE(w.currentDocument()->fileName(), QStringLiteral("a.txt"));
    }

    // RD-01: Ctrl+Tab (Control+Tab on macOS) lists the documents by last use, as Atom does:
    // hold the key, Tab to go on, let go to choose; a quick press goes back to the last one.
    void recentDocuments() {
        MainWindow w;
        w.resize(900, 600);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        for (const char* name : {"a.txt", "b.txt", "c.txt", "d.txt"}) {
            QVERIFY(writeFile(folder_ + u'/' + QLatin1String(name), "x"));
            QVERIFY(w.openFile(folder_ + u'/' + QLatin1String(name)));
        }
        auto names = [&] {
            QStringList out;
            for (DocumentTab* tab : w.recentTabs()) out << tab->fileName();
            return out;
        };
        auto shown = [](QuickPanel* panel) {
            QStringList out;
            for (const QuickPanel::Item& item : panel->shown()) out << item.text;
            return out;
        };
        // Used a, then c: by last use, then the ones never shown.
        QCOMPARE(w.tabs()->count(), 4);
        w.tabs()->setCurrentIndex(0);
        w.tabs()->setCurrentIndex(2);
        QStringList expected{QStringLiteral("c.txt"), QStringLiteral("a.txt"), QStringLiteral("d.txt"), QStringLiteral("b.txt")};
        QCOMPARE(names(), expected);

        const QKeySequence keys = w.commands().action(QStringLiteral("show_recent_documents"))->shortcut();
#ifdef Q_OS_MACOS
        QCOMPARE(keys, QKeySequence(QStringLiteral("Meta+Tab")));  // the Control key
        const Qt::KeyboardModifier ctrl = Qt::MetaModifier;
        const Qt::Key ctrlKey = Qt::Key_Meta;
#else
        QCOMPARE(keys, QKeySequence(QStringLiteral("Ctrl+Tab")));
        const Qt::KeyboardModifier ctrl = Qt::ControlModifier;
        const Qt::Key ctrlKey = Qt::Key_Control;
#endif
        // A quick press: back to the one before (a), and again to c.
        QWidget* editor = w.currentDocument()->editor();
        editor->setFocus();
        QTest::keyClick(editor, Qt::Key_Tab, ctrl);
        QuickPanel* panel = w.recentDocumentsPanel();
        QVERIFY(panel && panel->isOpen());
        QCOMPARE(shown(panel), expected);
        QCOMPARE(panel->currentRow(), 1);
        QTest::keyRelease(panel->field(), ctrlKey, Qt::NoModifier);
        QVERIFY(!panel->isOpen());
        QCOMPARE(w.currentDocument()->fileName(), QStringLiteral("a.txt"));
        QTRY_VERIFY(w.currentDocument()->editor()->hasFocus() || !w.isActiveWindow());
        QTest::keyClick(w.currentDocument()->editor(), Qt::Key_Tab, ctrl);
        QTest::keyRelease(panel->field(), ctrlKey, Qt::NoModifier);
        QCOMPARE(w.currentDocument()->fileName(), QStringLiteral("c.txt"));

        // Held: Tab twice more goes two further down (d), Shift+Tab one back (a).
        QTest::keyClick(w.currentDocument()->editor(), Qt::Key_Tab, ctrl);
        // (keyPress: a key click with Ctrl would also let Ctrl go.)
        QTest::keyPress(panel->field(), Qt::Key_Tab, ctrl);
        QTest::keyPress(panel->field(), Qt::Key_Tab, ctrl);
        QVERIFY(panel->isOpen());
        QCOMPARE(panel->currentRow(), 3);
        QTest::keyPress(panel->field(), Qt::Key_Backtab, ctrl | Qt::ShiftModifier);
        QCOMPARE(panel->currentRow(), 2);
        QTest::keyRelease(panel->field(), ctrlKey, Qt::NoModifier);
        QCOMPARE(w.currentDocument()->fileName(), QStringLiteral("d.txt"));
        QCOMPARE(names().first(), QStringLiteral("d.txt"));

        // From the palette or a menu, nothing held: typing filters, Enter chooses, Esc leaves.
        run(w, "show_recent_documents");
        QVERIFY(panel->isOpen());
        QTest::keyClicks(panel->field(), QStringLiteral("b."));
        QCOMPARE(shown(panel), QStringList{QStringLiteral("b.txt")});
        QTest::keyClick(panel->field(), Qt::Key_Return);
        QCOMPARE(w.currentDocument()->fileName(), QStringLiteral("b.txt"));
        run(w, "show_recent_documents_back");  // the least recent first
        QCOMPARE(panel->currentRow(), 3);
        QTest::keyClick(panel->field(), Qt::Key_Escape);
        QVERIFY(!panel->isOpen());
        QCOMPARE(w.currentDocument()->fileName(), QStringLiteral("b.txt"));

        // A closed document leaves the list of tabs...
        QVERIFY(w.closeTab(w.currentDocument()));
        QVERIFY(!names().contains(QStringLiteral("b.txt")));
        QCOMPARE(names().size(), 3);
        // ...and is listed after them as a recent file (RD-06): chosen, it opens.
        w.setRecentFiles({QFileInfo(folder_ + QStringLiteral("/b.txt")).absoluteFilePath(),
                          QFileInfo(folder_ + QStringLiteral("/a.txt")).absoluteFilePath(),  // open: once
                          folder_,                                                            // a folder: not here
                          folder_ + QStringLiteral("/gone.txt")});                           // gone: not here
        run(w, "show_recent_documents");
        QCOMPARE(shown(panel).size(), 4);
        QCOMPARE(shown(panel).last(), QStringLiteral("b.txt"));
        QVERIFY(panel->shown().last().detail.startsWith(QStringLiteral("Closed")));
        QTest::keyClicks(panel->field(), QStringLiteral("b.t"));
        QTest::keyClick(panel->field(), Qt::Key_Return);
        QCOMPARE(w.currentDocument()->fileName(), QStringLiteral("b.txt"));
        QCOMPARE(w.tabs()->count(), 4);
    }

    // K-10: F1 shows the keys of the zone with the focus first, then every command's.
    void keysHelp() {
        MainWindow w;
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        if (!w.isActiveWindow()) QSKIP("needs an active window (run offscreen)");
        QVERIFY(w.openFolder(folder_));
        w.sideBar()->tree()->setFocus();
        run(w, "show_keys");
        QuickPanel* panel = w.keysHelpPanel();
        QVERIFY(panel && panel->isOpen());
        const QList<QuickPanel::Item> shown = panel->shown();
        QVERIFY(shown.size() > 50);
        QVERIFY2(shown.first().text.startsWith(QStringLiteral("Side bar:")), qPrintable(shown.first().text));
        bool save = false;
        for (const QuickPanel::Item& item : shown)
            if (item.text == QLatin1String("File: Save") && item.detail.contains(QStringLiteral("F2"))) save = true;
        QVERIFY(save);
        // Enter runs the command.
        QTest::keyClicks(panel->field(), QStringLiteral("Split Right"));
        QTest::keyClick(panel->field(), Qt::Key_Return);
        QCOMPARE(w.groupCount(), 2);
    }

    // K-13: the DOS file dialog: folders and files in a list; Enter goes into a folder or
    // chooses, Backspace goes up.
    void dosFileDialog() {
        QVERIFY(writeFile(folder_ + QStringLiteral("/sub/inner.txt")));
        DosFileDialog open(DosFileDialog::Mode::OpenFiles, QStringLiteral("Open"), folder_);
        QStringList items;
        for (int i = 0; i < open.list()->count(); ++i) items << open.list()->item(i)->text();
        QCOMPARE(items, (QStringList{QStringLiteral("[..]"), QStringLiteral("[sub]"), QStringLiteral("a.txt"), QStringLiteral("b.txt")}));
        open.list()->setCurrentRow(1);
        QTest::keyClick(open.list(), Qt::Key_Return);
        QCOMPARE(open.folder(), QDir::cleanPath(QFileInfo(folder_ + QStringLiteral("/sub")).absoluteFilePath()));
        QTest::keyClick(open.list(), Qt::Key_Backspace);
        QCOMPARE(open.folder(), QDir::cleanPath(QFileInfo(folder_).absoluteFilePath()));
        open.list()->setCurrentRow(3);  // b.txt
        QTest::keyClick(open.list(), Qt::Key_Return);
        QCOMPARE(open.result(), int(QDialog::Accepted));
        QCOMPARE(open.selected(), QStringList{QFileInfo(folder_ + QStringLiteral("/b.txt")).absoluteFilePath()});
        // A folder: only folders, and OK chooses the one shown.
        DosFileDialog folder(DosFileDialog::Mode::OpenFolder, QStringLiteral("Folder"), folder_);
        QCOMPARE(folder.list()->count(), 2);
        folder.accept();
        QCOMPARE(folder.selected(), QStringList{QDir::cleanPath(QFileInfo(folder_).absoluteFilePath())});
        // Save: the typed name in the folder shown.
        DosFileDialog save(DosFileDialog::Mode::Save, QStringLiteral("Save"), folder_, nullptr, QStringLiteral("new.txt"));
        save.accept();
        QCOMPARE(save.selected(), QStringList{QDir(folder_).absoluteFilePath(QStringLiteral("new.txt"))});
    }

private:
    QTemporaryDir dir_;
    QString folder_;
    QString settings_;
    int count_ = 0;
};

QTEST_MAIN(TestDosNavigation)
#include "tst_dosnav.moc"

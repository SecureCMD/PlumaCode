// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// U-05, G-01 to G-09: groups of tabs in a grid of columns and rows. Files move between them,
// the group with the focus is the current one, a group left empty closes, the layouts merge
// the tabs they have no room for, and the session brings the grid back.

#include <QAbstractButton>
#include <QAction>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QListWidget>
#include <QMimeData>
#include <QToolButton>
#include <QSplitter>
#include <QTabBar>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTextCursor>

#include <Scintilla.h>

#include "app/SessionStore.h"
#include "app/SettingsStore.h"
#include "editor/EditorView.h"
#include "ui/DocumentTab.h"
#include "ui/GroupGrid.h"
#include "markdown/MarkdownView.h"
#include "ui/MainWindow.h"
#include "ui/TabGroup.h"

namespace {

bool writeFile(const QString& path, const QByteArray& bytes = "x\n") {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
}

QStringList names(QTabWidget* group) {
    QStringList out;
    for (int i = 0; i < group->count(); ++i) out << QFileInfo(qobject_cast<DocumentTab*>(group->widget(i))->path()).fileName();
    return out;
}

void run(MainWindow& w, const char* command) {
    w.commands().action(QString::fromLatin1(command))->trigger();
}

}  // namespace

class TestSplitView : public QObject {
    Q_OBJECT

private slots:
    void init() {
        QVERIFY(dir_.isValid());
        files_ = dir_.filePath(QStringLiteral("files-%1").arg(++count_));
        for (const char* name : {"a.txt", "b.txt", "c.txt", "d.txt"}) QVERIFY(writeFile(files_ + u'/' + QLatin1String(name)));
        QVERIFY(writeFile(files_ + QStringLiteral("/one/same.txt")));
        QVERIFY(writeFile(files_ + QStringLiteral("/two/same.txt")));
        SettingsStore::setUserPathForTesting(dir_.filePath(QStringLiteral("config-%1/settings.jsonc").arg(count_)));
    }

    QString file(const char* name) const { return files_ + u'/' + QLatin1String(name); }

    void columnsAndRows() {
        MainWindow w;
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(w.openFile(file("a.txt")));
        QVERIFY(w.openFile(file("b.txt")));
        QCOMPARE(w.groupCount(), 1);
        run(w, "layout_columns");
        QCOMPARE(w.groupCount(), 2);
        auto* split = qobject_cast<QSplitter*>(w.group(0)->parentWidget());
        QVERIFY(split);
        QCOMPARE(split->orientation(), Qt::Horizontal);
        QCOMPARE(w.group(1)->count(), 0);  // the new group starts empty
        QCOMPARE(w.activeGroup(), 0);
        QCOMPARE(QFileInfo(w.currentDocument()->path()).fileName(), QStringLiteral("b.txt"));
        // Moving the file: it goes, with the focus.
        run(w, "move_to_group_2");
        QCOMPARE(names(w.group(0)), QStringList{QStringLiteral("a.txt")});
        QCOMPARE(names(w.group(1)), QStringList{QStringLiteral("b.txt")});
        QCOMPARE(w.activeGroup(), 1);
        QCOMPARE(w.tabs(), w.group(1));
        // New files open in the current group.
        QVERIFY(w.openFile(file("c.txt")));
        QCOMPARE(names(w.group(1)), (QStringList{QStringLiteral("b.txt"), QStringLiteral("c.txt")}));
        // A file open in the other group is shown there.
        QVERIFY(w.openFile(file("a.txt")));
        QCOMPARE(w.activeGroup(), 0);
        QCOMPARE(w.documents().size(), 3);
        // Focus Group 2 and the tab bar: the group becomes current.
        run(w, "focus_group_2");
        QCOMPARE(w.activeGroup(), 1);
        QCOMPARE(QFileInfo(w.currentDocument()->path()).fileName(), QStringLiteral("c.txt"));
        QTabBar* bar0 = w.group(0)->tabBar();
        QTest::mouseClick(bar0, Qt::LeftButton, {}, bar0->tabRect(0).center());
        QCOMPARE(w.activeGroup(), 0);
        // Clicking into the other group's editor too (where the window can be active).
        if (w.isActiveWindow()) {
            QWidget* editor = w.group(1)->currentWidget();
            QTest::mouseClick(qobject_cast<DocumentTab*>(editor)->viewport(), Qt::LeftButton);
            QTRY_COMPARE(w.activeGroup(), 1);
        }
        // Rows.
        run(w, "layout_rows");
        QCOMPARE(split->orientation(), Qt::Vertical);
        QCOMPARE(w.groupCount(), 2);
        // Single: the second group's tabs go after the first's.
        run(w, "layout_single");
        QCOMPARE(w.groupCount(), 1);
        QCOMPARE(names(w.group(0)), (QStringList{QStringLiteral("a.txt"), QStringLiteral("b.txt"), QStringLiteral("c.txt")}));
        QCOMPARE(w.tabs(), w.group(0));
        QVERIFY(w.currentDocument());
    }

    void closingAndTitles() {
        MainWindow w;
        QVERIFY(w.openFile(file("a.txt")));
        // Moving to group 2 with one group makes two columns.
        QVERIFY(w.openFile(file("b.txt")));
        run(w, "move_to_group_2");
        QCOMPARE(w.groupCount(), 2);
        QCOMPARE(names(w.group(1)), QStringList{QStringLiteral("b.txt")});
        // G-07: closing the last tab of a group closes the group; the other's document is current.
        QVERIFY(w.closeTab(w.currentDocument()));
        QCOMPARE(w.groupCount(), 1);
        QCOMPARE(w.activeGroup(), 0);
        QCOMPARE(QFileInfo(w.currentDocument()->path()).fileName(), QStringLiteral("a.txt"));
        // Moving the only file of the only group to group 2 would leave group 1 empty: nothing.
        run(w, "move_to_group_2");
        QCOMPARE(w.groupCount(), 1);
        QCOMPARE(w.documents().size(), 1);
        // The last document of the window: the group stays, empty (TT-06).
        QVERIFY(w.closeTab(w.currentDocument()));
        QCOMPARE(w.documents().size(), 0);
        QCOMPARE(w.groupCount(), 1);
        QVERIFY(!w.currentDocument());
        // Two files with the same name in different groups show their folders.
        QVERIFY(w.openFile(files_ + QStringLiteral("/one/same.txt")));
        QVERIFY(w.openFile(files_ + QStringLiteral("/two/same.txt")));
        run(w, "move_to_group_2");
        QCOMPARE(w.groupCount(), 2);
        QCOMPARE(w.groupOf(w.currentDocument()), w.group(1));
        QStringList titles;
        for (int g = 0; g < 2; ++g)
            for (int i = 0; i < w.group(g)->count(); ++i) titles << w.group(g)->tabText(i);
        QVERIFY2(titles.filter(QStringLiteral("same.txt — one")).size() == 1, qPrintable(titles.join(u'|')));
        QVERIFY2(titles.filter(QStringLiteral("same.txt — two")).size() == 1, qPrintable(titles.join(u'|')));
    }

    // TT-04: every tab has a close button of its own, drawn always (macOS's style draws Qt's
    // only under the mouse): the first tab of a window and of a new group too. A click closes.
    void closeButtonsAlwaysDrawn() {
        MainWindow w;
        w.resize(900, 500);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(w.openFile(file("a.txt")));
        QVERIFY(w.openFile(file("b.txt")));
        run(w, "move_to_group_2");
        QCOMPARE(w.groupCount(), 2);
        auto closeButton = [](QTabWidget* group, int index) -> QAbstractButton* {
            for (QTabBar::ButtonPosition side : {QTabBar::LeftSide, QTabBar::RightSide})
                if (auto* b = qobject_cast<QAbstractButton*>(group->tabBar()->tabButton(index, side))) return b;
            return nullptr;
        };
        QTRY_VERIFY(closeButton(w.group(0), 0) && !closeButton(w.group(0), 0)->inherits("CloseButton"));
        for (int g = 0; g < 2; ++g)
            for (int i = 0; i < w.group(g)->count(); ++i) {
                QAbstractButton* b = closeButton(w.group(g), i);
                QVERIFY(b);
                QVERIFY2(!b->inherits("CloseButton"), "Qt's own, drawn only under the mouse on macOS");
                QVERIFY(b->isVisible());
                QCOMPARE(b->toolTip(), QStringLiteral("Close Tab"));
                // Something is drawn on it, as it is.
                const QImage image = b->grab().toImage();
                bool drawn = false;
                for (int y = 0; y < image.height() && !drawn; ++y)
                    for (int x = 0; x < image.width() && !drawn; ++x) drawn = qAlpha(image.pixel(x, y)) == 255;
                QVERIFY(drawn);
            }
        // A click closes that tab: b.txt, and its group with it.
        QTest::mouseClick(closeButton(w.group(1), 0), Qt::LeftButton);
        QCOMPARE(w.groupCount(), 1);
        QCOMPARE(names(w.group(0)).filter(QStringLiteral("b.txt")).size(), 0);
    }

    void sessionKeepsTheGroups() {
        SessionStore store(dir_.filePath(QStringLiteral("session-%1").arg(count_)));
        {
            MainWindow w;
            w.setSession(&store);
            QVERIFY(w.openFile(file("a.txt")));
            QVERIFY(w.openFile(file("b.txt")));
            QVERIFY(w.openFile(file("c.txt")));
            run(w, "layout_rows");
            run(w, "move_to_group_2");  // c
            QVERIFY(w.openFile(file("d.txt")));  // in group 2
            w.group(0)->setCurrentIndex(0);       // a is group 1's current tab
            w.group(1)->setCurrentIndex(0);       // c is group 2's current tab, and current
            QVERIFY(store.save(&w, true));
        }
        const auto saved = store.load();
        QVERIFY(saved);
        QCOMPARE(saved->workspace.grid.value(QStringLiteral("split")).toString(), QStringLiteral("v"));
        MainWindow w;
        w.restoreWorkspace(saved->workspace);
        w.restoreSession(saved->tabs, saved->current);
        QCOMPARE(w.groupCount(), 2);
        QCOMPARE(names(w.group(0)), (QStringList{QStringLiteral("a.txt"), QStringLiteral("b.txt")}));
        QCOMPARE(names(w.group(1)), (QStringList{QStringLiteral("c.txt"), QStringLiteral("d.txt")}));
        QCOMPARE(QFileInfo(qobject_cast<DocumentTab*>(w.group(0)->currentWidget())->path()).fileName(), QStringLiteral("a.txt"));
        QCOMPARE(w.activeGroup(), 1);
        QCOMPARE(QFileInfo(w.currentDocument()->path()).fileName(), QStringLiteral("c.txt"));
        // A session written before groups existed opens in one group.
        MainWindow::SessionTab old;
        old.doc.path = file("a.txt");
        MainWindow w2;
        w2.restoreSession({old}, 0);
        QCOMPARE(w2.groupCount(), 1);
        QCOMPARE(names(w2.group(0)), QStringList{QStringLiteral("a.txt")});
    }

    void gridSplitsAndNeighbours() {
        MainWindow w;
        w.resize(1200, 800);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        for (const char* name : {"a.txt", "b.txt", "c.txt", "d.txt"}) QVERIFY(w.openFile(file(name)));
        // Moving to a side with no group there makes one.
        run(w, "move_to_right_group");
        QCOMPARE(w.groupCount(), 2);
        QCOMPARE(names(w.group(1)), QStringList{QStringLiteral("d.txt")});
        QCOMPARE(w.activeGroup(), 1);
        // Below the first group: a column of two groups nests there.
        run(w, "focus_group_1");
        QCOMPARE(QFileInfo(w.currentDocument()->path()).fileName(), QStringLiteral("c.txt"));
        run(w, "move_to_below_group");
        QCOMPARE(w.groupCount(), 3);
        QCOMPARE(names(w.group(0)), (QStringList{QStringLiteral("a.txt"), QStringLiteral("b.txt")}));
        QCOMPARE(names(w.group(1)), QStringList{QStringLiteral("c.txt")});
        QCOMPARE(names(w.group(2)), QStringList{QStringLiteral("d.txt")});
        QCOMPARE(w.activeGroup(), 1);
        const QJsonObject tree = w.grid()->save();
        QCOMPARE(tree.value(QStringLiteral("split")).toString(), QStringLiteral("h"));
        QCOMPARE(tree.value(QStringLiteral("children")).toArray()[0].toObject().value(QStringLiteral("split")).toString(),
                 QStringLiteral("v"));
        // Neighbours.
        GroupGrid* grid = w.grid();
        QCOMPARE(grid->neighbour(w.group(1), GroupGrid::Side::Up), w.group(0));
        QCOMPARE(grid->neighbour(w.group(1), GroupGrid::Side::Right), w.group(2));
        QCOMPARE(grid->neighbour(w.group(1), GroupGrid::Side::Left), nullptr);
        QCOMPARE(grid->neighbour(w.group(1), GroupGrid::Side::Down), nullptr);
        QCOMPARE(grid->neighbour(w.group(0), GroupGrid::Side::Down), w.group(1));
        QTabWidget* left = grid->neighbour(w.group(2), GroupGrid::Side::Left);
        QVERIFY(left == w.group(0) || left == w.group(1));
        // G-05: focus and move by side.
        run(w, "focus_above_group");
        QCOMPARE(w.activeGroup(), 0);
        QCOMPARE(QFileInfo(w.currentDocument()->path()).fileName(), QStringLiteral("b.txt"));
        run(w, "move_to_right_group");
        QCOMPARE(names(w.group(0)), QStringList{QStringLiteral("a.txt")});
        QCOMPARE(names(w.group(2)), (QStringList{QStringLiteral("d.txt"), QStringLiteral("b.txt")}));
        QCOMPARE(w.activeGroup(), 2);
        // Nothing below: a group is made there.
        run(w, "move_to_below_group");
        QCOMPARE(w.groupCount(), 4);
        QCOMPARE(names(w.group(2)), QStringList{QStringLiteral("d.txt")});
        QCOMPARE(names(w.group(3)), QStringList{QStringLiteral("b.txt")});
        QCOMPARE(w.activeGroup(), 3);
        // G-06: equal sizes.
        auto* root = qobject_cast<QSplitter*>(grid->widget());
        root->setSizes({900, 300});
        run(w, "equalize_groups");
        QVERIFY2(std::abs(root->sizes()[0] - root->sizes()[1]) <= 2, qPrintable(QString::number(root->sizes()[0])));
        // Enlarging the group takes from its neighbour in its column.
        auto* column = qobject_cast<QSplitter*>(w.group(3)->parentWidget());
        QVERIFY(column && column != root);
        run(w, "grow_group");
        const QList<int> grown = column->sizes();
        QVERIFY(grown[1] > grown[0]);
        run(w, "shrink_group");
        QVERIFY(column->sizes()[1] < grown[1]);
        // Maximize: only the current group is shown, until asked again or another is focused.
        run(w, "toggle_maximize_group");
        QVERIFY(w.group(3)->isVisible());
        QVERIFY(!w.group(0)->isVisible());
        QVERIFY(!w.group(2)->isVisible());
        // Esc in the document shows them all again (a shortcut: where the window can be active).
        if (w.isActiveWindow()) {
            QTest::keyClick(w.currentDocument()->editor(), Qt::Key_Escape);
            for (int i = 0; i < 4; ++i) QVERIFY(w.group(i)->isVisible());
            run(w, "toggle_maximize_group");
        }
        run(w, "toggle_maximize_group");
        for (int i = 0; i < 4; ++i) QVERIFY(w.group(i)->isVisible());
        run(w, "toggle_maximize_group");
        run(w, "focus_group_1");
        QVERIFY(w.group(3)->isVisible());
        QVERIFY(!w.grid()->maximized());
        // G-07: Close Group closes its files and the group.
        run(w, "focus_group_4");
        run(w, "close_group");
        QCOMPARE(w.groupCount(), 3);
        QCOMPARE(w.documents().size(), 3);
        QCOMPARE(w.activeGroup(), 0);  // the group used before it
        // G-08: the layouts. Single gathers every file in one group.
        run(w, "layout_grid");
        QCOMPARE(w.groupCount(), 4);
        QCOMPARE(w.group(3)->count(), 0);
        run(w, "layout_three_columns");
        QCOMPARE(w.groupCount(), 3);
        run(w, "layout_column_and_rows");
        QCOMPARE(w.groupCount(), 3);
        run(w, "layout_single");
        QCOMPARE(w.groupCount(), 1);
        QCOMPARE(w.documents().size(), 3);
        QCOMPARE(w.group(0)->count(), 3);
    }

    void sessionKeepsANestedGrid() {
        SessionStore store(dir_.filePath(QStringLiteral("session-%1").arg(count_)));
        {
            MainWindow w;
            w.setSession(&store);
            QVERIFY(w.openFile(file("a.txt")));
            QVERIFY(w.openFile(file("b.txt")));
            QVERIFY(w.openFile(file("c.txt")));
            run(w, "move_to_right_group");  // c
            run(w, "focus_group_1");
            run(w, "move_to_below_group");  // b, under a
            run(w, "split_right");  // a view of b, at its right: between it and c
            QVERIFY(store.save(&w, true));
        }
        const auto saved = store.load();
        QVERIFY(saved);
        MainWindow w;
        w.restoreWorkspace(saved->workspace);
        w.restoreSession(saved->tabs, saved->current);
        QCOMPARE(w.groupCount(), 4);
        QCOMPARE(names(w.group(0)), QStringList{QStringLiteral("a.txt")});
        QCOMPARE(names(w.group(1)), QStringList{QStringLiteral("b.txt")});
        QCOMPARE(names(w.group(2)), QStringList{QStringLiteral("b.txt")});
        QCOMPARE(names(w.group(3)), QStringList{QStringLiteral("c.txt")});
        QCOMPARE(w.activeGroup(), 2);
        QVERIFY(qobject_cast<DocumentTab*>(w.group(2)->widget(0))->isView());
        QCOMPARE(qobject_cast<DocumentTab*>(w.group(2)->widget(0))->document(), w.group(1)->widget(0));
        QCOMPARE(w.documents().size(), 3);
        QCOMPARE(w.grid()->neighbour(w.group(1), GroupGrid::Side::Up), w.group(0));

        // A session of version 1.0, with "layout" instead of "grid": two columns.
        const QString old = dir_.filePath(QStringLiteral("old-session-%1").arg(count_));
        QVERIFY(QDir().mkpath(old));
        const QJsonObject tab{{QStringLiteral("path"), file("a.txt")}, {QStringLiteral("group"), 1}};
        const QJsonObject window{{QStringLiteral("workspace"), QJsonObject{{QStringLiteral("layout"), 1}}},
                                 {QStringLiteral("tabs"), QJsonArray{tab}},
                                 {QStringLiteral("current"), 0}};
        const QJsonObject json{{QStringLiteral("version"), 1}, {QStringLiteral("windows"), QJsonArray{window}}};
        QVERIFY(writeFile(old + QStringLiteral("/session.json"), QJsonDocument(json).toJson()));
        const auto migrated = SessionStore(old).load();
        QVERIFY(migrated);
        QCOMPARE(migrated->workspace.grid, GroupGrid::columns(2));
        MainWindow w2;
        w2.restoreWorkspace(migrated->workspace);
        w2.restoreSession(migrated->tabs, migrated->current);
        QCOMPARE(w2.groupCount(), 2);
        QCOMPARE(names(w2.group(1)), QStringList{QStringLiteral("a.txt")});
    }

    void sameDocumentInTwoGroups() {
        MainWindow w;
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(writeFile(file("a.txt"), "one\ntwo\nthree\n"));
        QVERIFY(w.openFile(file("a.txt")));
        DocumentTab* doc = w.currentDocument();
        doc->editor()->send(SCI_GOTOLINE, 2);
        // G-02, G-03: Split Right shows the document in a new group too, at the same place.
        run(w, "split_right");
        QCOMPARE(w.groupCount(), 2);
        DocumentTab* view = w.currentDocument();
        QVERIFY(view != doc);
        QVERIFY(view->isView());
        QCOMPARE(view->document(), doc);
        QCOMPARE(view->caretLine(), 3);
        // G-14: the style sheet frames the current group apart, when there are several.
        QVERIFY(w.group(1)->property("activeGroup").toBool());
        QVERIFY(!w.group(0)->property("activeGroup").toBool());
        QCOMPARE(w.documents().size(), 1);
        QCOMPARE(w.allTabs().size(), 2);
        // One text and one undo history; a caret each.
        view->editor()->send(SCI_GOTOLINE, 0);
        doc->editor()->send(SCI_GOTOLINE, 1);
        QTest::keyClicks(view->editor(), QStringLiteral("X"));
        QCOMPARE(doc->content(), QByteArray("Xone\ntwo\nthree\n"));
        QCOMPARE(doc->caretLine(), 2);
        QVERIFY(doc->isModified());
        QVERIFY(view->isModified());
        QVERIFY(w.group(0)->tabText(0).endsWith(QStringLiteral("●")));
        QVERIFY(w.group(1)->tabText(0).endsWith(QStringLiteral("●")));
        doc->editor()->send(SCI_UNDO);
        QCOMPARE(view->content(), QByteArray("one\ntwo\nthree\n"));
        // Saving from the view saves the document.
        QTest::keyClicks(view->editor(), QStringLiteral("Y"));
        QVERIFY(w.save(view));
        QVERIFY(!doc->isModified());
        QVERIFY(!view->isModified());
        QFile saved(file("a.txt"));
        QVERIFY(saved.open(QIODevice::ReadOnly));
        QCOMPARE(saved.readAll(), QByteArray("Yone\ntwo\nthree\n"));
        // Reloading the document gives the view the new text.
        QVERIFY(writeFile(file("a.txt"), "new\n"));
        QCOMPARE(doc->reload(), DocumentTab::LoadResult::Ok);
        QCOMPARE(view->content(), QByteArray("new\n"));
        view->editor()->send(SCI_GOTOPOS, 0);
        QTest::keyClicks(view->editor(), QStringLiteral("Z"));
        QCOMPARE(doc->content(), QByteArray("Znew\n"));
        // Closing one of the two asks nothing: the document is still open in the other. Here the
        // document's own tab closes: it takes the view's place.
        QVERIFY(w.closeTab(doc));
        QCOMPARE(w.groupCount(), 1);
        QVERIFY(!w.group(0)->property("activeGroup").toBool());
        QCOMPARE(w.allTabs().size(), 1);
        QCOMPARE(w.currentDocument(), doc);
        QVERIFY(!doc->isView());
        QVERIFY(doc->isModified());
        QVERIFY(doc->views().isEmpty());
        // Closing a view leaves the document as it is.
        run(w, "split_down");
        view = w.currentDocument();
        QVERIFY(view->isView());
        QVERIFY(w.closeTab(view));
        QCOMPARE(w.allTabs().size(), 1);
        QVERIFY(doc->isModified());
        // A group shows a document once: moving it where its view is shows that one tab.
        run(w, "split_right");
        QCOMPARE(w.groupCount(), 2);
        run(w, "focus_group_1");
        run(w, "move_to_group_2");
        QCOMPARE(w.groupCount(), 1);
        QCOMPARE(w.allTabs(), QList<DocumentTab*>{doc});
        // A Markdown document in the Markdown view is shown once: Split moves it instead.
        QVERIFY(writeFile(file("m.md"), "# Title\n"));
        QVERIFY(w.openFile(file("m.md")));
        DocumentTab* md = w.currentDocument();
        QVERIFY(md->isMarkdownView());
        run(w, "split_right");
        QCOMPARE(w.groupCount(), 2);
        QVERIFY(md->views().isEmpty());
        QCOMPARE(names(w.group(0)), QStringList{QStringLiteral("a.txt")});
        QCOMPARE(names(w.group(1)), QStringList{QStringLiteral("m.md")});
        // Discard the edits without asking.
        doc->editor()->send(SCI_SETSAVEPOINT);
    }

    // TT-01..03: names are never cut short; the tabs that do not fit are hidden and listed in a
    // panel that the button at the end of the bar opens, where they can be reordered and dragged
    // back to the bar.
    void tabsThatDoNotFit() {
        MainWindow w;
        w.resize(900, 500);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QStringList names;
        for (int i = 0; i < 20; ++i) {
            names << QStringLiteral("document-%1-with-a-long-name.txt").arg(i, 2, 10, QLatin1Char('0'));
            QVERIFY(writeFile(files_ + u'/' + names.last()));
            QVERIFY(w.openFile(files_ + u'/' + names.last()));
        }
        auto* group = qobject_cast<TabGroup*>(w.group(0));
        QVERIFY(group);
        QApplication::processEvents();
        QTabBar* bar = group->tabBar();
        QCOMPARE(bar->elideMode(), Qt::ElideNone);
        auto visible = [&] {
            QList<int> shown;
            for (int i = 0; i < group->count(); ++i)
                if (bar->isTabVisible(i)) shown << i;
            return shown;
        };
        auto check = [&] {
            const QList<int> shown = visible();
            QVERIFY(!shown.isEmpty());
            QCOMPARE(shown.last() - shown.first() + 1, shown.size());  // one run
            QVERIFY(shown.contains(group->currentIndex()));
            QCOMPARE(shown.size() + group->hiddenTabs().size(), group->count());
            for (int i : shown) {
                QVERIFY2(!bar->tabRect(i).isEmpty(), qPrintable(QString::number(i)));  // laid out, not stale
                QVERIFY2(bar->tabRect(i).left() >= 0, qPrintable(QString::number(i)));  // not scrolled off
                QVERIFY2(bar->tabRect(i).right() <= bar->width(), qPrintable(QString::number(i)));
            }
            QVERIFY(group->overflowButton()->isVisible());
            QCOMPARE(group->overflowButton()->text(), QString::number(group->hiddenTabs().size()));
        };
        check();
        QVERIFY(visible().contains(19));  // the last opened, current
        QVERIFY(!visible().contains(0));
        QCOMPARE(group->overflowButton()->toolTip(), QStringLiteral("Tabs that do not fit: %1").arg(group->hiddenTabs().size()));

        // Going to a hidden tab shows it.
        group->setCurrentIndex(0);
        QApplication::processEvents();
        check();
        QVERIFY(visible().contains(0));

        // The panel lists the hidden ones; a click shows one.
        group->showOverflow();
        QVERIFY(group->overflowShown());
        QListWidget* list = group->overflowList();
        const QList<int> hidden = group->hiddenTabs();
        QCOMPARE(list->count(), hidden.size());
        for (int row = 0; row < list->count(); ++row)
            QCOMPARE(list->item(row)->text(), group->tabText(hidden[row]));
        QWidget* chosen = group->widget(hidden.last());
        // A real click, through the window (as the system delivers it), not to the list alone.
        const QRect row = list->visualItemRect(list->item(list->count() - 1));
        const QPoint inWindow = list->viewport()->mapTo(&w, row.center());
        QTest::mouseClick(w.windowHandle(), Qt::LeftButton, {}, inWindow);
        QApplication::processEvents();
        QVERIFY(!group->overflowShown());
        QCOMPARE(group->currentWidget(), chosen);
        check();
        // Drawn as one more tab, right after the last one shown.
        const QRect last = bar->tabRect(visible().last());
        QCOMPARE(group->overflowButton()->geometry().left(), bar->geometry().left() + last.right() + 1);
        QCOMPARE(group->overflowButton()->height(), bar->height());
        // A click elsewhere closes the panel.
        group->showOverflow();
        QVERIFY(group->overflowShown());
        QTest::mouseClick(w.windowHandle(), Qt::LeftButton, {}, group->currentWidget()->mapTo(&w, QPoint(50, 80)));
        QApplication::processEvents();
        QVERIFY(!group->overflowShown());

        // Reordered in the panel: the hidden tabs swap places.
        group->setCurrentIndex(0);
        QApplication::processEvents();
        group->showOverflow();
        const QList<int> before = group->hiddenTabs();
        QWidget* a = group->widget(before[0]);
        QWidget* b = group->widget(before[1]);
        QVERIFY(list->model()->moveRow(QModelIndex(), 0, QModelIndex(), 2));  // the first after the second
        QApplication::processEvents();
        QApplication::processEvents();
        QCOMPARE(group->indexOf(b), before[0]);
        QCOMPARE(group->indexOf(a), before[1]);

        // Dragged from the panel to the bar: it goes where it is dropped, current.
        group->showOverflow();
        const QList<int> shown = visible();
        QWidget* moving = group->widget(group->hiddenTabs().last());
        QMimeData mime;
        mime.setData(TabGroup::kTabMime, QByteArray::number(quintptr(moving)));
        QCOMPARE(group->draggedTab(&mime), moving);
        const QRect target = bar->tabRect(shown.first());
        const QPoint dropAt(target.left() + 2, target.center().y());
        QDragEnterEvent enter(dropAt, Qt::CopyAction | Qt::MoveAction, &mime, Qt::LeftButton, {});
        QCoreApplication::sendEvent(bar, &enter);
        QVERIFY(enter.isAccepted());  // the bar takes it
        QDropEvent drop(QPointF(dropAt), Qt::CopyAction | Qt::MoveAction, &mime, Qt::LeftButton, {});
        QCoreApplication::sendEvent(bar, &drop);
        QApplication::processEvents();
        QCOMPARE(group->currentWidget(), moving);
        QCOMPARE(group->indexOf(moving), shown.first());  // before the tab it was dropped on
        QVERIFY(!group->overflowShown());
        check();
        // Another group's tab is not taken.
        QMimeData other;
        other.setData(TabGroup::kTabMime, QByteArray::number(quintptr(&w)));
        QVERIFY(!group->draggedTab(&other));

        // With tabs closed until the rest fit, every tab shows and the button goes. (Closing,
        // not widening: a window is never wider than the screen, which CI's is not much.)
        while (group->count() > 2) QVERIFY(w.closeTab(qobject_cast<DocumentTab*>(group->widget(0))));
        QApplication::processEvents();
        QApplication::processEvents();
        QVERIFY(group->hiddenTabs().isEmpty());
        QVERIFY(!group->overflowButton()->isVisible());
    }

    void draggingTabs() {
        MainWindow w;
        w.resize(1200, 800);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(w.openFile(file("a.txt")));
        QVERIFY(w.openFile(file("b.txt")));
        GroupGrid* grid = w.grid();
        QTabWidget* first = w.group(0);
        const QRect r(first->mapTo(grid->widget(), QPoint(0, 0)), first->size());
        const int bar = first->tabBar()->height();
        // G-04: where a drop goes. The middle and the tabs: into the group; near an edge: beside.
        auto at = [&](int x, int y) { return grid->dropAt(QPoint(x, y)); };
        QCOMPARE(at(r.center().x(), r.center().y()).group, first);
        QVERIFY(!at(r.center().x(), r.center().y()).side);
        QVERIFY(!at(r.center().x(), r.top() + bar / 2).side);
        QCOMPARE(at(r.right() - 5, r.center().y()).side, std::optional(GroupGrid::Side::Right));
        QCOMPARE(at(r.left() + 5, r.center().y()).side, std::optional(GroupGrid::Side::Left));
        QCOMPARE(at(r.center().x(), r.top() + bar + 4).side, std::optional(GroupGrid::Side::Up));
        QCOMPARE(at(r.center().x(), r.bottom() - 5).side, std::optional(GroupGrid::Side::Down));
        QVERIFY(!at(-10, -10).group);
        const GroupGrid::Drop right{first, GroupGrid::Side::Right};
        QCOMPARE(grid->dropArea(right), r.adjusted(r.width() / 2, 0, 0, 0));
        // Dropping a tab beside its group moves it to a new group there.
        DocumentTab* a = qobject_cast<DocumentTab*>(first->widget(0));
        DocumentTab* b = qobject_cast<DocumentTab*>(first->widget(1));
        w.dropTab(b, right, false);
        QCOMPARE(w.groupCount(), 2);
        QCOMPARE(names(w.group(1)), QStringList{QStringLiteral("b.txt")});
        // Alone in its group, beside or into it: nothing changes.
        w.dropTab(b, {w.group(1), GroupGrid::Side::Down}, false);
        w.dropTab(b, {w.group(1), std::nullopt}, false);
        QCOMPARE(w.groupCount(), 2);
        // Copying shows the document in the other group too (G-03), once.
        w.dropTab(a, {w.group(1), std::nullopt}, true);
        QCOMPARE(names(w.group(0)), QStringList{QStringLiteral("a.txt")});
        QCOMPARE(names(w.group(1)), (QStringList{QStringLiteral("b.txt"), QStringLiteral("a.txt")}));
        QVERIFY(qobject_cast<DocumentTab*>(w.group(1)->widget(1))->isView());
        w.dropTab(a, {w.group(1), std::nullopt}, true);
        QCOMPARE(w.group(1)->count(), 2);
        // Into another group: it moves there.
        w.dropTab(b, {w.group(0), std::nullopt}, false);
        QCOMPARE(names(w.group(0)), (QStringList{QStringLiteral("a.txt"), QStringLiteral("b.txt")}));
        QCOMPARE(names(w.group(1)), QStringList{QStringLiteral("a.txt")});
    }

    // G-12: Compare With… puts the other file at the right; the two scroll together.
    void compareWith() {
        QByteArray one;
        QByteArray two;
        for (int i = 0; i < 300; ++i) {
            one += "one " + QByteArray::number(i) + '\n';
            two += "two " + QByteArray::number(i) + '\n';
        }
        QVERIFY(writeFile(file("left.txt"), one));
        QVERIFY(writeFile(file("right.txt"), two));
        MainWindow w;
        w.resize(1000, 500);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(w.openFile(file("left.txt")));
        DocumentTab* left = w.currentDocument();
        QVERIFY(w.compareWith(file("right.txt")));
        QCOMPARE(w.groupCount(), 2);
        DocumentTab* right = w.currentDocument();
        QCOMPARE(QFileInfo(right->path()).fileName(), QStringLiteral("right.txt"));
        QCOMPARE(w.groupOf(right), w.group(1));
        left->editor()->send(SCI_SETFIRSTVISIBLELINE, 120);
        QTRY_COMPARE(right->editor()->send(SCI_GETFIRSTVISIBLELINE), sptr_t(120));
        right->editor()->send(SCI_SETFIRSTVISIBLELINE, 40);
        QTRY_COMPARE(left->editor()->send(SCI_GETFIRSTVISIBLELINE), sptr_t(40));
    }

    // G-10: the Markdown preview beside the document, read-only, following what is typed;
    // it goes with the document.
    void previewToTheSide() {
        QVERIFY(writeFile(file("notes.md"), "# Title\n\nFirst paragraph.\n"));
        MainWindow w;
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(w.openFile(file("notes.md")));
        DocumentTab* doc = w.currentDocument();
        w.commands().action(QStringLiteral("markdown_preview_side"))->trigger();
        QCOMPARE(w.groupCount(), 2);
        auto* preview = qobject_cast<DocumentTab*>(w.group(1)->currentWidget());
        QVERIFY(preview && preview->isPreview());
        QVERIFY(preview->isMarkdownView());
        QVERIFY(preview->markdownView()->isReadOnly());
        QCOMPARE(w.currentDocument(), doc);  // the focus stays in the document
        QVERIFY(w.group(1)->tabText(0).startsWith(QStringLiteral("Preview: notes.md")));
        // Typing in the document: the preview follows.
        QTextCursor cursor = doc->markdownView()->textCursor();
        cursor.movePosition(QTextCursor::End);
        doc->markdownView()->setTextCursor(cursor);
        QTest::keyClicks(doc->markdownView(), QStringLiteral(" More."));
        QTRY_VERIFY(preview->content().contains("More."));
        // Asked again: the same preview, not a second one.
        w.commands().action(QStringLiteral("focus_group_1"))->trigger();
        w.commands().action(QStringLiteral("markdown_preview_side"))->trigger();
        QCOMPARE(w.group(1)->count(), 1);
        // Closing the document closes its preview.
        doc->markdownView()->document()->setModified(false);
        QVERIFY(w.closeTab(doc));
        QCOMPARE(w.groupCount(), 1);
        for (DocumentTab* tab : w.allTabs()) QVERIFY(!tab->isPreview());
    }

    // The Markdown views' fonts warm up in the background: done before the application goes.
    void cleanupTestCase() { plumamd::MarkdownView::waitForBackgroundWork(); }

    // G-13: the lines only one side of a comparison has are tinted, and follow the edits.
    void compareMarksDifferences() {
        QVERIFY(writeFile(file("old.txt"), "same\nold line\nsame too\n"));
        QVERIFY(writeFile(file("new.txt"), "same\nnew line\nadded\nsame too\n"));
        MainWindow w;
        QVERIFY(w.openFile(file("old.txt")));
        DocumentTab* left = w.currentDocument();
        QVERIFY(w.compareWith(file("new.txt")));
        DocumentTab* right = w.currentDocument();
        auto marked = [](DocumentTab* tab, int marker) {
            QList<int> lines;
            for (sptr_t l = tab->editor()->send(SCI_MARKERNEXT, 0, 1 << marker); l >= 0;
                 l = tab->editor()->send(SCI_MARKERNEXT, l + 1, 1 << marker))
                lines << int(l);
            return lines;
        };
        QCOMPARE(marked(left, EditorView::kCompareRemoved), QList<int>{1});
        QCOMPARE(marked(right, EditorView::kCompareAdded), (QList<int>{1, 2}));
        // Made the same: no tint left.
        right->editor()->setContent("same\nold line\nsame too\n");
        QTRY_VERIFY(marked(right, EditorView::kCompareAdded).isEmpty() && marked(left, EditorView::kCompareRemoved).isEmpty());
        // Closing one side ends the comparison: the other's tint goes.
        right->editor()->setContent("same\nchanged\n");
        QTRY_VERIFY(!marked(left, EditorView::kCompareRemoved).isEmpty());
        right->editor()->send(SCI_SETSAVEPOINT);
        QVERIFY(w.closeTab(right));
        QVERIFY(marked(left, EditorView::kCompareRemoved).isEmpty());
    }

private:
    QTemporaryDir dir_;
    QString files_;
    int count_ = 0;
};

QTEST_MAIN(TestSplitView)
#include "tst_splitview.moc"

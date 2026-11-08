// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD
//
// U-05: two groups of tabs, side by side or one above the other. Files move between them, the
// group with the focus is the current one, closing a layout merges the tabs, and the session
// brings the groups back.

#include <QAction>
#include <QDir>
#include <QFile>
#include <QSplitter>
#include <QTabBar>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>

#include "app/SessionStore.h"
#include "app/SettingsStore.h"
#include "ui/DocumentTab.h"
#include "ui/MainWindow.h"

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
        QCOMPARE(w.groupLayout(), MainWindow::GroupLayout::Columns);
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
        // Closing the last tab of a group: the other group's document becomes current.
        QVERIFY(w.closeTab(w.currentDocument()));
        QCOMPARE(w.group(1)->count(), 0);
        QCOMPARE(w.activeGroup(), 0);
        QCOMPARE(QFileInfo(w.currentDocument()->path()).fileName(), QStringLiteral("a.txt"));
        // Moving the only file away leaves the group empty, not a new document.
        run(w, "move_to_group_2");
        QCOMPARE(w.group(0)->count(), 0);
        QCOMPARE(w.documents().size(), 1);
        // The last document of the window: an empty one takes its place.
        QVERIFY(w.closeTab(w.currentDocument()));
        QCOMPARE(w.documents().size(), 1);
        QVERIFY(w.currentDocument()->isUntitled());
        // Two files with the same name in different groups show their folders.
        QVERIFY(w.openFile(files_ + QStringLiteral("/one/same.txt")));
        QVERIFY(w.openFile(files_ + QStringLiteral("/two/same.txt")));
        run(w, "move_to_group_1");
        QCOMPARE(w.groupOf(w.currentDocument()), w.group(0));
        QStringList titles;
        for (int g = 0; g < 2; ++g)
            for (int i = 0; i < w.group(g)->count(); ++i) titles << w.group(g)->tabText(i);
        QVERIFY2(titles.filter(QStringLiteral("same.txt — one")).size() == 1, qPrintable(titles.join(u'|')));
        QVERIFY2(titles.filter(QStringLiteral("same.txt — two")).size() == 1, qPrintable(titles.join(u'|')));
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
        QCOMPARE(saved->workspace.layout, MainWindow::GroupLayout::Rows);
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

private:
    QTemporaryDir dir_;
    QString files_;
    int count_ = 0;
};

QTEST_MAIN(TestSplitView)
#include "tst_splitview.moc"

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD
//
// B-03: Goto Anything (Cmd/Ctrl+P) finds the folder's files and the open documents by typing
// part of their path, opens them at a line with "name:line", and answers each key press in
// under 50 ms with 50 000 files.

#include <QAction>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QLineEdit>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>

#include <Scintilla.h>

#include "app/SettingsStore.h"
#include "editor/EditorView.h"
#include "search/FileIndexer.h"
#include "ui/DocumentTab.h"
#include "ui/MainWindow.h"
#include "ui/QuickPanel.h"

namespace {

bool writeFile(const QString& path, const QByteArray& bytes = "x\n") {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
}

QStringList texts(const QuickPanel* panel) {
    QStringList out;
    for (const QuickPanel::Item& item : panel->shown()) out << item.text;
    return out;
}

double benchFactor() {
#if defined(__SANITIZE_ADDRESS__)
    return 20;
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
    return 20;
#endif
#endif
    const double f = qEnvironmentVariable("PLUMAMD_BENCH_FACTOR").toDouble();
    return f > 0 ? f : 1;
}

}  // namespace

class TestGotoAnything : public QObject {
    Q_OBJECT

private slots:
    void init() {
        QVERIFY(dir_.isValid());
        root_ = dir_.filePath(QStringLiteral("project-%1").arg(++count_));
        QByteArray lines;
        for (int i = 1; i <= 50; ++i) lines += "line " + QByteArray::number(i) + "\n";
        QVERIFY(writeFile(root_ + QStringLiteral("/src/main.cpp"), lines));
        QVERIFY(writeFile(root_ + QStringLiteral("/src/mainwindow.h")));
        QVERIFY(writeFile(root_ + QStringLiteral("/src/ui/SideBar.cpp")));
        QVERIFY(writeFile(root_ + QStringLiteral("/tests/smoke_main.py")));
        QVERIFY(writeFile(root_ + QStringLiteral("/README.md")));
        QVERIFY(writeFile(root_ + QStringLiteral("/build.log")));
        QVERIFY(writeFile(root_ + QStringLiteral("/.gitignore"), "*.log\n"));
        SettingsStore::setUserPathForTesting(dir_.filePath(QStringLiteral("config-%1/settings.jsonc").arg(count_)));
    }

    void findsAndOpensFiles() {
        MainWindow w;
        QVERIFY(w.openFolder(root_));
        QTRY_VERIFY(w.fileIndex()->generation() > 0);
        w.commands().action(QStringLiteral("goto_anything"))->trigger();
        QuickPanel* panel = w.gotoAnything();
        QVERIFY(panel && panel->isOpen());
        // Every file of the index (what .gitignore ignores is left out).
        QCOMPARE(panel->shown().size(), 6);
        QVERIFY(!texts(panel).contains(QStringLiteral("build.log")));
        // The file name counts more than its folders.
        QTest::keyClicks(panel->field(), QStringLiteral("main"));
        QCOMPARE(texts(panel).mid(0, 2), (QStringList{QStringLiteral("src/main.cpp"), QStringLiteral("src/mainwindow.h")}));
        QVERIFY(texts(panel).contains(QStringLiteral("tests/smoke_main.py")));
        panel->field()->clear();
        QTest::keyClicks(panel->field(), QStringLiteral("sbc"));
        QCOMPARE(texts(panel).value(0), QStringLiteral("src/ui/SideBar.cpp"));
        QTest::keyClick(panel->field(), Qt::Key_Return);
        QVERIFY(!panel->isOpen());
        QCOMPARE(w.currentDocument()->path(), root_ + QStringLiteral("/src/ui/SideBar.cpp"));
    }

    void lineSuffix() {
        MainWindow w;
        QVERIFY(w.openFolder(root_));
        QTRY_VERIFY(w.fileIndex()->generation() > 0);
        // "name:line" opens the file at that line.
        w.showGotoAnything();
        QTest::keyClicks(w.gotoAnything()->field(), QStringLiteral("main.cpp:20"));
        QCOMPARE(w.gotoAnything()->query(), QStringLiteral("main.cpp"));
        QCOMPARE(texts(w.gotoAnything()).value(0), QStringLiteral("src/main.cpp"));
        QTest::keyClick(w.gotoAnything()->field(), Qt::Key_Return);
        DocumentTab* tab = w.currentDocument();
        QCOMPARE(QFileInfo(tab->path()).fileName(), QStringLiteral("main.cpp"));
        QCOMPARE(tab->caretLine(), 20);
        // ":line" goes to that line of the current document.
        w.showGotoAnything();
        QTest::keyClicks(w.gotoAnything()->field(), QStringLiteral(":7"));
        QTest::keyClick(w.gotoAnything()->field(), Qt::Key_Return);
        QCOMPARE(w.currentDocument(), tab);
        QCOMPARE(tab->caretLine(), 7);
        // "name:line:column".
        w.showGotoAnything();
        QTest::keyClicks(w.gotoAnything()->field(), QStringLiteral("src/main.c:3:4"));
        QTest::keyClick(w.gotoAnything()->field(), Qt::Key_Return);
        QCOMPARE(tab->caretLine(), 3);
        QCOMPARE(tab->editor()->send(SCI_GETCOLUMN, tab->editor()->send(SCI_GETCURRENTPOS)), 3);
        // Nothing matches: nothing happens.
        w.showGotoAnything();
        QTest::keyClicks(w.gotoAnything()->field(), QStringLiteral("zzzz:9"));
        QVERIFY(w.gotoAnything()->shown().isEmpty());
        QTest::keyClick(w.gotoAnything()->field(), Qt::Key_Return);
        QCOMPARE(w.currentDocument(), tab);
        QCOMPARE(tab->caretLine(), 3);
    }

    // Open documents come first, marked as open, also those outside the folder; without a
    // folder there are only those.
    void openDocuments() {
        const QString outside = dir_.filePath(QStringLiteral("outside-%1/notes.txt").arg(count_));
        QVERIFY(writeFile(outside));
        MainWindow w;
        QVERIFY(w.openFile(outside));
        w.showGotoAnything();
        QCOMPARE(w.gotoAnything()->shown().size(), 1);
        QCOMPARE(w.gotoAnything()->shown().first().detail, QStringLiteral("open"));
        QVERIFY(w.gotoAnything()->shown().first().text.endsWith(QStringLiteral("notes.txt")));
        w.gotoAnything()->close();

        QVERIFY(w.openFolder(root_));
        QVERIFY(w.openFile(root_ + QStringLiteral("/README.md")));
        QTRY_VERIFY(w.fileIndex()->generation() > 0);
        w.showGotoAnything();
        const QList<QuickPanel::Item> shown = w.gotoAnything()->shown();
        QCOMPARE(shown.size(), 7);  // README.md once
        QCOMPARE(shown[0].detail, QStringLiteral("open"));
        QCOMPARE(shown[1].detail, QStringLiteral("open"));
        QVERIFY(QStringList({shown[0].text, shown[1].text}).contains(QStringLiteral("README.md")));
        QCOMPARE(std::count_if(shown.cbegin(), shown.cend(), [](const QuickPanel::Item& i) { return i.text == QLatin1String("README.md"); }), 1);
    }

    // A file that appears while it is open shows up.
    void followsTheListing() {
        MainWindow w;
        QVERIFY(w.openFolder(root_));
        QTRY_VERIFY(w.fileIndex()->generation() > 0);
        w.showGotoAnything();
        QTRY_VERIFY(!w.fileIndex()->isScanning());  // opening it lists the folder again
        QTest::keyClicks(w.gotoAnything()->field(), QStringLiteral("fresh"));
        QVERIFY(w.gotoAnything()->shown().isEmpty());
        QVERIFY(writeFile(root_ + QStringLiteral("/fresh.txt")));
        w.fileIndex()->refresh();
        QTRY_COMPARE(texts(w.gotoAnything()), QStringList{QStringLiteral("fresh.txt")});
        QVERIFY(w.gotoAnything()->isOpen());
    }

    // Roadmap: under 50 ms per key press with 50 000 files.
    void fiftyThousandFiles() {
        QWidget window;
        window.resize(900, 700);
        QuickPanel panel(&window);
        panel.setLineSuffix(true);
        QList<QuickPanel::Item> items;
        static const char* const kNames[] = {"main", "window", "view", "model", "parser", "layout", "buffer",
                                             "search", "index", "theme", "settings", "panel"};
        static const char* const kExts[] = {"cpp", "h", "py", "md", "json"};
        for (int i = 0; i < 50000; ++i) {
            const QString path = QStringLiteral("module%1/component%2/%3_%4.%5")
                                     .arg(i / 2500)
                                     .arg((i / 100) % 25)
                                     .arg(QLatin1String(kNames[i % 12]))
                                     .arg(i)
                                     .arg(QLatin1String(kExts[i % 5]));
            items.append({path, QString(), i, 0, int(path.lastIndexOf(u'/') + 1)});
        }
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QElapsedTimer timer;
        timer.start();
        panel.open(items, QString());
        const qint64 openMs = timer.elapsed();
        qint64 worst = 0;
        QString worstAt;
        auto type = [&](const QString& keys) {
            for (const QChar c : keys) {
                timer.restart();
                QTest::keyClick(panel.field(), c.toLatin1());
                const qint64 ms = timer.elapsed();
                if (ms > worst) {
                    worst = ms;
                    worstAt = panel.field()->text();
                }
            }
        };
        type(QStringLiteral("mod3comp12parser"));
        QVERIFY(!panel.shown().isEmpty());
        QVERIFY(panel.shown().first().text.startsWith(QStringLiteral("module3/component12/parser_")));
        panel.field()->clear();
        type(QStringLiteral("set.json"));
        QVERIFY(!panel.shown().isEmpty());
        QVERIFY(panel.shown().first().text.contains(QStringLiteral("settings_")));
        // Deleting goes back to wider results.
        for (int i = 0; i < 6; ++i) {
            timer.restart();
            QTest::keyClick(panel.field(), Qt::Key_Backspace);
            worst = std::max(worst, timer.elapsed());
        }
        qInfo("Opened with 50000 files in %lld ms; worst key press %lld ms (at \"%s\")", openMs, worst, qPrintable(worstAt));
        QVERIFY2(worst < 50 * benchFactor(), qPrintable(QStringLiteral("%1 ms at \"%2\"").arg(worst).arg(worstAt)));
    }

private:
    QTemporaryDir dir_;
    QString root_;
    int count_ = 0;
};

QTEST_MAIN(TestGotoAnything)
#include "tst_gotoanything.moc"

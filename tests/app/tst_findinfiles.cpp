// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// B-05: Find in Files. The "Where" filters, the matches (line, column, long lines, CRLF,
// UTF-8), binary and large files skipped, the match limit and cancelling; the panel under the
// documents, opening results and F4; and the first results in under a second with 50 000 files.

#include <QAction>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QTreeWidget>

#include <Scintilla.h>
#include <QLineEdit>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QApplication>
#include <QTest>

#include <limits>
#include <QTimer>
#include <QTreeWidget>

#include "BenchFactor.h"
#include "app/SettingsStore.h"
#include "editor/TextTarget.h"
#include "search/FileIndexer.h"
#include "search/FindInFiles.h"
#include "ui/DocumentTab.h"
#include "ui/FindInFilesPanel.h"
#include "ui/SideBar.h"
#include "editor/EditorView.h"
#include "ui/MainWindow.h"
#include "ui/QuickPanel.h"

using plumacode::FileMatches;
using plumacode::FindInFiles;
using plumacode::FindInFilesRequest;
using plumacode::PathFilter;

Q_DECLARE_METATYPE(QList<plumacode::FileMatches>)

namespace {

QByteArray readFile(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

bool writeFile(const QString& path, const QByteArray& bytes) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
}

// Runs a search to the end and returns its results by file, in order.
struct Outcome {
    QList<FileMatches> files;
    int searched = 0;
    int matches = 0;
    bool complete = false;
};

Outcome run(const FindInFilesRequest& request) {
    FindInFiles finder;
    Outcome out;
    bool done = false;
    QObject::connect(&finder, &FindInFiles::found, [&](const QList<FileMatches>& files) { out.files += files; });
    QObject::connect(&finder, &FindInFiles::finished, [&](int searched, int matches, bool complete) {
        out.searched = searched;
        out.matches = matches;
        out.complete = complete;
        done = true;
    });
    if (!finder.start(request)) return out;
    if (!QTest::qWaitFor([&] { return done; }, 30000)) qWarning("search did not finish");
    std::sort(out.files.begin(), out.files.end(), [](const FileMatches& a, const FileMatches& b) { return a.order < b.order; });
    return out;
}

}  // namespace

class TestFindInFiles : public QObject {
    Q_OBJECT

private slots:
    void init() {
        QVERIFY(dir_.isValid());
        root_ = dir_.filePath(QStringLiteral("project-%1").arg(++count_));
        SettingsStore::setUserPathForTesting(dir_.filePath(QStringLiteral("config-%1/settings.jsonc").arg(count_)));
    }

    void whereFilters_data() {
        QTest::addColumn<QString>("where");
        QTest::addColumn<QString>("path");
        QTest::addColumn<bool>("accepted");
        QTest::newRow("empty") << QString() << "src/a.cpp" << true;
        QTest::newRow("include") << "*.cpp, *.h" << "src/a.h" << true;
        QTest::newRow("include miss") << "*.cpp, *.h" << "src/a.py" << false;
        QTest::newRow("exclude") << "-*.min.js" << "web/app.min.js" << false;
        QTest::newRow("exclude other") << "-*.min.js" << "web/app.js" << true;
        QTest::newRow("folder") << "-build/" << "out/build/gen.cpp" << false;
        QTest::newRow("folder not file") << "-build/" << "src/build" << true;
        QTest::newRow("anchored folder") << "-src/gen/" << "src/gen/x.c" << false;
        QTest::newRow("anchored elsewhere") << "-src/gen/" << "lib/src/gen/x.c" << true;
        QTest::newRow("include folder") << "tests/" << "tests/app/t.cpp" << true;
        QTest::newRow("include folder miss") << "tests/" << "src/t.cpp" << false;
        QTest::newRow("both") << "*.cpp, -tests/" << "tests/t.cpp" << false;
        QTest::newRow("path glob") << "src/*.cpp" << "src/a.cpp" << true;
        QTest::newRow("path glob deeper") << "src/*.cpp" << "src/ui/a.cpp" << false;
        QTest::newRow("spaces") << "  *.md ,  - notes/ " << "docs/a.md" << true;
    }

    void whereFilters() {
        QFETCH(QString, where);
        QFETCH(QString, path);
        QFETCH(bool, accepted);
        QCOMPARE(PathFilter(where).accepts(path), accepted);
    }

    void matchesWithLinesAndColumns() {
        QVERIFY(writeFile(root_ + QStringLiteral("/a.txt"), "first line\n  needle here\nno\nneedle and needle\n"));
        QVERIFY(writeFile(root_ + QStringLiteral("/b.txt"), "windows\r\nline with needle\r\n"));
        QVERIFY(writeFile(root_ + QStringLiteral("/c.txt"), "nothing\n"));
        QVERIFY(writeFile(root_ + QStringLiteral("/d.txt"), "ünïcödé needle\n"));
        QByteArray binary("needle\0\0\0binary", 16);
        QVERIFY(writeFile(root_ + QStringLiteral("/e.bin"), binary));
        QByteArray longLine(5000, 'x');
        longLine.insert(3000, "needle");
        QVERIFY(writeFile(root_ + QStringLiteral("/f.txt"), longLine));
        FindInFilesRequest request;
        request.root = root_;
        request.files = {QStringLiteral("a.txt"), QStringLiteral("b.txt"), QStringLiteral("c.txt"),
                         QStringLiteral("d.txt"), QStringLiteral("e.bin"), QStringLiteral("f.txt"), QStringLiteral("gone.txt")};
        request.pattern = QStringLiteral("needle");
        const Outcome out = run(request);
        QVERIFY(out.complete);
        QCOMPARE(out.searched, 5);  // not the binary file, nor the missing one
        QCOMPARE(out.matches, 6);
        QCOMPARE(out.files.size(), 4);
        const FileMatches& a = out.files[0];
        QCOMPARE(a.path, QStringLiteral("a.txt"));
        QCOMPARE(a.matches.size(), 3);
        QCOMPARE(a.matches[0].line, 2);
        QCOMPARE(a.matches[0].text, QStringLiteral("needle here"));  // without the indentation
        QCOMPARE(a.matches[0].start, 0);
        QCOMPARE(a.matches[0].column, 2);  // in the file's line
        QCOMPARE(a.matches[0].bytes, 6);
        QCOMPARE(a.matches[2].line, 4);
        QCOMPARE(a.matches[2].start, 11);
        // CRLF: no "\r" in the text.
        QCOMPARE(out.files[1].matches[0].text, QStringLiteral("line with needle"));
        QCOMPARE(out.files[1].matches[0].line, 2);
        // UTF-8: the column is in bytes, the start in characters.
        const plumacode::LineMatch& u = out.files[2].matches[0];
        QCOMPARE(u.text.mid(u.start, u.length), QStringLiteral("needle"));
        QCOMPARE(u.start, 8);
        QCOMPARE(u.column, qsizetype(QByteArray("ünïcödé ").size()));
        // A long line is cut around the match.
        const plumacode::LineMatch& l = out.files[3].matches[0];
        QVERIFY(l.text.size() < 300);
        QVERIFY(l.text.startsWith(QStringLiteral("…")));
        QVERIFY(l.text.endsWith(QStringLiteral("…")));
        QCOMPARE(l.text.mid(l.start, l.length), QStringLiteral("needle"));
        QCOMPARE(l.column, 3000);
    }

    void optionsAndErrors() {
        QVERIFY(writeFile(root_ + QStringLiteral("/a.txt"), "Foo foo food\nfoo_bar\n"));
        FindInFilesRequest request;
        request.root = root_;
        request.files = {QStringLiteral("a.txt")};
        request.pattern = QStringLiteral("foo");
        QCOMPARE(run(request).matches, 4);
        request.options.matchCase = true;
        QCOMPARE(run(request).matches, 3);
        request.options.wholeWord = true;
        QCOMPARE(run(request).matches, 1);
        request.options = {true, false, false};
        request.pattern = QStringLiteral("fo+d|bar$");
        QCOMPARE(run(request).matches, 2);
        // Invalid or empty patterns are refused.
        FindInFiles finder;
        QString error;
        request.pattern = QStringLiteral("(unclosed");
        QVERIFY(!finder.start(request, &error));
        QVERIFY(!error.isEmpty());
        request.pattern.clear();
        QVERIFY(!finder.start(request, &error));
        // A file over the size limit is skipped.
        request.pattern = QStringLiteral("foo");
        request.options = {};
        request.maxFileSize = 5;
        QCOMPARE(run(request).searched, 0);
    }

    void limitAndCancel() {
        QByteArray many;
        for (int i = 0; i < 300; ++i) many += "hit\n";
        QStringList files;
        for (int i = 0; i < 100; ++i) {
            const QString name = QStringLiteral("f%1.txt").arg(i);
            QVERIFY(writeFile(root_ + u'/' + name, many));
            files << name;
        }
        FindInFilesRequest request;
        request.root = root_;
        request.files = files;
        request.pattern = QStringLiteral("hit");
        request.maxMatches = 1000;
        const Outcome limited = run(request);
        QVERIFY(!limited.complete);
        int total = 0;
        for (const FileMatches& f : limited.files) total += int(f.matches.size());
        QVERIFY2(total >= 1000 && total < 1000 + 300 * 16, qPrintable(QString::number(total)));
        // Cancelling: finished(complete = false) at once, nothing more afterwards.
        FindInFiles finder;
        QSignalSpy found(&finder, &FindInFiles::found);
        QSignalSpy finished(&finder, &FindInFiles::finished);
        request.maxMatches = 1000000;
        QVERIFY(finder.start(request));
        finder.cancel();
        QCOMPARE(finished.size(), 1);
        QCOMPARE(finished.first().at(2).toBool(), false);
        const qsizetype before = found.size();
        QTest::qWait(200);
        QCOMPARE(found.size(), before);
        QCOMPARE(finished.size(), 1);
        // A new search replaces a running one.
        QVERIFY(finder.start(request));
        request.pattern = QStringLiteral("nothing");
        QVERIFY(finder.start(request));
        QTRY_VERIFY(!finder.isRunning());
        QCOMPARE(finished.last().at(1).toInt(), 0);
    }

    void panelInTheWindow() {
        QVERIFY(writeFile(root_ + QStringLiteral("/src/main.cpp"), "int main() {\n    return run();\n}\n"));
        QVERIFY(writeFile(root_ + QStringLiteral("/src/run.cpp"), "int run() { return 0; }\n// run again\n"));
        QVERIFY(writeFile(root_ + QStringLiteral("/build/gen.cpp"), "run\n"));
        QVERIFY(writeFile(root_ + QStringLiteral("/notes.md"), "how to run it\n"));
        QVERIFY(writeFile(root_ + QStringLiteral("/.gitignore"), "build/\n"));
        MainWindow w;
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        // Without a folder there is nothing to search.
        w.commands().action(QStringLiteral("show_find_in_files"))->trigger();
        FindInFilesPanel* panel = w.findInFilesPanel();
        QVERIFY(panel->isVisible());
        panel->findField()->setText(QStringLiteral("run"));
        QVERIFY(!panel->search());
        QVERIFY(panel->status().contains(QStringLiteral("folder")));

        // Opening the folder: the search waits for its files.
        QVERIFY(w.openFolder(root_));
        QVERIFY(panel->search());
        QTRY_VERIFY(!panel->isSearching() && panel->status().contains(QStringLiteral("match")));
        QCOMPARE(panel->matchCount(), 4);  // build/ is ignored
        QTreeWidget* results = panel->results();
        QCOMPARE(results->topLevelItemCount(), 3);
        QVERIFY(results->topLevelItem(0)->text(0).startsWith(QStringLiteral("notes.md")));
        QVERIFY(results->topLevelItem(1)->text(0).startsWith(QStringLiteral("src/main.cpp")));
        // Where.
        panel->whereField()->setText(QStringLiteral("*.cpp"));
        QTest::keyClick(panel->whereField(), Qt::Key_Return);
        QTRY_VERIFY(!panel->isSearching());
        QCOMPARE(panel->matchCount(), 3);
        // A click opens the file with the match selected.
        QTreeWidgetItem* second = results->topLevelItem(1)->child(0);  // run.cpp, line 1: "int run()"
        QTest::mouseClick(results->viewport(), Qt::LeftButton, {}, results->visualItemRect(second).center());
        DocumentTab* tab = w.currentDocument();
        QCOMPARE(tab->path(), root_ + QStringLiteral("/src/run.cpp"));
        plumacode::TextRange sel = tab->textTarget()->selection();
        QCOMPARE(sel.start, 4);
        QCOMPARE(sel.end, 7);
        // F4: the next result, then around to the first.
        w.commands().action(QStringLiteral("next_result"))->trigger();
        sel = w.currentDocument()->textTarget()->selection();
        QCOMPARE(w.currentDocument()->caretLine(), 2);
        QCOMPARE(sel.end - sel.start, 3);
        w.commands().action(QStringLiteral("next_result"))->trigger();
        QCOMPARE(QFileInfo(w.currentDocument()->path()).fileName(), QStringLiteral("main.cpp"));
        w.commands().action(QStringLiteral("prev_result"))->trigger();
        QCOMPARE(QFileInfo(w.currentDocument()->path()).fileName(), QStringLiteral("run.cpp"));
        QCOMPARE(w.currentDocument()->caretLine(), 2);
        // The selection becomes what to find; Esc goes back to the document, the view stays in
        // the side bar (B-21).
        w.commands().action(QStringLiteral("show_find_in_files"))->trigger();
        QCOMPARE(panel->findField()->text(), QStringLiteral("run"));
        QTRY_VERIFY(panel->findField()->hasFocus() || !w.isActiveWindow());
        QTest::keyClick(panel->findField(), Qt::Key_Escape);
        QVERIFY(panel->isVisible());
        QTRY_VERIFY(w.currentDocument()->hasFocus() || w.currentDocument()->isAncestorOf(QApplication::focusWidget()) || !w.isActiveWindow());
        // An invalid expression says so.
        panel->open();
        panel->setOptions({true, false, false});
        panel->findField()->setText(QStringLiteral("("));
        QVERIFY(!panel->search());
        QVERIFY(panel->status().startsWith(QStringLiteral("Invalid")));
    }

    // B-21: Find in Files is a view of the side bar, beside the folder's; B-22: Replace, in an
    // open document (with undo) and on disk, every match after asking, one file, or one match.
    void searchViewAndReplace() {
        QVERIFY(writeFile(root_ + QStringLiteral("/a.txt"), "old one\nold two\n"));
        QVERIFY(writeFile(root_ + QStringLiteral("/b.txt"), "keep\r\nold three\r\n"));
        QVERIFY(writeFile(root_ + QStringLiteral("/c.txt"), "old four old five\n"));
        MainWindow w;
        w.resize(1000, 600);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(w.openFolder(root_));
        QVERIFY(w.openFile(root_ + QStringLiteral("/a.txt")));
        DocumentTab* a = w.currentDocument();
        QTRY_VERIFY(!a->isLoading());

        w.commands().action(QStringLiteral("show_find_in_files"))->trigger();
        FindInFilesPanel* panel = w.findInFilesPanel();
        QWidget* side = w.findChild<QWidget*>(QStringLiteral("sidePanel"));
        QVERIFY(side && side->isVisible() && side->isAncestorOf(panel) && panel->isVisible());
        QVERIFY(!w.sideBar()->isVisible());  // the folder's view is behind
        w.commands().action(QStringLiteral("reveal_in_side_bar"))->trigger();
        QVERIFY(w.sideBar()->isVisible() && !panel->isVisible());
        w.commands().action(QStringLiteral("show_find_in_files"))->trigger();
        QVERIFY(panel->isVisible());

        panel->setOptions({true, false, false});
        panel->findField()->setText(QStringLiteral("old (\\w+)"));
        panel->replaceField()->setText(QStringLiteral("new-$1"));
        QVERIFY(panel->search());
        QTRY_VERIFY2(!panel->isSearching() && panel->matchCount() == 5, qPrintable(panel->status()));
        // Asks first.
        QTest::keyClick(panel->findField(), Qt::Key_Return, Qt::ControlModifier | Qt::AltModifier);
        QVERIFY(panel->isAskingToReplace());

        // One match: the second of c.txt.
        QTreeWidget* results = panel->results();
        QTreeWidgetItem* c = nullptr;
        for (int i = 0; i < results->topLevelItemCount(); ++i)
            if (results->topLevelItem(i)->text(0).startsWith(QStringLiteral("c.txt"))) c = results->topLevelItem(i);
        QVERIFY(c && c->childCount() == 2);
        QCOMPARE(panel->replaceMatch(c->child(1)), 1);
        QCOMPARE(readFile(root_ + QStringLiteral("/c.txt")), QByteArray("old four new-five\n"));
        QTRY_VERIFY(!panel->isSearching() && panel->matchCount() == 4);
        QVERIFY(panel->status().startsWith(QStringLiteral("Replaced 1 match")));

        // The rest: the open document in its editor, the others on disk (CRLF kept).
        QCOMPARE(panel->replaceAll(), 4);
        QCOMPARE(QByteArray(a->textTarget()->text()), QByteArray("new-one\nnew-two\n"));
        QVERIFY(!a->isModified());  // it had nothing unsaved: saved with the change
        QCOMPARE(readFile(root_ + QStringLiteral("/a.txt")), QByteArray("new-one\nnew-two\n"));
        QCOMPARE(readFile(root_ + QStringLiteral("/b.txt")), QByteArray("keep\r\nnew-three\r\n"));
        QCOMPARE(readFile(root_ + QStringLiteral("/c.txt")), QByteArray("new-four new-five\n"));
        QTRY_VERIFY(!panel->isSearching());
        QCOMPARE(panel->matchCount(), 0);
        a->editor()->send(SCI_UNDO);  // one step, in the editor
        QCOMPARE(QByteArray(a->textTarget()->text()), QByteArray("old one\nold two\n"));

    }

    // B-23: filters on the results, one after another as `grep -v | grep -v`; Replace All
    // changes only what they leave.
    void filtersOnTheResults() {
        QVERIFY(QDir().mkpath(root_ + QStringLiteral("/src/components/autocomplete")));
        QVERIFY(writeFile(root_ + QStringLiteral("/src/app.ts"),
                          "set(\"autocomplete\", true)\nimport A from \"components/autocomplete\"\nautocomplete: false\n"));
        QVERIFY(writeFile(root_ + QStringLiteral("/src/components/autocomplete/index.ts"), "export const autocomplete = 1\n"));
        MainWindow w;
        w.resize(1000, 600);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(w.openFolder(root_));
        w.commands().action(QStringLiteral("show_find_in_files"))->trigger();
        FindInFilesPanel* panel = w.findInFilesPanel();
        panel->findField()->setText(QStringLiteral("autocomplete"));
        QVERIFY(panel->search());
        QTRY_VERIFY2(!panel->isSearching() && panel->matchCount() == 4, qPrintable(panel->status()));
        QCOMPARE(panel->visibleCount(), 4);

        // Typed in the filter field, Enter: one stage, then the next on what is left.
        QTest::keyClicks(panel->filterField(), QStringLiteral("\"autocomplete\", true"));
        QTest::keyClick(panel->filterField(), Qt::Key_Return);
        QVERIFY(panel->filterField()->text().isEmpty());
        QCOMPARE(panel->filters().size(), 1);
        QCOMPARE(panel->visibleCount(), 3);
        QCOMPARE(panel->leftOutBy(0), 1);
        QVERIFY(panel->addFilter(QStringLiteral("components/autocomplete")));
        QCOMPARE(panel->visibleCount(), 2);
        QCOMPARE(panel->leftOutBy(1), 1);
        QVERIFY2(panel->status().contains(QStringLiteral("(2 filtered out)")), qPrintable(panel->status()));
        // A path: the folder's file goes, and its row.
        QVERIFY(panel->addFilter(QStringLiteral("path:src/components/")));
        QCOMPARE(panel->visibleCount(), 1);
        QTreeWidget* results = panel->results();
        int shownFiles = 0;
        for (int i = 0; i < results->topLevelItemCount(); ++i) shownFiles += results->topLevelItem(i)->isHidden() ? 0 : 1;
        QCOMPARE(shownFiles, 1);
        // Off, it lets everything through again; on, it filters again.
        panel->setFilterEnabled(0, false);
        QCOMPARE(panel->visibleCount(), 2);
        panel->setFilterEnabled(0, true);
        QCOMPARE(panel->visibleCount(), 1);
        // Edited from its menu: in the field, Enter changes it in its place; Esc leaves it.
        panel->editFilter(1);
        QCOMPARE(panel->filterField()->text(), QStringLiteral("components/autocomplete"));
        panel->filterField()->setText(QStringLiteral("import A"));
        QTest::keyClick(panel->filterField(), Qt::Key_Return);
        QCOMPARE(panel->editingFilter(), -1);
        QCOMPARE(panel->filters().size(), 3);
        QCOMPARE(panel->filters()[1].text, QStringLiteral("import A"));
        QCOMPARE(panel->visibleCount(), 1);
        QVERIFY(panel->filterField()->text().isEmpty());
        panel->editFilter(1);
        panel->filterField()->setText(QStringLiteral("something else"));
        QTest::keyClick(panel->filterField(), Qt::Key_Escape);
        QCOMPARE(panel->filters()[1].text, QStringLiteral("import A"));
        QVERIFY(panel->isVisible() && panel->filterField()->text().isEmpty());
        QVERIFY(!panel->addFilter(QStringLiteral("/(/")));  // not valid: said, not added
        QVERIFY(panel->status().startsWith(QStringLiteral("Invalid filter")));
        QCOMPARE(panel->filters().size(), 3);

        // Next result goes only through what is shown.
        QVERIFY(panel->showResult(1));
        QCOMPARE(results->currentItem()->text(0), QStringLiteral("autocomplete: false"));
        QVERIFY(panel->showResult(1));  // the only one: itself again
        QCOMPARE(results->currentItem()->text(0), QStringLiteral("autocomplete: false"));

        // Replace All: only the line left.
        panel->replaceField()->setText(QStringLiteral("suggest"));
        panel->askToReplace();
        QVERIFY(panel->isAskingToReplace());
        QCOMPARE(panel->replaceAll(), 1);
        QCOMPARE(readFile(root_ + QStringLiteral("/src/app.ts")),
                 QByteArray("set(\"autocomplete\", true)\nimport A from \"components/autocomplete\"\nsuggest: false\n"));
        QCOMPARE(readFile(root_ + QStringLiteral("/src/components/autocomplete/index.ts")),
                 QByteArray("export const autocomplete = 1\n"));
        // The filters stay for the next search.
        QTRY_VERIFY(!panel->isSearching());
        QCOMPARE(panel->filters().size(), 3);
        QCOMPARE(panel->matchCount(), 3);
        QCOMPARE(panel->visibleCount(), 0);
        panel->clearFilters();
        QCOMPARE(panel->visibleCount(), 3);
    }

    // Roadmap: the first results in under a second with 50 000 files.
    void fiftyThousandFiles() {
        const int folders = 500;
        const int perFolder = 100;
        QStringList files;
        QElapsedTimer timer;
        timer.start();
        const QByteArray body = "#include <vector>\n\nint compute(int x) {\n    return x * 2;\n}\n";
        for (int d = 0; d < folders; ++d) {
            const QString folder = QStringLiteral("module%1/sub%2/").arg(d / 20).arg(d % 20);
            QVERIFY(QDir().mkpath(root_ + u'/' + folder));
            for (int f = 0; f < perFolder; ++f) {
                const QString name = folder + QStringLiteral("file%1.cpp").arg(f);
                QFile file(root_ + u'/' + name);
                QVERIFY(file.open(QIODevice::WriteOnly));
                file.write(body);
                if ((d * perFolder + f) % 997 == 0) file.write("// TODO: needle\n");
                files << name;
            }
        }
        qInfo("Created %d files in %lld ms", folders * perFolder, timer.elapsed());
        FindInFiles finder;
        qint64 first = -1;
        bool done = false;
        int matches = 0;
        connect(&finder, &FindInFiles::found, this, [&](const QList<FileMatches>& found) {
            if (first < 0) first = timer.elapsed();
            for (const FileMatches& f : found) matches += int(f.matches.size());
        });
        connect(&finder, &FindInFiles::finished, this, [&] { done = true; });
        FindInFilesRequest request;
        request.root = root_;
        request.files = files;
        request.pattern = QStringLiteral("needle");
        timer.restart();
        QVERIFY(finder.start(request));
        QVERIFY(QTest::qWaitFor([&] { return done; }, 60000));
        const qint64 total = timer.elapsed();
        qInfo("First results after %lld ms, all %d matches after %lld ms", first, matches, total);
        QCOMPARE(matches, (folders * perFolder + 996) / 997);
        QVERIFY2(first >= 0 && first < 1000 * benchFactor(), qPrintable(QStringLiteral("%1 ms").arg(first)));

        // The same folder in a window: the interface never stalls while it is listed, and Goto
        // Anything opens and answers each key press quickly.
        MainWindow w;
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QElapsedTimer gap;
        qint64 worstGap = 0;
        QTimer ticker;
        ticker.setInterval(5);
        QElapsedTimer sinceOpen;
        QList<std::pair<qint64, qint64>> gaps;  // (when, how long), for the report
        connect(&ticker, &QTimer::timeout, this, [&] {
            const qint64 g = gap.restart();
            if (g > 30) gaps.append({sinceOpen.elapsed() - g, g});
            worstGap = std::max(worstGap, g);
        });
        timer.restart();
        QVERIFY(w.openFolder(root_));
        const qint64 folderMs = timer.elapsed();
        sinceOpen.start();
        connect(w.fileIndex(), &plumacode::FileIndexer::listed, this,
                [&] { qInfo("Listed after %lld ms", sinceOpen.elapsed()); }, Qt::SingleShotConnection);
        gap.start();
        ticker.start();
        QTRY_VERIFY_WITH_TIMEOUT(w.fileIndex()->generation() > 0, 20000);
        QTest::qWait(100);
        ticker.stop();
        QCOMPARE(w.fileIndex()->files().size(), folders * perFolder);
        timer.restart();
        w.showGotoAnything();
        const qint64 openMs = timer.elapsed();
        QCOMPARE(w.gotoAnything()->shown().size(), QuickPanel::maxShown());
        // The best of three runs: the files were just created, and on Windows the virus scanner
        // reads them now, competing for the processor (the panel alone is measured in
        // tst_gotoanything). A slow filter is slow in all three.
        qint64 worstKey = std::numeric_limits<qint64>::max();
        for (int run = 0; run < 3; ++run) {
            w.gotoAnything()->field()->clear();
            qint64 worstThisRun = 0;
            for (const QChar c : QStringLiteral("mod7sub3file42")) {
                timer.restart();
                QTest::keyClick(w.gotoAnything()->field(), c.toLatin1());
                worstThisRun = std::max(worstThisRun, timer.elapsed());
            }
            worstKey = std::min(worstKey, worstThisRun);
        }
        QVERIFY(w.gotoAnything()->shown().value(0).text.startsWith(QStringLiteral("module7/sub3/file42")));
        qInfo("Window: folder opened in %lld ms, longest stall while listing %lld ms; Goto Anything opened in %lld ms, "
              "worst key press %lld ms", folderMs, worstGap, openMs, worstKey);
        for (const auto& [when, length] : gaps) qInfo("Stall of %lld ms at %lld ms", length, when);
        QVERIFY2(folderMs < 500 * benchFactor(), qPrintable(QStringLiteral("folder opened in %1 ms").arg(folderMs)));
        QVERIFY2(worstGap < 100 * benchFactor(), qPrintable(QStringLiteral("stalled %1 ms").arg(worstGap)));
        QVERIFY2(openMs < 100 * benchFactor(), qPrintable(QStringLiteral("opened in %1 ms").arg(openMs)));
        QVERIFY2(worstKey < 50 * benchFactor(), qPrintable(QStringLiteral("key press %1 ms").arg(worstKey)));
    }

private:
    QTemporaryDir dir_;
    QString root_;
    int count_ = 0;
};

QTEST_MAIN(TestFindInFiles)
#include "tst_findinfiles.moc"

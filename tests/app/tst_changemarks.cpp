// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// DG-01 to DG-14: the change marks in the margin. Outside git, against the file as saved; in
// a repository, against the index, with libgit2 or the system's git; none for a file git does
// not follow; the repository's changes (git add) move them; every view of the document shows
// them; F-keys go from change to change; a document over the size limit, or a git that cannot
// run, says why.

#include <QAction>
#include <QTreeView>
#include <QAbstractItemModel>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QScrollBar>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QTest>

#include <Scintilla.h>

#include "app/GitBase.h"
#include "app/SettingsStore.h"
#include "editor/EditorView.h"
#include "ui/ChangeMarkers.h"
#include "ui/DocumentTab.h"
#include "ui/InfoBar.h"
#include "ui/MainWindow.h"
#include "ui/SideBar.h"

namespace {

constexpr int kTimeout = 10000;

bool writeFile(const QString& path, const QByteArray& bytes) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
}

// The marks on each line, as "a" (added), "m" (modified), "d" (deleted here) or "".
QStringList marks(EditorView* editor) {
    QStringList out;
    for (sptr_t line = 0; line < editor->send(SCI_GETLINECOUNT); ++line) {
        const sptr_t bits = editor->send(SCI_MARKERGET, line);
        QString m;
        if (bits & (1 << EditorView::kChangeAdded)) m += u'a';
        if (bits & (1 << EditorView::kChangeModified)) m += u'm';
        if (bits & (1 << EditorView::kChangeDeleted)) m += u'd';
        out << m;
    }
    return out;
}

void replaceLine(DocumentTab* tab, int line, const char* text) {
    EditorView* e = tab->editor();
    e->send(SCI_SETTARGETRANGE, e->send(SCI_POSITIONFROMLINE, line), e->send(SCI_GETLINEENDPOSITION, line));
    e->send(SCI_REPLACETARGET, sptr_t(qstrlen(text)), reinterpret_cast<sptr_t>(text));
}

}  // namespace

class TestChangeMarks : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(dir_.isValid());
        ChangeMarkers::setDelay(0);
    }

    void init() {
        ++count_;
        root_ = dir_.filePath(QStringLiteral("case-%1").arg(count_));
        settings_ = root_ + QStringLiteral("/config/settings.jsonc");
        QVERIFY(writeFile(settings_, "{}"));
        SettingsStore::setUserPathForTesting(settings_);
    }

    // Outside git: against the file as saved; saving clears the marks.
    void againstTheSavedFile() {
        const QString file = root_ + QStringLiteral("/plain/a.txt");
        QVERIFY(writeFile(file, "one\ntwo\nthree\n"));
        MainWindow w;
        QVERIFY(w.openFile(file));
        DocumentTab* tab = w.currentDocument();
        QTRY_COMPARE_WITH_TIMEOUT(tab->changeMarkers()->base(), ChangeMarkers::Base::Saved, kTimeout);
        QCOMPARE(marks(tab->editor()).join(u','), QStringLiteral(",,,"));
        replaceLine(tab, 1, "TWO");
        QTRY_COMPARE_WITH_TIMEOUT(marks(tab->editor()).join(u','), QStringLiteral(",m,,"), kTimeout);
        tab->editor()->send(SCI_DOCUMENTEND);
        tab->editor()->send(SCI_REPLACESEL, 0, reinterpret_cast<sptr_t>("four\n"));
        QTRY_COMPARE_WITH_TIMEOUT(marks(tab->editor()).join(u','), QStringLiteral(",m,,a,"), kTimeout);
        QVERIFY(tab->editor()->send(SCI_GETMARGINWIDTHN, 1) > 0);
        // The views of the document show them too (G-03).
        w.commands().action(QStringLiteral("split_right"))->trigger();
        DocumentTab* view = w.currentDocument();
        QVERIFY(view->isView());
        QCOMPARE(marks(view->editor()).join(u','), QStringLiteral(",m,,a,"));
        QVERIFY(view->editor()->send(SCI_GETMARGINWIDTHN, 1) > 0);
        // DG-04: from change to change, and around.
        view->editor()->send(SCI_GOTOLINE, 0);
        w.commands().action(QStringLiteral("next_change"))->trigger();
        QCOMPARE(view->caretLine(), 2);
        w.commands().action(QStringLiteral("next_change"))->trigger();
        QCOMPARE(view->caretLine(), 4);
        w.commands().action(QStringLiteral("next_change"))->trigger();
        QCOMPARE(view->caretLine(), 2);
        w.commands().action(QStringLiteral("prev_change"))->trigger();
        QCOMPARE(view->caretLine(), 4);
        // DG-09: what changed at a line, for screen readers.
        QCOMPARE(tab->changeMarkers()->describe(1), QStringLiteral("1 line modified"));
        // Saved: no changes left.
        QVERIFY(w.save(tab));
        QTRY_COMPARE_WITH_TIMEOUT(marks(tab->editor()).join(u','), QStringLiteral(",,,,"), kTimeout);
        // Deleting a line marks where it was.
        tab->editor()->send(SCI_GOTOLINE, 1);
        tab->editor()->send(SCI_LINEDELETE);
        QTRY_COMPARE_WITH_TIMEOUT(marks(tab->editor()).join(u','), QStringLiteral(",d,,"), kTimeout);
        tab->editor()->send(SCI_SETSAVEPOINT);
    }

    // In a repository: against the index; git add moves the marks; a file git does not follow
    // has none. With libgit2, then with the system's git.
    void againstGit_data() {
        QTest::addColumn<QString>("backend");
        QTest::newRow("builtin") << QStringLiteral("builtin");
        QTest::newRow("system") << QStringLiteral("system");
    }

    void againstGit() {
        QFETCH(QString, backend);
        const QString git = QStandardPaths::findExecutable(QStringLiteral("git"));
        if (git.isEmpty()) QSKIP("git is not installed");
        const QString repo = root_ + QStringLiteral("/repo");
        QVERIFY(writeFile(repo + QStringLiteral("/src/main.c"), "int a;\nint b;\nint c;\n"));
        QVERIFY(writeFile(repo + QStringLiteral("/new.txt"), "untracked\n"));
        auto run = [&](const QStringList& args) {
            QProcess p;
            p.setWorkingDirectory(repo);
            p.start(git, QStringList{QStringLiteral("-c"), QStringLiteral("user.name=t"), QStringLiteral("-c"),
                                     QStringLiteral("user.email=t@example.com")} + args);
            return p.waitForFinished(20000) && p.exitCode() == 0;
        };
        QVERIFY(run({QStringLiteral("init"), QStringLiteral("-q")}));
        QVERIFY(run({QStringLiteral("add"), QStringLiteral("src/main.c")}));
        QVERIFY(run({QStringLiteral("commit"), QStringLiteral("-q"), QStringLiteral("-m"), QStringLiteral("first")}));
        // The file differs from the index already: marks as soon as it opens.
        QVERIFY(writeFile(repo + QStringLiteral("/src/main.c"), "int a;\nint B;\nint c;\nint d;\n"));
        QVERIFY(writeFile(settings_, QStringLiteral(R"({"git": "%1"})").arg(backend).toUtf8()));
        MainWindow w;
        QVERIFY(w.openFile(repo + QStringLiteral("/src/main.c")));
        DocumentTab* tab = w.currentDocument();
        QTRY_COMPARE_WITH_TIMEOUT(tab->changeMarkers()->base(), ChangeMarkers::Base::Git, kTimeout);
        QTRY_COMPARE_WITH_TIMEOUT(marks(tab->editor()).join(u','), QStringLiteral(",m,,a,"), kTimeout);
        // git add: the index has the file as it is; no marks.
        QVERIFY(run({QStringLiteral("add"), QStringLiteral("src/main.c")}));
        QTRY_COMPARE_WITH_TIMEOUT(marks(tab->editor()).join(u','), QStringLiteral(",,,,"), kTimeout);
        // A file git does not follow: no marks, even when edited.
        QVERIFY(w.openFile(repo + QStringLiteral("/new.txt")));
        DocumentTab* untracked = w.currentDocument();
        QTRY_VERIFY_WITH_TIMEOUT(untracked->changeMarkers()->base() == ChangeMarkers::Base::None &&
                                     untracked->changeMarkers()->note().isEmpty(), kTimeout);
        replaceLine(untracked, 0, "edited");
        QTest::qWait(100);
        QCOMPARE(marks(untracked->editor()).join(u','), QStringLiteral(","));
        untracked->editor()->send(SCI_SETSAVEPOINT);
    }

    // DG-14: a system git that cannot run: against the saved file, and the reason is told.
    void gitThatCannotRun() {
        const QString file = root_ + QStringLiteral("/plain/a.txt");
        QVERIFY(writeFile(file, "one\n"));
        QVERIFY(writeFile(settings_, R"({"git": "system", "gitPath": "/nonexistent/git"})"));
        MainWindow w;
        QVERIFY(w.openFile(file));
        ChangeMarkers* changes = w.currentDocument()->changeMarkers();
        QTRY_COMPARE_WITH_TIMEOUT(changes->base(), ChangeMarkers::Base::Saved, kTimeout);
        QTRY_VERIFY_WITH_TIMEOUT(changes->note().contains(QStringLiteral("/nonexistent/git")), kTimeout);
    }

    // DG-07, DG-10: over the size limit, or turned off, no marks.
    void limitsAndOff() {
        const QString file = root_ + QStringLiteral("/big.txt");
        QByteArray big;
        while (big.size() < 1200 * 1024) big += "a line of text in a large file\n";
        QVERIFY(writeFile(file, big));
        QVERIFY(writeFile(settings_, R"({"gutterDiffMaxSize": 1})"));
        MainWindow w;
        QVERIFY(w.openFile(file));
        DocumentTab* tab = w.currentDocument();
        QTRY_VERIFY_WITH_TIMEOUT(tab->changeMarkers()->note().contains(QStringLiteral("gutterDiffMaxSize")), kTimeout);
        QVERIFY(writeFile(settings_, R"({"gutterDiff": false})"));
        w.settings()->reload();
        QTRY_COMPARE_WITH_TIMEOUT(tab->editor()->send(SCI_GETMARGINWIDTHN, 1), sptr_t(0), kTimeout);
        replaceLine(tab, 0, "changed");
        QTest::qWait(100);
        QCOMPARE(tab->changeMarkers()->changes().size(), 0);
        tab->editor()->send(SCI_SETSAVEPOINT);
    }

    // DG-05: the original of a change, under it; Revert puts it back (one undo step); Esc closes.
    void showAndRevert() {
        const QString file = root_ + QStringLiteral("/plain/r.txt");
        QVERIFY(writeFile(file, "one\ntwo\nthree\nfour\n"));
        MainWindow w;
        QVERIFY(w.openFile(file));
        DocumentTab* tab = w.currentDocument();
        EditorView* e = tab->editor();
        QTRY_COMPARE_WITH_TIMEOUT(tab->changeMarkers()->base(), ChangeMarkers::Base::Saved, kTimeout);
        replaceLine(tab, 1, "TWO");
        e->send(SCI_GOTOLINE, 3);
        e->send(SCI_LINEDELETE);  // "four"
        QTRY_COMPARE_WITH_TIMEOUT(marks(e).join(u','), QStringLiteral(",m,,d"), kTimeout);
        e->send(SCI_GOTOLINE, 1);
        w.commands().action(QStringLiteral("show_change"))->trigger();
        auto annotation = [e](sptr_t line) {
            QByteArray text(int(e->send(SCI_ANNOTATIONGETTEXT, line, 0)), '\0');
            e->send(SCI_ANNOTATIONGETTEXT, line, reinterpret_cast<sptr_t>(text.data()));
            return QString::fromUtf8(text);
        };
        QCOMPARE(annotation(1), QStringLiteral("− two"));
        QVERIFY2(tab->infoBar()->text().startsWith(QStringLiteral("Change 1 of 2")), qPrintable(tab->infoBar()->text()));
        // Next: the deleted line, shown under the line before it.
        QVERIFY(tab->infoBar()->trigger(QStringLiteral("Next")));
        QCOMPARE(annotation(1), QString());
        QCOMPARE(annotation(2), QStringLiteral("− four"));
        // Revert puts "four" back; one undo takes it away again.
        QVERIFY(tab->infoBar()->trigger(QStringLiteral("Revert")));
        QCOMPARE(tab->content(), QByteArray("one\nTWO\nthree\nfour\n"));
        QTRY_COMPARE_WITH_TIMEOUT(marks(e).join(u','), QStringLiteral(",m,,,"), kTimeout);
        e->send(SCI_UNDO);
        QCOMPARE(tab->content(), QByteArray("one\nTWO\nthree\n"));
        // Esc closes the change shown.
        e->send(SCI_GOTOLINE, 1);
        w.commands().action(QStringLiteral("show_change"))->trigger();
        QCOMPARE(annotation(1), QStringLiteral("− two"));
        QTest::keyClick(e, Qt::Key_Escape);
        QCOMPARE(annotation(1), QString());
        QVERIFY(tab->infoBar()->isHidden());
        e->send(SCI_SETSAVEPOINT);
    }

    // DG-06: the marks on the scroll bar, at their place in the document.
    void scrollBarMarks() {
        QByteArray text;
        for (int i = 0; i < 400; ++i) text += "line " + QByteArray::number(i) + '\n';
        const QString file = root_ + QStringLiteral("/plain/long.txt");
        QVERIFY(writeFile(file, text));
        // The DOS theme draws the scroll bar itself, always shown (macOS's own bars hide until used).
        QVERIFY(writeFile(settings_, R"({"theme": "dos"})"));
        MainWindow w;
        w.resize(800, 500);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(w.openFile(file));
        DocumentTab* tab = w.currentDocument();
        QTRY_COMPARE_WITH_TIMEOUT(tab->changeMarkers()->base(), ChangeMarkers::Base::Saved, kTimeout);
        replaceLine(tab, 300, "changed");
        QTRY_COMPARE_WITH_TIMEOUT(tab->changeMarkers()->changes().size(), 1, kTimeout);
        QScrollBar* bar = tab->editor()->verticalScrollBar();
        QTRY_VERIFY(bar->isVisible());
        const QColor modified = QColor::fromRgb(w.theme().editor.diffModified);
        auto markAt = [&] {
            const QImage image = bar->grab().toImage();
            for (int y = 0; y < image.height(); ++y)
                if (QColor(image.pixel(image.width() - 2, y)) == modified) return double(y) / image.height();
            return -1.0;
        };
        QTRY_VERIFY(markAt() >= 0);
        QVERIFY2(markAt() > 0.6 && markAt() < 0.85, qPrintable(QString::number(markAt())));  // line 300 of 401
        tab->editor()->send(SCI_SETSAVEPOINT);
    }

    // DG-12: the side bar marks the files git sees changed: M modified, U untracked; a folder
    // with such files is tinted. A commit clears them.
    void treeStatus_data() {
        QTest::addColumn<QString>("backend");
        QTest::newRow("builtin") << QStringLiteral("builtin");
        QTest::newRow("system") << QStringLiteral("system");
    }

    void treeStatus() {
        QFETCH(QString, backend);
        const QString git = QStandardPaths::findExecutable(QStringLiteral("git"));
        if (git.isEmpty()) QSKIP("git is not installed");
        const QString repo = root_ + QStringLiteral("/tree");
        QVERIFY(writeFile(repo + QStringLiteral("/src/main.c"), "int a;\n"));
        QVERIFY(writeFile(repo + QStringLiteral("/same.txt"), "same\n"));
        auto run = [&](const QStringList& args) {
            QProcess p;
            p.setWorkingDirectory(repo);
            p.start(git, QStringList{QStringLiteral("-c"), QStringLiteral("user.name=t"), QStringLiteral("-c"),
                                     QStringLiteral("user.email=t@example.com")} + args);
            return p.waitForFinished(20000) && p.exitCode() == 0;
        };
        QVERIFY(run({QStringLiteral("init"), QStringLiteral("-q")}));
        QVERIFY(run({QStringLiteral("add"), QStringLiteral(".")}));
        QVERIFY(run({QStringLiteral("commit"), QStringLiteral("-q"), QStringLiteral("-m"), QStringLiteral("first")}));
        QVERIFY(writeFile(repo + QStringLiteral("/src/main.c"), "int b;\n"));
        QVERIFY(writeFile(repo + QStringLiteral("/new.txt"), "new\n"));
        QVERIFY(writeFile(settings_, QStringLiteral(R"({"git": "%1"})").arg(backend).toUtf8()));
        MainWindow w;
        QVERIFY(w.openFolder(repo));
        QAbstractItemModel* model = w.sideBar()->tree()->model();
        const QString root = QFileInfo(repo).canonicalFilePath();
        auto shown = [&](const QString& relative) {
            const QModelIndex index = w.sideBar()->indexOf(QFileInfo(repo).canonicalFilePath() + u'/' + relative);
            return index.isValid() ? model->data(index).toString() : QString();
        };
        QTRY_COMPARE_WITH_TIMEOUT(shown(QStringLiteral("new.txt")), QStringLiteral("new.txt  U"), kTimeout);
        QCOMPARE(shown(QStringLiteral("same.txt")), QStringLiteral("same.txt"));
        QVERIFY(model->data(w.sideBar()->indexOf(root + QStringLiteral("/src")), Qt::ForegroundRole).isValid());
        w.sideBar()->reveal(root + QStringLiteral("/src/main.c"));  // lists src
        QTRY_COMPARE_WITH_TIMEOUT(shown(QStringLiteral("src/main.c")), QStringLiteral("main.c  M"), kTimeout);
        // Committed: nothing changed any more.
        QVERIFY(run({QStringLiteral("add"), QStringLiteral(".")}));
        QVERIFY(run({QStringLiteral("commit"), QStringLiteral("-q"), QStringLiteral("-m"), QStringLiteral("second")}));
        QTRY_COMPARE_WITH_TIMEOUT(shown(QStringLiteral("new.txt")), QStringLiteral("new.txt"), kTimeout);
        QCOMPARE(shown(QStringLiteral("src/main.c")), QStringLiteral("main.c"));
    }

    // DG-12: as `git status`, the status keeps in the index that a file whose times changed
    // has the same content, so the next one does not read it again (a tracked image of 1 GB
    // was hashed at each refresh, on every core).
    void statusRefreshesTheIndex() {
        const QString git = QStandardPaths::findExecutable(QStringLiteral("git"));
        if (git.isEmpty()) QSKIP("git is not installed");
        const QString repo = root_ + QStringLiteral("/refresh");
        QVERIFY(writeFile(repo + QStringLiteral("/big.bin"), QByteArray(1 << 20, 'x')));
        auto run = [&](const QStringList& args, QByteArray* out = nullptr) {
            QProcess p;
            p.setWorkingDirectory(repo);
            p.start(git, QStringList{QStringLiteral("-c"), QStringLiteral("user.name=t"), QStringLiteral("-c"),
                                     QStringLiteral("user.email=t@example.com")} + args);
            const bool ok = p.waitForFinished(20000) && p.exitCode() == 0;
            if (out) *out = p.readAllStandardOutput();
            return ok;
        };
        QVERIFY(run({QStringLiteral("init"), QStringLiteral("-q")}));
        QVERIFY(run({QStringLiteral("add"), QStringLiteral(".")}));
        QVERIFY(run({QStringLiteral("commit"), QStringLiteral("-q"), QStringLiteral("-m"), QStringLiteral("first")}));
        // Its times changed, not its content: the index no longer vouches for it.
        QFile file(repo + QStringLiteral("/big.bin"));
        QVERIFY(file.open(QIODevice::ReadWrite));
        QVERIFY(file.setFileTime(QDateTime::currentDateTime().addSecs(-3600), QFileDevice::FileModificationTime));
        file.close();
        QByteArray stale;
        QVERIFY(run({QStringLiteral("diff-files"), QStringLiteral("--name-only")}, &stale));  // does not refresh the index
        QCOMPARE(stale.trimmed(), QByteArray("big.bin"));
        QVERIFY(git::status(repo, git::Backend::Builtin).isEmpty());  // unchanged
        QByteArray after;
        QVERIFY(run({QStringLiteral("diff-files"), QStringLiteral("--name-only")}, &after));
        QCOMPARE(after.trimmed(), QByteArray());  // the index knows now
    }

    // DG-13: the document beside its base, read-only at the left, compared.
    void compareWithTheOriginal() {
        const QString file = root_ + QStringLiteral("/plain/c.txt");
        QVERIFY(writeFile(file, "one\ntwo\nthree\n"));
        MainWindow w;
        QVERIFY(w.openFile(file));
        DocumentTab* tab = w.currentDocument();
        QTRY_COMPARE_WITH_TIMEOUT(tab->changeMarkers()->base(), ChangeMarkers::Base::Saved, kTimeout);
        replaceLine(tab, 1, "TWO");
        w.commands().action(QStringLiteral("compare_with_base"))->trigger();
        QCOMPARE(w.groupCount(), 2);
        auto* original = qobject_cast<DocumentTab*>(w.group(0)->currentWidget());
        QVERIFY(original && original != tab);
        QCOMPARE(original->content(), QByteArray("one\ntwo\nthree\n"));
        QVERIFY(original->editor()->send(SCI_GETREADONLY));
        // Named after its file, also once the titles are updated again (here, as the document
        // stops being modified, and again as it is modified).
        QCOMPARE(w.group(0)->tabText(0), QStringLiteral("c.txt (saved)"));
        tab->editor()->send(SCI_SETSAVEPOINT);
        QTRY_COMPARE(w.group(1)->tabText(w.group(1)->indexOf(tab)), QStringLiteral("c.txt"));
        QCOMPARE(w.group(0)->tabText(0), QStringLiteral("c.txt (saved)"));
        replaceLine(tab, 1, "TWO!");
        QTRY_COMPARE(w.group(1)->tabText(w.group(1)->indexOf(tab)), QStringLiteral("c.txt ●"));
        QVERIFY(original->editor()->send(SCI_MARKERGET, 1) & (1 << EditorView::kCompareRemoved));
        QVERIFY(tab->editor()->send(SCI_MARKERGET, 1) & (1 << EditorView::kCompareAdded));
        QCOMPARE(w.currentDocument(), tab);
        // The tint is painted, not only set: Scintilla draws a line background only for the
        // markers some margin's mask includes.
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto background = [](EditorView* e, int line) {
            const auto y = int(e->send(SCI_POINTYFROMPOSITION, 0, e->send(SCI_POSITIONFROMLINE, line)) +
                               e->send(SCI_TEXTHEIGHT, line) / 2);
            const QImage image = e->viewport()->grab().toImage();
            const qreal ratio = image.devicePixelRatio();
            return QColor(image.pixel(image.width() - int(30 * ratio), int(y * ratio)));
        };
        for (EditorView* e : {original->editor(), tab->editor()}) {
            e->send(SCI_GOTOLINE, 2);  // not the line with the caret, which has its own colour
            QTRY_VERIFY(background(e, 1) != background(e, 0));
        }
        tab->editor()->send(SCI_SETSAVEPOINT);
    }

    // DG-13: asked for while git is still being read (just opened), the comparison waits for it
    // instead of saying there is no version.
    void compareRightAfterOpening() {
        const QString file = root_ + QStringLiteral("/plain/d.txt");
        QVERIFY(writeFile(file, "one\ntwo\nthree\n"));
        MainWindow w;
        QVERIFY(w.openFile(file));
        DocumentTab* tab = w.currentDocument();
        QVERIFY(tab->changeMarkers()->isReadingBase());
        replaceLine(tab, 1, "TWO");
        w.commands().action(QStringLiteral("compare_with_base"))->trigger();
        QTRY_COMPARE_WITH_TIMEOUT(w.groupCount(), 2, kTimeout);
        auto* original = qobject_cast<DocumentTab*>(w.group(0)->currentWidget());
        QVERIFY(original && original != tab);
        QCOMPARE(original->content(), QByteArray("one\ntwo\nthree\n"));
        QCOMPARE(w.currentDocument(), tab);
        tab->editor()->send(SCI_SETSAVEPOINT);
    }

private:
    QTemporaryDir dir_;
    QString root_;
    QString settings_;
    int count_ = 0;
};

QTEST_MAIN(TestChangeMarks)
#include "tst_changemarks.moc"

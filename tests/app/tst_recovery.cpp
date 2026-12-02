// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// NF-05: unsaved work survives a crash. The test runs itself as a child process ("--child"),
// which edits documents and is then killed (SIGKILL / TerminateProcess). A new instance must
// recover every unsaved document exactly, and nothing else.

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#include <Scintilla.h>

#include <cstdio>

#include "BenchFactor.h"
#include "app/RecoveryStore.h"
#include "editor/EditorView.h"
#include "ui/DocumentTab.h"
#include "ui/InfoBar.h"
#include "ui/MainWindow.h"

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
    tab->editor()->send(SCI_DOCUMENTEND);
    tab->editor()->send(SCI_REPLACESEL, 0, reinterpret_cast<sptr_t>(utf8.constData()));
}

int countBackups(const QString& session) {
    return int(QDir(session).entryList({QStringLiteral("*.json")}, QDir::Files).size());
}

class QuietWindow : public MainWindow {
protected:
    Answer askToSave(DocumentTab*) override { return Answer::Discard; }
    void showError(const QString&, const QString& text) override { qWarning("error: %s", qPrintable(text)); }
};

// The child: edits three documents (one of them saved afterwards), waits for the backups
// written by the normal timers, reports READY and waits to be killed.
int runChild(int argc, char** argv) {
    QApplication app(argc, argv);
    const QString root = QString::fromLocal8Bit(argv[2]);
    const QString edited = QString::fromLocal8Bit(argv[3]);
    const QString saved = QString::fromLocal8Bit(argv[4]);
    RecoveryStore store(root);
    if (!store.open()) return 2;
    store.setDelays(50, 200);
    QuietWindow window;
    store.watch(&window);

    window.openFile(edited);
    type(window.currentDocument(), "typed before the crash\nñ");
    DocumentTab* untitled = window.newDocument();
    type(untitled, "an untitled draft");
    window.openFile(saved);
    type(window.currentDocument(), "saved, so not recovered");
    QTimer::singleShot(400, &app, [&] {
        window.save(window.currentDocument());  // its backup must go away
        QTimer::singleShot(400, &app, [&] {
            std::printf("READY %s\n", qPrintable(store.sessionPath()));
            std::fflush(stdout);
        });
    });
    return QApplication::exec();
}

}  // namespace

class TestRecovery : public QObject {
    Q_OBJECT

private slots:
    void killedInstanceIsRecovered();
    void backupsFollowTheDocumentState();
    void normalExitLeavesNothing();
    void largeBackupIsWrittenOffTheGuiThread();
    void documentsGoBackToTheirWindows();

private:
    QTemporaryDir dir_;
};

// WS-08: each recovered document goes to the window of the folder it was in.
void TestRecovery::documentsGoBackToTheirWindows() {
    const QString root = dir_.filePath(QStringLiteral("windows/Recovery"));
    const QString old = root + QStringLiteral("/crashed");
    QVERIFY(QDir().mkpath(old));
    auto entry = [&](int id, const QString& folder, const QByteArray& text) {
        const QJsonObject meta{{QStringLiteral("path"), QString()}, {QStringLiteral("windowFolder"), folder}};
        QVERIFY(writeFile(old + QStringLiteral("/%1.txt").arg(id), text));
        QVERIFY(writeFile(old + QStringLiteral("/%1.json").arg(id), QJsonDocument(meta).toJson()));
    };
    entry(1, QStringLiteral("/projects/one"), "in one");
    entry(2, QString(), "loose");
    entry(3, QStringLiteral("/projects/two"), "in two");
    entry(4, QStringLiteral("/projects/one"), "in one too");
    RecoveryStore store(root);
    QVERIFY(store.open());
    QuietWindow one;
    QuietWindow loose;
    QuietWindow two;
    QStringList asked;
    const int count = store.recoverInto([&](const QString& folder) -> MainWindow* {
        asked << folder;
        if (folder == QLatin1String("/projects/one")) return &one;
        if (folder == QLatin1String("/projects/two")) return &two;
        return &loose;
    });
    QCOMPARE(count, 4);
    auto texts = [](MainWindow& w) {
        QList<QByteArray> out;
        for (DocumentTab* tab : w.documents()) out << tab->content();
        return out;
    };
    QCOMPARE(texts(one), (QList<QByteArray>{"in one", "in one too"}));
    QCOMPARE(texts(two), QList<QByteArray>{"in two"});
    QCOMPARE(texts(loose), QList<QByteArray>{"loose"});
}

void TestRecovery::killedInstanceIsRecovered() {
    const QString root = dir_.filePath(QStringLiteral("kill/Recovery"));
    const QString edited = dir_.filePath(QStringLiteral("kill/edited.txt"));
    const QString saved = dir_.filePath(QStringLiteral("kill/saved.txt"));
    QVERIFY(QDir().mkpath(dir_.filePath(QStringLiteral("kill"))));
    const QByteArray original("caf\xE9\r\nline 2\r\n");  // Latin-1 with CRLF: the format must survive
    QVERIFY(writeFile(edited, original));
    QVERIFY(writeFile(saved, "x"));

    QProcess child;
    child.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    child.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--child"), root, edited, saved});
    QVERIFY(child.waitForStarted(10000));
    QByteArray out;
    while (!out.contains('\n') && child.waitForReadyRead(20000)) out += child.readAllStandardOutput();
    QVERIFY2(out.startsWith("READY "), out.constData());
    const QString childSession = QString::fromLocal8Bit(out.mid(6).trimmed());
    QCOMPARE(countBackups(childSession), 2);  // edited + untitled; the saved one was removed

    // While the child runs, its session belongs to it.
    {
        RecoveryStore other(root);
        QVERIFY(other.open());
        QuietWindow w;
        other.watch(&w);
        QCOMPARE(other.recoverInto(&w), 0);
        QVERIFY(QDir(childSession).exists());
    }

    child.kill();  // SIGKILL: no clean-up of any kind
    QVERIFY(child.waitForFinished(10000));
    QVERIFY(QDir(childSession).exists());

    RecoveryStore store(root);
    QVERIFY(store.open());
    QuietWindow w;
    store.watch(&w);
    QCOMPARE(store.recoverInto(&w), 2);
    QVERIFY(!QDir(childSession).exists());              // the old copies are gone…
    QCOMPARE(countBackups(store.sessionPath()), 2);      // …once they are safe here

    const QList<DocumentTab*> docs = w.documents();
    QCOMPARE(docs.size(), 2);
    DocumentTab* file = docs[0];
    QCOMPARE(file->path(), QFileInfo(edited).absoluteFilePath());
    QCOMPARE(file->editor()->content(), QByteArray("café\nline 2\ntyped before the crash\nñ"));
    QVERIFY(file->isModified());
    QCOMPARE(file->format().encoding, plumacode::Encoding::Latin1);
    QCOMPARE(file->format().lineEnding, plumacode::LineEnding::CRLF);
    QVERIFY(!file->infoBar()->isHidden());
    QCOMPARE(readFile(edited), original);  // the file itself was never touched
    DocumentTab* draft = docs[1];
    QVERIFY(draft->isUntitled());
    QCOMPARE(draft->editor()->content(), QByteArray("an untitled draft"));
    QVERIFY(draft->isModified());

    // Saving the recovered document writes it in its own format.
    QVERIFY(w.save(file));
    QCOMPARE(readFile(edited), QByteArray("caf\xE9\r\nline 2\r\ntyped before the crash\r\n\xF1"));
}

void TestRecovery::backupsFollowTheDocumentState() {
    const QString root = dir_.filePath(QStringLiteral("state/Recovery"));
    const QString path = dir_.filePath(QStringLiteral("state.txt"));
    QVERIFY(writeFile(path, "a"));
    RecoveryStore store(root);
    QVERIFY(store.open());
    QuietWindow w;
    store.watch(&w);
    QVERIFY(w.openFile(path));
    DocumentTab* tab = w.currentDocument();

    type(tab, "b");
    store.flush();
    QCOMPARE(countBackups(store.sessionPath()), 1);
    QVERIFY(w.save(tab));
    store.flush();
    QCOMPARE(countBackups(store.sessionPath()), 0);  // saved: nothing to keep

    type(tab, "c");
    store.flush();
    QCOMPARE(countBackups(store.sessionPath()), 1);
    tab->editor()->send(SCI_UNDO);  // back at the save point
    store.flush();
    QCOMPARE(countBackups(store.sessionPath()), 0);

    tab->setLineEnding(plumacode::LineEnding::CRLF);  // a format change is unsaved work too
    store.flush();
    QCOMPARE(countBackups(store.sessionPath()), 1);
    QVERIFY(w.closeTab(tab));  // discarded on purpose
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    store.flush();
    QCOMPARE(countBackups(store.sessionPath()), 0);

    // The timers alone write the copy, without flush().
    store.setDelays(30, 100);
    type(w.newDocument(), "timer");  // TT-06: closing the last tab leaves none
    QTRY_COMPARE_WITH_TIMEOUT(countBackups(store.sessionPath()), 1, 2000);
}

void TestRecovery::normalExitLeavesNothing() {
    const QString root = dir_.filePath(QStringLiteral("exit/Recovery"));
    QString session;
    {
        RecoveryStore store(root);
        QVERIFY(store.open());
        session = store.sessionPath();
        auto* w = new QuietWindow;
        store.watch(w);
        type(w->currentDocument(), "discarded at exit");
        store.flush();
        QCOMPARE(countBackups(session), 1);
        delete w;  // after the close event confirmed every document
    }
    QVERIFY(!QDir(session).exists());
    QCOMPARE(QDir(root).entryList(QDir::Dirs | QDir::NoDotAndDotDot).size(), 0);
}

// A copy of a large document is taken on the GUI thread (a memcpy) and written elsewhere: the
// event loop never stalls for long.
void TestRecovery::largeBackupIsWrittenOffTheGuiThread() {
    const QString root = dir_.filePath(QStringLiteral("large/Recovery"));
    RecoveryStore store(root);
    QVERIFY(store.open());
    store.setDelays(0, 0);
    QuietWindow w;
    store.watch(&w);
    DocumentTab* tab = w.currentDocument();
    QByteArray line(79, 'x');
    line += '\n';
    tab->editor()->setContent(line.repeated(50 * 1024 * 1024 / 80));
    tab->editor()->send(SCI_GOTOPOS, 0);

    // Longest gap between two ticks of a 2 ms timer = longest stall of the event loop.
    QElapsedTimer tick;
    qint64 worst = 0;
    QTimer probe;
    probe.setInterval(2);
    QObject::connect(&probe, &QTimer::timeout, [&] {
        worst = std::max(worst, tick.restart());
    });
    QSignalSpy written(&store, &RecoveryStore::written);
    tick.start();
    probe.start();
    tab->editor()->send(SCI_REPLACESEL, 0, reinterpret_cast<sptr_t>("!"));
    QVERIFY(written.wait(20000));
    probe.stop();
    qInfo("50 MB backup: longest event loop stall %lld ms", worst);
    QVERIFY(worst < 150 * benchFactor());
    QCOMPARE(QFileInfo(QDir(store.sessionPath()).filePath(QStringLiteral("1.txt"))).size(),
             qint64(50 * 1024 * 1024 / 80 * 80 + 1));
}

int main(int argc, char** argv) {
    if (argc >= 5 && qstrcmp(argv[1], "--child") == 0) return runChild(argc, argv);
    QApplication app(argc, argv);
    TestRecovery test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_recovery.moc"

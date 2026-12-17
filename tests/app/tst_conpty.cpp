// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// TW-01 to TW-03: the terminal on Windows, a pseudo console (ConPTY). The programs are Windows'
// own (cmd.exe, ping, PowerShell): the rest of the terminal is the same as on macOS and Linux,
// tested by tst_terminal with a Unix shell.

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#ifndef NOMINMAX
#define NOMINMAX  // min and max are std's
#endif
#include <windows.h>

#include "terminal/Pty.h"
#include "terminal/TerminalSession.h"
#include "terminal/TerminalView.h"
#include "terminal/Terminals.h"
#include "ui/MainWindow.h"

using plumacode::Pty;
using plumacode::TerminalSession;
using plumacode::TerminalView;

namespace {

QString cmd() {
    wchar_t system[MAX_PATH] = {};
    ::GetSystemDirectoryW(system, MAX_PATH);
    return QString::fromWCharArray(system) + QStringLiteral("\\cmd.exe");
}

QString all(TerminalSession* s) { return s->text(-s->scrollbackLines(), 0, s->rows() - 1, s->columns()); }

bool processRuns(qint64 pid) {
    HANDLE process = ::OpenProcess(SYNCHRONIZE, FALSE, DWORD(pid));
    if (!process) return false;
    const bool runs = ::WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
    ::CloseHandle(process);
    return runs;
}

}  // namespace

class TestConPty : public QObject {
    Q_OBJECT

private slots:
    // What the program shows comes out as a terminal's sequences; its exit code at the end.
    void outputAndExitCode() {
        Pty pty;
        QByteArray out;
        connect(&pty, &Pty::output, this, [&out](const QByteArray& bytes) { out += bytes; });
        QSignalSpy finished(&pty, &Pty::finished);
        QString error;
        QVERIFY2(pty.start(cmd(), {QStringLiteral("/d"), QStringLiteral("/c"), QStringLiteral("echo hello-conpty& exit 3")},
                           QDir::tempPath(), QProcess::systemEnvironment(), 24, 80, &error),
                 qPrintable(error));
        QVERIFY(pty.isRunning());
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 15000);
        QCOMPARE(finished.first().first().toInt(), 3);
        QVERIFY2(out.contains("hello-conpty"), out.constData());
        QVERIFY(!pty.isRunning());
    }

    // Typed: what cmd.exe reads; then a command it starts is in front, by its name.
    void typingAndWhatRuns() {
        Pty pty;
        QByteArray out;
        connect(&pty, &Pty::output, this, [&out](const QByteArray& bytes) { out += bytes; });
        QSignalSpy finished(&pty, &Pty::finished);
        QVERIFY(pty.start(cmd(), {QStringLiteral("/d")}, QDir::tempPath(), QProcess::systemEnvironment(), 24, 100));
        QCOMPARE(pty.foregroundProgram().toLower(), QStringLiteral("cmd"));
        QVERIFY(!pty.othersInFront());
        pty.write("echo typed-%OS%\r");
        QTRY_VERIFY2_WITH_TIMEOUT(out.contains("typed-Windows_NT"), out.constData(), 15000);
        pty.write("ping -n 30 127.0.0.1\r");
        QTRY_VERIFY_WITH_TIMEOUT(pty.othersInFront(), 15000);
        QCOMPARE(pty.foregroundProgram().toLower(), QStringLiteral("ping"));
        // Ctrl+C stops it, as in a console.
        pty.write("\x03");
        QTRY_VERIFY_WITH_TIMEOUT(!pty.othersInFront(), 15000);
        pty.write("exit 5\r");
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 15000);
        QCOMPARE(finished.first().first().toInt(), 5);
    }

    // The console's size is the terminal's, also after a resize.
    void size() {
        Pty pty;
        QByteArray out;
        connect(&pty, &Pty::output, this, [&out](const QByteArray& bytes) { out += bytes; });
        QVERIFY(pty.start(cmd(), {QStringLiteral("/d")}, QDir::tempPath(), QProcess::systemEnvironment(), 30, 97));
        pty.write("mode con\r");
        QTRY_VERIFY2_WITH_TIMEOUT(out.contains("97"), out.constData(), 15000);
        out.clear();
        pty.resize(30, 113);
        pty.write("mode con\r");
        QTRY_VERIFY2_WITH_TIMEOUT(out.contains("113"), out.constData(), 15000);
    }

    // Closing the terminal ends the shell and what it started.
    void closingEndsIt() {
        auto* pty = new Pty;
        QVERIFY(pty->start(cmd(), {QStringLiteral("/d")}, QDir::tempPath(), QProcess::systemEnvironment(), 24, 80));
        const qint64 pid = pty->pid();
        QVERIFY(processRuns(pid));
        delete pty;
        QTRY_VERIFY_WITH_TIMEOUT(!processRuns(pid), 10000);
    }

    // The user's shell in a session: PowerShell (or cmd.exe), in the folder, read by libvterm.
    void shellInASession() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString shell = Pty::userShell();
        QVERIFY2(QFileInfo::exists(shell), qPrintable(shell));
        TerminalSession s;
        QString error;
        QVERIFY2(s.start(dir.path(), &error), qPrintable(error));
        QVERIFY(s.isRunning());
        s.sendBytes("echo plumacode-ok\r");
        // The folder it is in: cmd.exe's `cd` says it, PowerShell's would go home.
        const bool isCmd = QFileInfo(shell).fileName().compare(QStringLiteral("cmd.exe"), Qt::CaseInsensitive) == 0;
        s.sendBytes(isCmd ? "cd\r" : "(Get-Location).Path\r");
        QTRY_VERIFY2_WITH_TIMEOUT(all(&s).split(u'\n').contains(QStringLiteral("plumacode-ok")), qPrintable(all(&s)), 20000);
        const QString folder = QDir::toNativeSeparators(QFileInfo(dir.path()).canonicalFilePath());
        QTRY_VERIFY2_WITH_TIMEOUT(all(&s).contains(folder, Qt::CaseInsensitive) ||
                                      all(&s).contains(QDir::toNativeSeparators(dir.path()), Qt::CaseInsensitive),
                                  qPrintable(all(&s)), 20000);
        QSignalSpy finished(&s, &TerminalSession::finished);
        s.sendBytes("exit\r");
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 20000);
    }

    // TW-02: a task runs in a terminal of the window, as on the other systems.
    void tasks() {
        QTemporaryDir dir;
        QVERIFY(QDir().mkpath(dir.filePath(QStringLiteral(".plumacode"))));
        {
            QFile f(dir.filePath(QStringLiteral(".plumacode/tasks.jsonc")));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(R"json([ { "name": "Hello", "command": "echo task-ran-here" } ])json");
        }
        MainWindow w;
        w.resize(1000, 700);
        QVERIFY(w.openFolder(dir.path()));
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QCOMPARE(w.tasks().size(), 1);
        QVERIFY(w.runTask(QStringLiteral("Hello")));
        TerminalView* view = w.terminals()->taskTerminal(QStringLiteral("Hello"));
        QVERIFY(view);
        TerminalSession* session = view->session();
        // The output on a line of its own (the command typed has "echo" before it).
        QTRY_VERIFY2_WITH_TIMEOUT(all(session).split(u'\n').contains(QStringLiteral("task-ran-here")), qPrintable(all(session)), 20000);
        w.setClosingForQuit();
    }
};

QTEST_MAIN(TestConPty)
#include "tst_conpty.moc"

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// TM-01..TM-04: the integrated terminal: a program on a pseudo-terminal, what it writes read
// into a screen and a scrollback, keys and pastes sent to it, the view that shows it.

#include <QApplication>
#include <QClipboard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QFileInfo>
#include <QScopeGuard>
#include <QScrollBar>
#include <QMenu>
#include <QTabBar>
#include <QLineEdit>
#include <QToolButton>
#include <QContextMenuEvent>
#include <QDir>
#include <QFile>
#include <QTest>

#include <csignal>
#include <vterm_keycodes.h>

#include "core/Theme.h"
#include "terminal/Pty.h"
#include "terminal/TerminalSession.h"
#include "terminal/TerminalView.h"
#include "terminal/Terminals.h"
#include "editor/EditorView.h"
#include "ui/DocumentTab.h"
#include "ui/MainWindow.h"
#include "ui/QuickPanel.h"

#include <QDockWidget>
#include <QTabWidget>

using plumacode::Pty;
using plumacode::TerminalSession;
using plumacode::TerminalView;

class TestTerminal : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        qputenv("SHELL", "/bin/sh");  // not the user's own, with its start-up files
    }

    void output() {
        TerminalSession s;
        QSignalSpy finished(&s, &TerminalSession::finished);
        QVERIFY(s.startProgram(QStringLiteral("/bin/sh"), {QStringLiteral("-c"), QStringLiteral("printf 'hello \\033[31mred\\033[0m\\n'")}, {}));
        QTRY_VERIFY(s.screenText().startsWith(QStringLiteral("hello red")));
        // The ANSI red of the palette.
        s.setColours(0x000000, 0xFFFFFF, plumacode::Theme::defaultAnsi(false));
        const TerminalSession::Line line = s.line(0);
        QCOMPARE(QChar(char16_t(line[6].ch)), QChar(u'r'));
        QVERIFY(!(line[6].flags & TerminalSession::DefaultFg));
        QVERIFY(line[0].flags & TerminalSession::DefaultFg);
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(finished.first().first().toInt(), 0);
        QVERIFY(!s.isRunning());
    }

    // TM-04: the theme's terminal colours: the DOS theme's VGA red, and its black background.
    void themeColours() {
        TerminalSession s;
        TerminalView view(&s);
        view.resize(400, 200);
        QVERIFY(s.startProgram(QStringLiteral("/bin/sh"), {QStringLiteral("-c"), QStringLiteral("printf 'hello \\033[31mred\\033[0m\\n'")}, {}));
        QTRY_VERIFY(s.screenText().startsWith(QStringLiteral("hello red")));
        view.setAppearance(plumacode::Theme::dos(), {}, 0);
        QCOMPARE(s.line(0)[6].fg, quint32(0xAA0000));
        QCOMPARE(view.viewport()->palette().color(QPalette::Base), QColor(Qt::black));
        view.setAppearance(plumacode::Theme::builtin(true), {}, 0);
        QCOMPARE(s.line(0)[6].fg, quint32(plumacode::Theme::defaultAnsi(true)[1]));
    }

    // TM-04: finding in the scrollback and on the screen: the newest first, "next" going up,
    // round; case, regular expressions, a wide character before a match; Escape closes.
    void find() {
        TerminalSession s;
        TerminalView view(&s);
        view.resize(500, 120);  // a few rows: most of it in the scrollback
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        QVERIFY(s.startProgram(QStringLiteral("/bin/sh"),
                               {QStringLiteral("-c"), QStringLiteral("for i in 1 2 3 4 5 6 7 8 9 10; do echo \"line $i Needle\"; done; "
                                                                     "echo '漢字 needle'; echo end")},
                               {}));
        QTRY_VERIFY(s.screenText().contains(QStringLiteral("end")));
        view.showFind();
        QVERIFY(view.findVisible());
        auto* field = view.findChild<QLineEdit*>(QStringLiteral("terminalFindField"));
        QVERIFY(field);
        QVERIFY(field->hasFocus());
        field->setText(QStringLiteral("needle"));
        QCOMPARE(view.matchCount(), 11);
        QCOMPARE(view.currentMatch(), 10);  // the newest
        QCOMPARE(view.selectedText(), QStringLiteral("needle"));
        // After two wide characters (four cells), the right columns.
        QTest::keyClick(field, Qt::Key_Return);  // up: older
        QCOMPARE(view.currentMatch(), 9);
        QCOMPARE(view.selectedText(), QStringLiteral("Needle"));
        QTest::keyClick(field, Qt::Key_Return, Qt::ShiftModifier);  // down
        QTest::keyClick(field, Qt::Key_Return, Qt::ShiftModifier);  // and round to the oldest
        QCOMPARE(view.currentMatch(), 0);
        QVERIFY(view.selectedText().startsWith(QStringLiteral("Needle")));
        QVERIFY(view.scrolledBack() > 0);  // shown, back in the scrollback
        // Case, and regular expressions.
        auto buttons = view.findChildren<QToolButton*>();
        auto button = [&](const QString& text) {
            for (QToolButton* b : buttons)
                if (b->text() == text) return b;
            return static_cast<QToolButton*>(nullptr);
        };
        button(QStringLiteral("Aa"))->click();
        QCOMPARE(view.matchCount(), 1);
        button(QStringLiteral("Aa"))->click();
        button(QStringLiteral(".*"))->click();
        field->setText(QStringLiteral("line 1\\d? "));
        QCOMPARE(view.matchCount(), 2);  // 1 and 10
        field->setText(QStringLiteral("("));
        QCOMPARE(view.matchCount(), 0);
        QTest::keyClick(field, Qt::Key_Escape);
        QVERIFY(!view.findVisible());
        QVERIFY(view.hasFocus());
    }

    // TM-04: file names with their lines, and web addresses, where they are in the text; only
    // files that are there, from where the shell is.
    void links() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath(QStringLiteral("src")));
        for (const char* name : {"src/main.cpp", "tool.py", "main.cpp"}) {
            QFile f(dir.filePath(QString::fromLatin1(name)));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("one\ntwo\nthree\n");
        }
        TerminalSession s;
        TerminalView view(&s);
        view.resize(800, 300);
        const QStringList lines = {
            QStringLiteral("src/main.cpp:12:5: error: oops"),
            QStringLiteral("  File \"tool.py\", line 7, in <module>"),
            QStringLiteral("main.cpp(30,2): warning C4100"),
            QStringLiteral("see https://example.com/a_(b). now"),
            QStringLiteral("missing.cpp:3 and +++ b/src/main.cpp"),
            QStringLiteral("漢字 tool.py:2."),
        };
        QString script;
        for (const QString& line : lines) script += QStringLiteral("echo '%1'; ").arg(QString(line).replace(u'\'', QStringLiteral("'\\''")));
        QVERIFY(s.startProgram(QStringLiteral("/bin/sh"), {QStringLiteral("-c"), script + QStringLiteral("sleep 30")}, dir.path()));
        QTRY_VERIFY(s.screenText().contains(QStringLiteral("漢字")));
        const int top = s.scrollbackLines();
        const QString root = QFileInfo(dir.path()).canonicalFilePath();
        auto at = [&](int row, int column) { return view.linkAt(top + row, column); };
        auto file = [&](const std::optional<TerminalView::Link>& link) { return link ? QFileInfo(link->path).canonicalFilePath().mid(root.size() + 1) : QString(); };

        auto l = at(0, 3);
        QVERIFY(l);
        QCOMPARE(file(l), QStringLiteral("src/main.cpp"));
        QCOMPARE(l->line, 12);
        QCOMPARE(l->lineColumn, 5);
        QCOMPARE(l->column, 0);
        QCOMPARE(l->end, 18);  // with its colon after
        QVERIFY(!at(0, 21));    // "error:" is no file
        l = at(1, 9);
        QCOMPARE(file(l), QStringLiteral("tool.py"));
        QCOMPARE(l->line, 7);
        l = at(2, 0);
        QCOMPARE(file(l), QStringLiteral("main.cpp"));
        QCOMPARE(l->line, 30);
        QCOMPARE(l->lineColumn, 2);
        l = at(3, 10);
        QVERIFY(l);
        QCOMPARE(l->url, QStringLiteral("https://example.com/a_(b)"));
        QVERIFY(!at(4, 2));  // not there
        l = at(4, 25);
        QCOMPARE(file(l), QStringLiteral("src/main.cpp"));  // git's b/
        QCOMPARE(l->line, 0);
        l = at(5, 7);  // after two wide characters
        QCOMPARE(file(l), QStringLiteral("tool.py"));
        QCOMPARE(l->line, 2);
        QCOMPARE(l->column, 5);
    }

    // Typed, and echoed by the terminal (cat writes it back).
    void typing() {
        TerminalSession s;
        QVERIFY(s.startProgram(QStringLiteral("/bin/cat"), {}, {}));
        s.sendText(QStringLiteral("abc ñ"));
        s.sendKey(VTERM_KEY_ENTER);
        QTRY_COMPARE(s.text(0, 0, 1, s.columns()), QStringLiteral("abc ñ\nabc ñ"));
        // Ctrl+C: SIGINT, and cat ends.
        QSignalSpy finished(&s, &TerminalSession::finished);
        s.sendText(QStringLiteral("c"), 4);
        QTRY_COMPARE(finished.size(), 1);
    }

    // The program learns the size of the terminal.
    void size() {
        TerminalSession s;
        s.resize(30, 100);
        QVERIFY(s.startProgram(QStringLiteral("/bin/sh"), {QStringLiteral("-c"), QStringLiteral("stty size; read x; stty size")}, {}));
        QTRY_VERIFY(s.screenText().startsWith(QStringLiteral("30 100")));
        s.resize(20, 60);
        s.sendKey(VTERM_KEY_ENTER);
        QTRY_VERIFY2(s.screenText().contains(QStringLiteral("20 60")), qPrintable(s.screenText()));
    }

    void scrollback() {
        TerminalSession s;
        s.resize(10, 40);
        QSignalSpy back(&s, &TerminalSession::scrolledBack);
        QVERIFY(s.startProgram(QStringLiteral("/bin/sh"), {QStringLiteral("-c"), QStringLiteral("i=1; while [ $i -le 100 ]; do echo line $i; i=$((i+1)); done")}, {}));
        QTRY_VERIFY(s.screenText().contains(QStringLiteral("line 100")));
        QVERIFY(s.scrollbackLines() >= 90);
        QVERIFY(!back.isEmpty());
        QCOMPARE(s.text(-s.scrollbackLines(), 0, -s.scrollbackLines(), 40), QStringLiteral("line 1"));
    }

    void title() {
        TerminalSession s;
        QSignalSpy titled(&s, &TerminalSession::titleChanged);
        QVERIFY(s.startProgram(QStringLiteral("/bin/sh"), {QStringLiteral("-c"), QStringLiteral("printf '\\033]0;Building PlumaCode\\007'; sleep 1")}, {}));
        QTRY_COMPARE(s.title(), QStringLiteral("Building PlumaCode"));
        QCOMPARE(titled.size(), 1);
    }

    // In the folder asked for, with TERM and the shell's environment.
    void environment() {
        QTemporaryDir dir;
        TerminalSession s;
        QVERIFY(s.startProgram(QStringLiteral("/bin/sh"), {QStringLiteral("-c"), QStringLiteral("pwd; echo $TERM $TERM_PROGRAM")}, dir.path()));
        QTRY_VERIFY(s.screenText().contains(QStringLiteral("xterm-256color PlumaCode")));
        QVERIFY2(s.screenText().contains(QFileInfo(dir.path()).canonicalFilePath()) || s.screenText().contains(dir.path()), qPrintable(s.screenText()));
    }

    // Closing it hangs the shell up.
    void hangUp() {
        auto* s = new TerminalSession;
        QVERIFY(s->startProgram(QStringLiteral("/bin/sleep"), {QStringLiteral("100")}, {}));
        QTRY_COMPARE(s->foregroundProgram(), QStringLiteral("sleep"));
        Pty* pty = s->findChild<Pty*>();
        QVERIFY(pty);
        const pid_t pid = pid_t(pty->pid());
        QVERIFY(::kill(pid, 0) == 0);
        delete s;
        QVERIFY(::kill(pid, 0) != 0);
    }

    // A paste the program asked to know (bracketed), lines ending in Enter.
    void bracketedPaste() {
        TerminalSession s;
        QVERIFY(s.startProgram(QStringLiteral("/bin/sh"), {QStringLiteral("-c"), QStringLiteral("printf '\\033[?2004h'; stty -echo; od -c | head -3")}, {}));
        QTest::qWait(200);
        s.paste(QStringLiteral("a\nb"));
        s.sendText(QStringLiteral("d"), 4);  // Ctrl+D: the line so far
        s.sendText(QStringLiteral("d"), 4);  // and the end
        QTRY_VERIFY2(s.screenText().contains(QStringLiteral("[   2   0   0   ~   a  \\n   b 033   [   2   0   1   ~")),
                     qPrintable(s.screenText()));
    }

    void view() {
        TerminalSession s;
        QVERIFY(s.startProgram(QStringLiteral("/bin/cat"), {}, {}));
        TerminalView v(&s);
        v.setAppearance(plumacode::Theme{}, {}, 13);
        v.resize(500, 300);
        v.show();
        QVERIFY(QTest::qWaitForWindowExposed(&v));
        // Its size in cells, to the program.
        QCOMPARE(s.columns(), int((v.viewport()->width() - 8) / v.cellSize().width()));
        QCOMPARE(s.rows(), int((v.viewport()->height() - 8) / v.cellSize().height()));
        QTest::keyClicks(&v, QStringLiteral("hi"));
        QTest::keyClick(&v, Qt::Key_Return);
        QTRY_COMPARE(s.text(0, 0, 1, s.columns()), QStringLiteral("hi\nhi"));
        // Tab goes to the program, not to the next widget.
        QTest::keyClick(&v, Qt::Key_Tab);
        QTest::keyClick(&v, Qt::Key_Return);
        QTRY_VERIFY(s.text(2, 0, 2, s.columns()).isEmpty() && s.cursorRow() == 4);
        // Selected with the mouse and copied.
        v.selectAll();
        QVERIFY(v.selectedText().startsWith(QStringLiteral("hi\nhi")));
        v.copy();
        QVERIFY(QGuiApplication::clipboard()->text().startsWith(QStringLiteral("hi\nhi")));
        // Pasted.
        QGuiApplication::clipboard()->setText(QStringLiteral("pasted"));
        v.paste();
        QTest::keyClick(&v, Qt::Key_Return);
        QTRY_VERIFY(s.screenText().contains(QStringLiteral("pasted\npasted")));
        // Control and a letter: its control code (Ctrl+D ends cat at the start of a line).
        QSignalSpy finished(&s, &TerminalSession::finished);
#if defined(Q_OS_MACOS)
        QTest::keyClick(&v, Qt::Key_D, Qt::MetaModifier);
#else
        QTest::keyClick(&v, Qt::Key_D, Qt::ControlModifier);
#endif
        QTRY_COMPARE(finished.size(), 1);
        if (const QString dir = qEnvironmentVariable("PLUMACODE_SHOTS"); !dir.isEmpty()) v.grab().save(dir + QStringLiteral("/terminal.png"));
    }

    // The bytes keys send: as other terminals, never CSI u sequences shells cannot read.
    void keyBytes() {
        TerminalSession s;
        QVERIFY(s.startProgram(QStringLiteral("/bin/sh"), {QStringLiteral("-c"), QStringLiteral("stty raw -echo; head -c 6 | od -An -c")}, {}));
        TerminalView v(&s);
        v.resize(500, 300);
        v.show();
        QVERIFY(QTest::qWaitForWindowExposed(&v));
        QTest::qWait(200);
#if defined(Q_OS_MACOS)
        const Qt::KeyboardModifier control = Qt::MetaModifier;
#else
        const Qt::KeyboardModifier control = Qt::ControlModifier;
#endif
        QTest::keyClick(&v, Qt::Key_BracketLeft, control);         // Escape, as vim users type it
        QTest::keyClick(&v, Qt::Key_Return, Qt::ShiftModifier);    // \r
        QTest::keyClick(&v, Qt::Key_Backspace, Qt::ShiftModifier); // 177
        QTest::keyClick(&v, Qt::Key_A, control);                   // 001
        QTest::keyClick(&v, Qt::Key_M, control);                   // \r
        QTest::keyClick(&v, Qt::Key_Tab, Qt::ShiftModifier);       // ESC [ Z: one byte short, a 7th never comes
        QTRY_VERIFY2(s.screenText().contains(QStringLiteral("033  \\r 177 001  \\r 033")), qPrintable(s.screenText()));
    }

    // The shell ends while a job it left in the background keeps the terminal open: its tab
    // goes anyway.
    void endsWithAJobBehind() {
        TerminalSession s;
        QSignalSpy finished(&s, &TerminalSession::finished);
        QVERIFY(s.startProgram(QStringLiteral("/bin/sh"), {QStringLiteral("-c"), QStringLiteral("sleep 30 & exit 3")}, {}));
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 5000);
        QCOMPARE(finished.first().first().toInt(), 3);
    }

    // Looking back in the scrollback, new output does not move what is shown.
    void viewScrollback() {
        TerminalSession s;
        QVERIFY(s.startProgram(QStringLiteral("/bin/sh"),
                               {QStringLiteral("-c"), QStringLiteral("i=1; while [ $i -le 60 ]; do echo line $i; i=$((i+1)); done; read x; "
                                                                     "i=1; while [ $i -le 5 ]; do echo more $i; i=$((i+1)); done; sleep 5")},
                               {}));
        TerminalView v(&s);
        v.setAppearance(plumacode::Theme{}, {}, 13);
        v.resize(400, 200);
        v.show();
        QVERIFY(QTest::qWaitForWindowExposed(&v));
        QTRY_VERIFY(s.screenText().contains(QStringLiteral("line 60")));
        QVERIFY(s.scrollbackLines() > 20);
        v.verticalScrollBar()->setValue(0);  // the top
        QCOMPARE(v.scrolledBack(), s.scrollbackLines());
        const int back = v.scrolledBack();
        s.sendKey(VTERM_KEY_ENTER);
        QTRY_VERIFY(s.screenText().contains(QStringLiteral("more 5")));
        QVERIFY(v.scrolledBack() > back);  // the same lines in view
        QCOMPARE(v.verticalScrollBar()->value(), 0);
        // A key: back to the bottom.
        QTest::keyClick(&v, Qt::Key_X);
        QCOMPARE(v.scrolledBack(), 0);
    }

    // TM-04: Find with the focus in a terminal is the terminal's (its keys the window's there).
    void findInTheWindow() {
        MainWindow w;
        w.resize(900, 600);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        TerminalView* view = w.terminals()->newTerminal();
        QTRY_VERIFY(view->hasFocus());
        w.commands().action(QStringLiteral("show_find"))->trigger();
        QVERIFY(view->findVisible());
        auto* field = view->findChild<QLineEdit*>(QStringLiteral("terminalFindField"));
        QTRY_VERIFY(field->hasFocus());
        // Find again from the bar: the terminal's still.
        field->setText(QStringLiteral("zzz-none"));
        w.commands().action(QStringLiteral("find_next"))->trigger();
        QCOMPARE(view->matchCount(), 0);
        QVERIFY(view->findVisible());
        // Its keys, also from inside the terminal.
        const QKeySequence keys = w.commands().action(QStringLiteral("show_find"))->shortcut();
        QTest::keyClick(field, Qt::Key_Escape);
        QVERIFY(!view->findVisible());
        QVERIFY(view->hasFocus());
        QTest::keySequence(view, keys);
        QVERIFY(view->findVisible());
    }

    // Zoom In and Out with the focus in a terminal: the terminal's text, not the documents'.
    void zoomInTheTerminal() {
        MainWindow w;
        w.resize(900, 600);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        w.commands().action(QStringLiteral("new_file"))->trigger();
        QWidget* editor = QApplication::focusWidget();
        TerminalView* view = w.terminals()->newTerminal();
        QTRY_VERIFY(view->hasFocus());
        const double height = view->cellSize().height();
        // Its keys, from inside the terminal (the shell does not get them).
        QTest::keySequence(view, w.commands().action(QStringLiteral("zoom_in"))->shortcut());
        QTest::keySequence(view, w.commands().action(QStringLiteral("zoom_in"))->shortcut());
        QCOMPARE(w.terminalZoom(), 2);
        QCOMPARE(w.zoom(), 0);
        QVERIFY(view->cellSize().height() > height);
        // A new terminal has the same size.
        TerminalView* second = w.terminals()->newTerminal();
        QCOMPARE(second->cellSize().height(), view->cellSize().height());
        QTRY_VERIFY(second->hasFocus());
        w.commands().action(QStringLiteral("zoom_out"))->trigger();
        QCOMPARE(w.terminalZoom(), 1);
        // With the focus in a document, the documents'.
        QVERIFY(editor);
        editor->setFocus();
        QTRY_VERIFY(editor->hasFocus());
        w.commands().action(QStringLiteral("zoom_in"))->trigger();
        QCOMPARE(w.zoom(), 1);
        QCOMPARE(w.terminalZoom(), 1);
        // Actual Size: the terminal's back to the settings'.
        second->setFocus();
        QTRY_VERIFY(second->hasFocus());
        w.commands().action(QStringLiteral("reset_zoom"))->trigger();
        QCOMPARE(w.terminalZoom(), 0);
        QCOMPARE(w.zoom(), 1);
        QCOMPARE(view->cellSize().height(), height);
    }

    // TM-04: Command-click (Control-click) on a file name opens it at its line.
    void linkInTheWindow() {
        QTemporaryDir dir;
        QFile f(dir.filePath(QStringLiteral("notes.txt")));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("one\ntwo\nthree\nfour\n");
        f.close();
        MainWindow w;
        w.resize(900, 600);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        TerminalView* view = w.terminals()->newTerminal();
        QTRY_VERIFY(view->hasFocus());
        TerminalSession* session = view->session();
        session->sendText(QStringLiteral("clear; cd '%1'; echo no''tes.txt:3\r").arg(dir.path()));
        auto all = [session] { return session->text(-session->scrollbackLines(), 0, session->rows() - 1, session->columns()); };
        QTRY_VERIFY_WITH_TIMEOUT(all().contains(QStringLiteral("notes.txt:3")), 10000);
        // Where it is on the screen.
        int row = -1;
        for (int r = 0; r < session->rows() && row < 0; ++r)
            if (session->text(r, 0, r, session->columns()).startsWith(QStringLiteral("notes.txt:3"))) row = r;
        QVERIFY(row >= 0);
        const QSizeF cell = view->cellSize();
        const QPoint point(int(4 + 2.5 * cell.width()), int(4 + (row + 0.5) * cell.height()));
#if defined(Q_OS_MACOS)
        const Qt::KeyboardModifier modifier = Qt::ControlModifier;  // Command
#else
        const Qt::KeyboardModifier modifier = Qt::ControlModifier;
#endif
        QTest::mouseClick(view->viewport(), Qt::LeftButton, modifier, point);
        QTRY_VERIFY(w.currentDocument());
        QTRY_COMPARE(QFileInfo(w.currentDocument()->path()).canonicalFilePath(), QFileInfo(f.fileName()).canonicalFilePath());
        QTRY_COMPARE(w.currentDocument()->editor()->caretLine(), 3);  // counted from 1
    }

    // TM-02: in the panel, at any side, among the documents and back, its shell the same.
    void inTheWindow() {
        MainWindow w;
        w.resize(1000, 700);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        plumacode::Terminals* terminals = w.terminals();
        TerminalView* view = terminals->newTerminal();
        QVERIFY(view);
        QDockWidget* dock = terminals->dock();
        QVERIFY(dock->isVisible());
        QCOMPARE(w.dockWidgetArea(dock), Qt::BottomDockWidgetArea);
        QTRY_VERIFY(view->hasFocus());
        TerminalSession* session = view->session();
        const qint64 pid = session->findChild<Pty*>()->pid();
        // Typed before the prompt is out, the echo of a command may come before the prompt and
        // its output after it, on the prompt's line: quoted, the output is not in the echo.
        session->sendText(QStringLiteral("echo o''ne\r"));
        // All of it, the scrollback too: the panel may have only a few rows.
        auto all = [session] { return session->text(-session->scrollbackLines(), 0, session->rows() - 1, session->columns()); };
        QTRY_VERIFY2_WITH_TIMEOUT(all().contains(QStringLiteral("one")),
                                  qPrintable(QStringLiteral("%1x%2:\n%3").arg(session->rows()).arg(session->columns()).arg(all())), 10000);

        // The commands, by their ids.
        w.commands().action(QStringLiteral("terminal_panel_left"))->trigger();
        QCOMPARE(w.dockWidgetArea(dock), Qt::LeftDockWidgetArea);
        w.commands().action(QStringLiteral("terminal_panel_top"))->trigger();
        QCOMPARE(w.dockWidgetArea(dock), Qt::TopDockWidgetArea);
        w.commands().action(QStringLiteral("terminal_panel_right"))->trigger();
        QCOMPARE(w.dockWidgetArea(dock), Qt::RightDockWidgetArea);
        QCOMPARE(terminals->views().size(), 1);  // the same terminal

        // Among the documents.
        view->setFocus();
        w.commands().action(QStringLiteral("terminal_to_tab"))->trigger();
        QVERIFY(!terminals->inPanel(view));
        QVERIFY(!dock->isVisible());
        auto* group = qobject_cast<QTabWidget*>(view->parentWidget()->parentWidget());
        QVERIFY(group);
        QCOMPARE(group->currentWidget(), view);
        QCOMPARE(view->session(), session);
        QCOMPARE(session->findChild<Pty*>()->pid(), pid);
        session->sendText(QStringLiteral("echo t''wo\r"));
        QTRY_VERIFY(all().contains(QStringLiteral("two")));

        // Back to the panel.
        w.commands().action(QStringLiteral("terminal_to_panel"))->trigger();
        QVERIFY(terminals->inPanel(view));
        QVERIFY(dock->isVisible());
        QCOMPARE(group->indexOf(view), -1);
        QVERIFY(all().contains(QStringLiteral("two")));

        // Toggle: hidden, shown.
        view->setFocus();
        QTRY_VERIFY(view->hasFocus());
        w.commands().action(QStringLiteral("toggle_terminal"))->trigger();
        QVERIFY(!dock->isVisible());
        w.commands().action(QStringLiteral("toggle_terminal"))->trigger();
        QVERIFY(dock->isVisible());

        // The shell ends (exit): its terminal goes.
        QPointer<TerminalView> gone(view);
        session->sendText(QStringLiteral("exit\r"));
        QTRY_VERIFY(!gone);
        QVERIFY(terminals->views().isEmpty());
        QVERIFY(!dock->isVisible());
        QVERIFY(::kill(pid_t(pid), 0) != 0);
    }

    // TM-02: Move to Editor Tabs takes the panel's terminal, at any side, wherever the focus is,
    // also with another terminal already among the documents.
    void toTabFromAnySide() {
        MainWindow w;
        w.resize(1000, 700);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        plumacode::Terminals* terminals = w.terminals();
        QAction* toTab = w.commands().action(QStringLiteral("terminal_to_tab"));
        // One among the documents already, the last focused.
        TerminalView* first = terminals->newTerminal();
        QVERIFY(first);
        toTab->trigger();
        QVERIFY(!terminals->inPanel(first));
        first->setFocus();
        QTRY_VERIFY(first->hasFocus());
        for (const char* side : {"terminal_panel_top", "terminal_panel_left", "terminal_panel_right", "terminal_panel_bottom"}) {
            w.commands().action(QString::fromLatin1(side))->trigger();  // a new one there
            TerminalView* view = qobject_cast<TerminalView*>(terminals->dock()->findChild<QTabWidget*>()->currentWidget());
            QVERIFY2(view && terminals->inPanel(view), side);
            QVERIFY(view != first);
            // The focus back among the documents, on the first terminal.
            qobject_cast<QTabWidget*>(first->parentWidget()->parentWidget())->setCurrentWidget(first);
            first->setFocus();
            QTRY_VERIFY(first->hasFocus());
            toTab->trigger();
            QVERIFY2(!terminals->inPanel(view), side);
            QVERIFY(!terminals->dock()->isVisible());
        }
    }

    // TM-02: a new window shows the start screen over the documents; a terminal moved among
    // them is seen, not left under it.
    void toTabOverTheStartScreen() {
        MainWindow w;
        w.resize(1000, 700);
        w.show();
        w.showStartScreen();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto* start = w.findChild<QWidget*>(QStringLiteral("startScreen"));
        QVERIFY(start && start->isVisible());
        TerminalView* view = w.terminals()->newTerminal();
        QVERIFY(view);
        w.commands().action(QStringLiteral("terminal_to_tab"))->trigger();
        QVERIFY(!w.terminals()->inPanel(view));
        QVERIFY(!start->isVisible());
        QVERIFY(view->isVisible());
    }

    // TM-02: as reported: a folder's session restored with a file open, the terminal opened,
    // moved to the top, then among the documents, with no split.
    void toTabWithAFolderOpen() {
        QTemporaryDir dir;
        QFile f(dir.filePath(QStringLiteral("a.txt")));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("hello\n");
        f.close();
        MainWindow::Workspace saved;
        {
            MainWindow w0;
            w0.show();
            QVERIFY(QTest::qWaitForWindowExposed(&w0));
            QVERIFY(w0.openFolder(dir.path()));
            w0.openFiles({f.fileName()});
            saved = w0.workspace();
        }
        MainWindow w;
        w.resize(1000, 700);
        w.restoreWorkspace(saved);
        w.openFiles({f.fileName()});
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        w.commands().action(QStringLiteral("toggle_terminal"))->trigger();
        TerminalView* view = w.terminals()->current();
        QVERIFY(view);
        w.commands().action(QStringLiteral("terminal_panel_top"))->trigger();
        QCOMPARE(w.dockWidgetArea(w.terminals()->dock()), Qt::TopDockWidgetArea);
        w.commands().action(QStringLiteral("terminal_to_tab"))->trigger();
        QVERIFY(!w.terminals()->inPanel(view));
        QVERIFY(view->isVisible());
    }

    // TM-02: right-click, on the terminal or on its tab (in the panel or among the documents):
    // where it can go.
    void moveMenus() {
        MainWindow w;
        w.resize(1000, 700);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        plumacode::Terminals* terminals = w.terminals();
        TerminalView* view = terminals->newTerminal();
        QVERIFY(view);
        QDockWidget* dock = terminals->dock();
        QCOMPARE(w.dockWidgetArea(dock), Qt::BottomDockWidgetArea);
        // The menu that opens, and one of its items.
        auto popup = [] { return qobject_cast<QMenu*>(QApplication::activePopupWidget()); };
        auto item = [](QMenu* menu, const QString& text) -> QAction* {
            for (QAction* a : menu->actions())
                if (a->text() == text) return a;
            return nullptr;
        };
        auto rightClickTab = [](QTabBar* bar, int index) {
            const QPoint at = bar->tabRect(index).center();
            QContextMenuEvent event(QContextMenuEvent::Mouse, at, bar->mapToGlobal(at));
            QApplication::sendEvent(bar, &event);
        };

        // On the terminal: copying and pasting, and where it can go; not where it is.
        QTest::mouseClick(view->viewport(), Qt::RightButton, {}, QPoint(20, 20));
        QTRY_VERIFY(popup());
        QMenu* menu = popup();
        QVERIFY(item(menu, QStringLiteral("Paste")));
        QVERIFY(!item(menu, QStringLiteral("Move to Bottom Panel"))->isEnabled());
        QVERIFY(item(menu, QStringLiteral("Move to Editor Tabs"))->isEnabled());
        item(menu, QStringLiteral("Move to Top Panel"))->trigger();
        menu->close();
        QCOMPARE(w.dockWidgetArea(dock), Qt::TopDockWidgetArea);
        QVERIFY(terminals->inPanel(view));

        // On its tab in the panel: among the documents.
        rightClickTab(terminals->panelTabs()->tabBar(), terminals->panelTabs()->indexOf(view));
        QTRY_VERIFY(popup());
        menu = popup();
        QVERIFY(!item(menu, QStringLiteral("Move to Top Panel"))->isEnabled());
        item(menu, QStringLiteral("Move to Editor Tabs"))->trigger();
        menu->close();
        QVERIFY(!terminals->inPanel(view));
        auto* group = qobject_cast<QTabWidget*>(view->parentWidget()->parentWidget());
        QVERIFY(group);
        QCOMPARE(group->currentWidget(), view);

        // On its tab among the documents: back into the panel, at the left.
        rightClickTab(group->tabBar(), group->indexOf(view));
        QTRY_VERIFY(popup());
        menu = popup();
        QVERIFY(!item(menu, QStringLiteral("Move to Editor Tabs"))->isEnabled());
        QVERIFY(item(menu, QStringLiteral("Move to Top Panel"))->isEnabled());  // not in the panel now
        item(menu, QStringLiteral("Move to Left Panel"))->trigger();
        menu->close();
        QVERIFY(terminals->inPanel(view));
        QCOMPARE(group->indexOf(view), -1);
        QVERIFY(dock->isVisible());
        QCOMPARE(w.dockWidgetArea(dock), Qt::LeftDockWidgetArea);
        QCOMPARE(terminals->views().size(), 1);

        // A document's tab: no menu of these.
        QVERIFY(!popup());
        QTabWidget* docs = nullptr;
        for (QTabWidget* t : w.findChildren<QTabWidget*>())
            if (t != terminals->panelTabs() && t->count() > 0 && !qobject_cast<TerminalView*>(t->widget(0))) docs = t;
        if (docs) {
            rightClickTab(docs->tabBar(), 0);
            QTest::qWait(50);
            QVERIFY(!popup() || !item(popup(), QStringLiteral("Move to Editor Tabs")));
            if (popup()) popup()->close();
        }
    }

    // TK-01: a folder's tasks, run in a terminal of their own: the same one each time, kept
    // open when the command ends; by their keys, which win over the editor's own.
    void tasks() {
        QTemporaryDir dir;
        QVERIFY(QDir().mkpath(dir.filePath(QStringLiteral(".plumacode"))));
        auto writeTasks = [&](const QByteArray& jsonc) {
            QFile f(dir.filePath(QStringLiteral(".plumacode/tasks.jsonc")));
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write(jsonc);
        };
        // The plainest shell, with no line editing: a command typed before its prompt shows
        // would print its output on the prompt's line.
        const QByteArray shell = qgetenv("SHELL");
        qputenv("SHELL", "/bin/sh");
        const auto restore = qScopeGuard([shell] { qputenv("SHELL", shell); });
        // F3 is an editor command's (Find Next) on every system.
        MainWindow w;
        QVERIFY(!w.commands().action(QStringLiteral("find_next"))->shortcuts().isEmpty());
        const QKeySequence taken = w.commands().action(QStringLiteral("find_next"))->shortcuts().first();
        writeTasks(QStringLiteral(R"json([
            { "name": "Hello", "command": "echo hel''lo; echo run-$((1+1))", "keys": "%1" },
            { "name": "Server", "command": "echo serving; sleep 30" },
            { "name": "Where", "command": "pwd", "cwd": "sub" },
        ])json").arg(taken.toString(QKeySequence::PortableText)).toUtf8());
        QVERIFY(QDir(dir.path()).mkpath(QStringLiteral("sub")));
        w.resize(1000, 700);
        QVERIFY(w.openFolder(dir.path()));
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QCOMPARE(w.tasks().size(), 3);
        // The keys are the task's now.
        QVERIFY(!w.commands().action(QStringLiteral("find_next"))->shortcuts().contains(taken));
        plumacode::Terminals* terminals = w.terminals();

        // By its keys, from the editor: a terminal named after it, the focus left in the editor.
        w.newDocument();
        QWidget* editor = QApplication::focusWidget();
        QVERIFY(editor);
        QTest::keySequence(editor, taken);
        TerminalView* view = terminals->taskTerminal(QStringLiteral("Hello"));
        QVERIFY(view);
        QVERIFY(terminals->inPanel(view));
        QCOMPARE(terminals->panelTabs()->tabText(terminals->panelTabs()->indexOf(view)), QStringLiteral("Hello"));
        QCOMPARE(QApplication::focusWidget(), editor);
        TerminalSession* session = view->session();
        auto all = [session] { return session->text(-session->scrollbackLines(), 0, session->rows() - 1, session->columns()); };
        QTRY_VERIFY_WITH_TIMEOUT(all().contains(QStringLiteral("hello")) && all().contains(QStringLiteral("run-2")), 10000);
        // Ended: the terminal stays, and the same one runs it again.
        QTRY_VERIFY(!session->busy());
        QVERIFY(w.runTask(QStringLiteral("Hello")));
        QCOMPARE(terminals->taskTerminal(QStringLiteral("Hello")), view);
        QTRY_VERIFY_WITH_TIMEOUT(all().count(QStringLiteral("run-2")) == 2, 10000);
        QCOMPARE(terminals->views().size(), 1);

        // Still at work when run again: stopped first, then run, in the same terminal.
        QVERIFY(w.runTask(QStringLiteral("Server")));
        TerminalView* server = terminals->taskTerminal(QStringLiteral("Server"));
        QVERIFY(server && server != view);
        TerminalSession* serverSession = server->session();
        auto serverText = [serverSession] {
            return serverSession->text(-serverSession->scrollbackLines(), 0, serverSession->rows() - 1, serverSession->columns());
        };
        QTRY_VERIFY2_WITH_TIMEOUT(serverText().split(u'\n').contains(QStringLiteral("serving")) && serverSession->busy(),
                                  qPrintable(serverText()), 10000);
        QVERIFY(w.runTask(QStringLiteral("Server")));
        // What it printed, each a line of its own (the commands typed have "echo" too).
        auto served = [&serverText] { return serverText().split(u'\n').count(QStringLiteral("serving")); };
        QTRY_VERIFY2_WITH_TIMEOUT(served() == 2 && serverSession->busy(), qPrintable(serverText()), 10000);
        QCOMPARE(terminals->taskTerminal(QStringLiteral("Server")), server);
        QCOMPARE(terminals->views().size(), 2);

        // Its "cwd".
        QVERIFY(w.runTask(QStringLiteral("Where")));
        TerminalSession* where = terminals->taskTerminal(QStringLiteral("Where"))->session();
        QTRY_VERIFY_WITH_TIMEOUT(where->screenText().contains(QFileInfo(dir.filePath(QStringLiteral("sub"))).canonicalFilePath()) ||
                                     where->screenText().contains(dir.filePath(QStringLiteral("sub"))),
                                 10000);

        // Its terminal closed (its shell ended): a new one next time.
        QPointer<TerminalView> gone(view);
        session->sendText(QStringLiteral("exit\r"));
        QTRY_VERIFY(!gone);
        QVERIFY(!terminals->taskTerminal(QStringLiteral("Hello")));
        QVERIFY(w.runTask(QStringLiteral("Hello")));
        QVERIFY(terminals->taskTerminal(QStringLiteral("Hello")));

        // The file changes: read again; the editor's keys back.
        writeTasks(R"([ { "name": "Only", "command": "true" } ])");
        QTRY_COMPARE(w.tasks().size(), 1);
        QVERIFY(w.commands().action(QStringLiteral("find_next"))->shortcuts().contains(taken));
        QVERIFY(!w.runTask(QStringLiteral("Hello")));
        // In the menu.
        auto* menu = w.findChild<QMenu*>(QStringLiteral("tasksMenu"));
        QVERIFY(menu);
        emit menu->aboutToShow();
        QCOMPARE(menu->actions().first()->text(), QStringLiteral("Only"));
    }

    // TK-02: the tasks in the command palette, and the last one run again.
    void lastTaskAndPalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath(QStringLiteral(".plumacode")));
        QFile f(dir.filePath(QStringLiteral(".plumacode/tasks.jsonc")));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(R"([ { "name": "One", "command": "echo one" }, { "name": "Two", "command": "echo two" } ])");
        f.close();
        MainWindow w;
        QVERIFY(w.openFolder(dir.path()));
        QCOMPARE(w.tasks().size(), 2);
        QAction* last = w.commands().action(QStringLiteral("run_last_task"));
        QVERIFY(last);
        QVERIFY(!last->isEnabled());  // none run yet
        QVERIFY(!w.runLastTask());
        // In the palette, as "Run Task: One".
        w.showCommandPalette();
        QuickPanel* panel = w.commandPalette();
        QVERIFY(panel);
        QStringList texts;
        for (const QuickPanel::Item& item : panel->shown()) texts << item.text;
        QVERIFY2(texts.contains(QStringLiteral("Run Task: One")), qPrintable(texts.join(u'|')));
        QVERIFY(texts.contains(QStringLiteral("Run Task: Two")));
        QVERIFY(!texts.contains(QStringLiteral("Terminal: Run Last Task")));  // disabled: none run
        panel->close();
        // Run one: the last one is it.
        plumacode::Terminals* terminals = w.terminals();
        QVERIFY(w.runTask(QStringLiteral("Two")));
        QVERIFY(last->isEnabled());
        plumacode::TerminalView* two = terminals->taskTerminal(QStringLiteral("Two"));
        QVERIFY(two);
        QTRY_VERIFY(two->session()->screenText().contains(QStringLiteral("two")));
        last->trigger();
        QCOMPARE(terminals->taskTerminal(QStringLiteral("Two")), two);
        QVERIFY(!terminals->taskTerminal(QStringLiteral("One")));
        // Gone from the file: nothing to run again.
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(R"([ { "name": "One", "command": "echo one" } ])");
        f.close();
        QTRY_COMPARE(w.tasks().size(), 1);
        QVERIFY(!last->isEnabled());
        QVERIFY(!w.runLastTask());
    }

    // TK-01: Configure Tasks: the file made, with an example, and opened.
    void configureTasks() {
        QTemporaryDir dir;
        MainWindow w;
        QVERIFY(w.openFolder(dir.path()));
        w.commands().action(QStringLiteral("configure_tasks"))->trigger();
        const QString path = dir.filePath(QStringLiteral(".plumacode/tasks.jsonc"));
        QVERIFY(QFileInfo::exists(path));
        QVERIFY(w.currentDocument());
        QCOMPARE(QFileInfo(w.currentDocument()->path()).canonicalFilePath(), QFileInfo(path).canonicalFilePath());
        QTRY_COMPARE(w.tasks().size(), 1);  // the example, read once it is there
    }

    // TM-02: the side of the panel is kept with the window's session.
    void sideRemembered() {
        MainWindow::Workspace saved;
        {
            MainWindow w;
            w.show();
            QVERIFY(QTest::qWaitForWindowExposed(&w));
            QCOMPARE(w.workspace().terminalSide, QString());
            w.commands().action(QStringLiteral("terminal_panel_left"))->trigger();
            saved = w.workspace();
            QCOMPARE(saved.terminalSide, QStringLiteral("left"));
        }
        MainWindow w;
        w.restoreWorkspace(saved);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(w.terminals()->newTerminal());
        QCOMPARE(w.dockWidgetArea(w.terminals()->dock()), Qt::LeftDockWidgetArea);
    }

    // A terminal tab closed from its group: its shell hung up.
    void closeTab() {
        MainWindow w;
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        plumacode::Terminals* terminals = w.terminals();
        TerminalView* view = terminals->newTerminal();
        QVERIFY(view);
        const qint64 pid = view->session()->findChild<Pty*>()->pid();
        terminals->moveToTab(view);
        auto* group = qobject_cast<QTabWidget*>(view->parentWidget()->parentWidget());
        QVERIFY(group);
        QPointer<TerminalView> gone(view);
        emit group->tabCloseRequested(group->indexOf(view));
        QTRY_VERIFY(!gone);
        QTRY_VERIFY(::kill(pid_t(pid), 0) != 0);
        QCOMPARE(group->indexOf(gone), -1);
    }
};

QTEST_MAIN(TestTerminal)
#include "tst_terminal.moc"

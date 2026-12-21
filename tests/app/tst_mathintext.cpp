// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Math in the text, as in Notepad3 (MA-01..03): "=?" and "=" + Enter write the result, in the
// code editor and in the Markdown view; the selection's result in the status bar; the commands
// that copy it or put it in place of the selection. The evaluator itself:
// tests/core/tst_mathexpression.cpp.

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QMenuBar>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBlock>
#include <QTextCursor>

#include <Scintilla.h>

#include "app/SettingsStore.h"
#include "editor/EditorView.h"
#include "markdown/MarkdownView.h"
#include "ui/DocumentTab.h"
#include "ui/MainWindow.h"
#include "ui/StatusBar.h"

namespace {

class Window : public MainWindow {
protected:
    Answer askToSave(DocumentTab*) override { return Answer::Discard; }
};

bool writeFile(const QString& path, const QByteArray& bytes) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
}

QAction* editAction(QMainWindow* w, const QString& name) {
    for (QAction* m : w->menuBar()->actions()) {
        if (m->text().remove(u'&') != QLatin1String("Edit") || !m->menu()) continue;
        for (QAction* a : m->menu()->actions())
            if (a->text().remove(u'&') == name) return a;
    }
    return nullptr;
}

// Sets the text with the caret at the end.
void setText(EditorView* e, const QByteArray& text) {
    e->setContent(text);
    e->send(SCI_DOCUMENTEND);
}

}  // namespace

class TestMathInText : public QObject {
    Q_OBJECT

private slots:
    void init() {
        QVERIFY(dir_.isValid());
        settings_ = dir_.filePath(QStringLiteral("config/settings.jsonc"));
        QFile::remove(settings_);
        SettingsStore::setUserPathForTesting(settings_);
    }

    // MA-02: "?" after "=" gives way to the result; one undo brings back the "?".
    void questionMarkInTheEditor() {
        Window w;
        w.newDocument();
        EditorView* e = w.currentDocument()->editor();
        e->setFocus();
        setText(e, "Total: (3+4)*5=");
        QTest::keyClicks(e, QStringLiteral("?"));
        QCOMPARE(e->content(), QByteArray("Total: (3+4)*5=35"));
        // Chained on the result.
        QTest::keyClicks(e, QStringLiteral("*2=?"));
        QCOMPARE(e->content(), QByteArray("Total: (3+4)*5=35*2=70"));
        e->send(SCI_UNDO);
        QCOMPARE(e->content(), QByteArray("Total: (3+4)*5=35*2="));
        // A blank between them, as Notepad3 allows.
        setText(e, "2^10 = ");
        QTest::keyClicks(e, QStringLiteral("?"));
        QCOMPARE(e->content(), QByteArray("2^10 = 1024"));
        // No expression, or no "=": the "?" is typed.
        setText(e, "const x =");
        QTest::keyClicks(e, QStringLiteral("?"));
        QCOMPARE(e->content(), QByteArray("const x =?"));
        setText(e, "2+2");
        QTest::keyClicks(e, QStringLiteral("?"));
        QCOMPARE(e->content(), QByteArray("2+2?"));
    }

    // "=" and Enter write the result, then the new line: one undo takes back both.
    void enterInTheEditor() {
        Window w;
        w.newDocument();
        EditorView* e = w.currentDocument()->editor();
        e->setFocus();
        setText(e, "12*3=");
        QTest::keyClick(e, Qt::Key_Return);
        QCOMPARE(e->content(), QByteArray("12*3=36\n"));
        e->send(SCI_UNDO);
        QCOMPARE(e->content(), QByteArray("12*3="));
        // A line that is not one keeps its Enter alone.
        setText(e, "Title\n=====");
        QTest::keyClick(e, Qt::Key_Return);
        QCOMPARE(e->content(), QByteArray("Title\n=====\n"));
        setText(e, "let total =");
        QTest::keyClick(e, Qt::Key_Return);
        QCOMPARE(e->content(), QByteArray("let total =\n"));
    }

    void markdownView() {
        Window w;
        const QString path = dir_.filePath(QStringLiteral("notes.md"));
        QVERIFY(writeFile(path, "# Sums\n\n"));
        QVERIFY(w.openFile(path));
        DocumentTab* tab = w.currentDocument();
        plumamd::MarkdownView* view = tab->markdownView();
        QVERIFY(view);
        view->setFocus();
        QTextCursor c(view->document());
        c.movePosition(QTextCursor::End);
        view->setTextCursor(c);
        QTest::keyClicks(view, QStringLiteral("Rent 950 + 3*45 =?"));
        QCOMPARE(view->textCursor().block().text(), QStringLiteral("Rent 950 + 3*45 =1085"));
        QTest::keyClicks(view, QStringLiteral(" / 2 ="));
        QTest::keyClick(view, Qt::Key_Return);
        QVERIFY(view->text().contains(QStringLiteral("Rent 950 + 3*45 =1085 / 2 =542.5\n")));
    }

    // MA-01: the result of the selection beside the position; a click copies it; a number alone
    // says nothing; a column of numbers gives its sum.
    void statusBar() {
        Window w;
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        w.newDocument();
        EditorView* e = w.currentDocument()->editor();
        StatusBar* bar = w.statusBarWidget();
        e->setContent("price 12.5*4 euros\n10\n20\n30\n");
        e->send(SCI_SETSEL, 6, 12);  // "12.5*4"
        QTRY_COMPARE(bar->mathText(), QStringLiteral("= 50"));
        QCOMPARE(bar->mathResult(), QStringLiteral("50"));
        e->send(SCI_SETSEL, 6, 10);  // "12.5": a number alone
        QTRY_VERIFY(bar->mathText().isEmpty());
        e->send(SCI_SETSEL, 0, 5);  // "price": not an expression
        QTRY_VERIFY(bar->mathText().isEmpty());
        const sptr_t ten = e->send(SCI_POSITIONFROMLINE, 1);
        e->send(SCI_SETSEL, ten, e->send(SCI_GETLINEENDPOSITION, 3));
        QTRY_COMPARE(bar->mathText(), QStringLiteral("= 60"));
        // A rectangular selection of the column, too.
        e->send(SCI_SETRECTANGULARSELECTIONANCHOR, ten);
        e->send(SCI_SETRECTANGULARSELECTIONCARET, e->send(SCI_GETLINEENDPOSITION, 3));
        QTRY_COMPARE(bar->mathText(), QStringLiteral("= 60"));
        bar->setMathOutput(plumacode::math::Output::Hexadecimal);
        QTRY_COMPARE(bar->mathText(), QStringLiteral("= 0x3C"));
        bar->setMathOutput(plumacode::math::Output::Decimal);
        e->send(SCI_SETEMPTYSELECTION, 0);
        QTRY_VERIFY(bar->mathText().isEmpty());
    }

    // The settings: off, nothing; with the decimal comma, "1,5" and a comma in the result.
    void settings() {
        QVERIFY(writeFile(settings_, R"({ "mathEvaluate": false })"));
        {
            Window w;
            w.newDocument();
            EditorView* e = w.currentDocument()->editor();
            e->setFocus();
            setText(e, "2+2=");
            QTest::keyClicks(e, QStringLiteral("?"));
            QCOMPARE(e->content(), QByteArray("2+2=?"));
            e->send(SCI_SETSEL, 0, 3);
            QVERIFY(w.statusBarWidget()->mathText().isEmpty());
        }
        QVERIFY(writeFile(settings_, R"({ "mathDecimalSeparator": "," })"));
        Window w;
        w.newDocument();
        EditorView* e = w.currentDocument()->editor();
        e->setFocus();
        setText(e, "1,5*3=");
        QTest::keyClicks(e, QStringLiteral("?"));
        QCOMPARE(e->content(), QByteArray("1,5*3=4,5"));
    }

    // MA-03: the commands, also with the setting off.
    void commands() {
        QVERIFY(writeFile(settings_, R"({ "mathEvaluate": false })"));
        Window w;
        w.newDocument();
        EditorView* e = w.currentDocument()->editor();
        e->setContent("a sqrt(81) b");
        e->send(SCI_SETSEL, 2, 10);
        QAction* copy = editAction(&w, QStringLiteral("Copy Result of Selection"));
        QAction* replace = editAction(&w, QStringLiteral("Replace Selection with Result"));
        QVERIFY(copy && replace);
        copy->trigger();
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("9"));
        replace->trigger();
        QCOMPARE(e->content(), QByteArray("a 9 b"));
        e->send(SCI_UNDO);
        QCOMPARE(e->content(), QByteArray("a sqrt(81) b"));
        // Not an expression: the text stays.
        e->send(SCI_SETSEL, 0, 1);
        replace->trigger();
        QCOMPARE(e->content(), QByteArray("a sqrt(81) b"));
    }

private:
    QTemporaryDir dir_;
    QString settings_;
};

QTEST_MAIN(TestMathInText)
#include "tst_mathintext.moc"

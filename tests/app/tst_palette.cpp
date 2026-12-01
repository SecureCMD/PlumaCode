// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Command palette (B-04): every menu item, filtered with fuzzy matching, run with Enter.

#include <QAction>
#include <QElapsedTimer>
#include <QLineEdit>
#include <QTest>

#include <Scintilla.h>

#include "BenchFactor.h"
#include "editor/EditorView.h"
#include "ui/DocumentTab.h"
#include "ui/MainWindow.h"
#include "ui/QuickPanel.h"

namespace {

QStringList texts(const QuickPanel* panel) {
    QStringList out;
    for (const QuickPanel::Item& item : panel->shown()) out << item.text;
    return out;
}

void type(QuickPanel* panel, const QString& text) {
    QTest::keyClicks(panel->field(), text);
}

}  // namespace

class TestPalette : public QObject {
    Q_OBJECT

private slots:
    void listsEveryMenuItem() {
        MainWindow w;
        w.showCommandPalette();
        QuickPanel* p = w.commandPalette();
        QVERIFY(p && p->isOpen());
        const QStringList all = texts(p);
        // Every command but the palette itself.
        for (const CommandRegistry::Command& c : w.commands().commands()) {
            if (c.id == QLatin1String("show_command_palette")) {
                QVERIFY(!all.contains(QStringLiteral("View: Command Palette")));
                continue;
            }
            if (!c.action->isEnabled()) continue;
            QString name = c.action->text().remove(u'&');
            if (name.endsWith(u'…')) name.chop(1);
            QVERIFY2(all.contains(c.category + QStringLiteral(": ") + name), qPrintable(c.id));
        }
        // And the status bar's menus: languages, encodings, line endings.
        QVERIFY(all.contains(QStringLiteral("Language: Python")));
        QVERIFY(all.contains(QStringLiteral("Line Endings: Windows (CRLF)")) || all.join(u'\n').contains(QStringLiteral("Line Endings: ")));
        // The key is shown next to the command.
        for (const QuickPanel::Item& item : p->shown())
            if (item.text == QLatin1String("Line: Duplicate Line"))
                QCOMPARE(item.detail, w.commands().action(QStringLiteral("duplicate_line"))->shortcut().toString(QKeySequence::NativeText));
    }

    void filterAndRun() {
        MainWindow w;
        EditorView* e = w.currentDocument()->editor();
        e->setContent("one\n");
        w.showCommandPalette();
        QuickPanel* p = w.commandPalette();
        type(p, QStringLiteral("dupli"));
        QCOMPARE(texts(p).first(), QStringLiteral("Line: Duplicate Line"));
        QCOMPARE(p->currentRow(), 0);
        QTest::keyClick(p->field(), Qt::Key_Return);
        QVERIFY(!p->isOpen());
        QCOMPARE(e->content(), QByteArray("one\none\n"));

        // Arrows move through the list (and wrap); typing again starts at the top.
        w.showCommandPalette();
        QVERIFY(p->field()->text().isEmpty());
        QTest::keyClick(p->field(), Qt::Key_Up);
        QCOMPARE(p->currentRow(), int(p->shown().size()) - 1);
        QTest::keyClick(p->field(), Qt::Key_Down);
        QCOMPARE(p->currentRow(), 0);
        // Nothing matches: Enter does nothing.
        type(p, QStringLiteral("zzzzqqq"));
        QVERIFY(p->shown().isEmpty());
        QTest::keyClick(p->field(), Qt::Key_Return);
        QVERIFY(p->isOpen());
        QTest::keyClick(p->field(), Qt::Key_Escape);
        QVERIFY(!p->isOpen());
    }

    void recentCommandsComeFirst() {
        MainWindow w;
        w.showCommandPalette();
        QuickPanel* p = w.commandPalette();
        const QString first = texts(p).first();
        type(p, QStringLiteral("join lines"));
        QCOMPARE(texts(p).first(), QStringLiteral("Line: Join Lines"));
        QTest::keyClick(p->field(), Qt::Key_Return);
        w.showCommandPalette();
        QCOMPARE(texts(p).first(), QStringLiteral("Line: Join Lines"));
        QCOMPARE(texts(p).at(1), first);
        // A query that matches it too still lists it first, ahead of equally good matches.
        type(p, QStringLiteral("j"));
        QCOMPARE(texts(p).first(), QStringLiteral("Line: Join Lines"));
    }

    void focusGoesBack() {
        MainWindow w;
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        if (!QTest::qWaitForWindowActive(&w)) QSKIP("the window cannot become active on this desktop");
        EditorView* e = w.currentDocument()->editor();
        e->setFocus();
        QTRY_VERIFY(e->hasFocus());
        // Through its keys.
        QTest::keyClick(e, Qt::Key_P, Qt::ControlModifier | Qt::ShiftModifier);
        QuickPanel* p = w.commandPalette();
        QVERIFY(p && p->isOpen());
        QTRY_VERIFY(p->field()->hasFocus());
        // At the top of the editor, centred.
        QVERIFY(p->geometry().top() >= w.centralWidget()->geometry().top());
        QVERIFY(std::abs(p->geometry().center().x() - w.width() / 2) <= 1);
        QTest::keyClick(p->field(), Qt::Key_Escape);
        QVERIFY(!p->isOpen());
        QTRY_VERIFY(e->hasFocus());
        // Clicking the document closes it.
        w.showCommandPalette();
        QTRY_VERIFY(p->field()->hasFocus());
        e->setFocus();
        QTRY_VERIFY(!p->isOpen());
    }

    // B-04: < 5 ms per key press.
    void fastEnough() {
        MainWindow w;
        w.showCommandPalette();
        QuickPanel* p = w.commandPalette();
        qint64 worst = 0;
        for (const QChar c : QStringLiteral("selectocc")) {
            QElapsedTimer timer;
            timer.start();
            type(p, QString(c));
            worst = std::max(worst, timer.nsecsElapsed());
        }
        QCOMPARE(texts(p).first(), QStringLiteral("Selection: Select All Occurrences"));
        qInfo("worst key press: %.2f ms for %lld items", double(worst) / 1e6, qint64(w.commands().commands().size()));
        QVERIFY(worst < 5'000'000 * benchFactor());
    }
};

QTEST_MAIN(TestPalette)
#include "tst_palette.moc"

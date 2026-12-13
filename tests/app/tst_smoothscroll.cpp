// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// SS-01, SS-02: the editor scrolls by pixels (a trackpad), and a wheel's notches glide.

#include <QApplication>
#include <QKeyEvent>
#include <QScrollBar>
#include <QTest>
#include <QWheelEvent>

#include <Scintilla.h>

#include "core/LanguageRegistry.h"
#include "core/Theme.h"
#include "editor/EditorView.h"
#include <QElapsedTimer>
#include <QFile>

namespace {

QByteArray lines(int n) {
    QByteArray text;
    for (int i = 1; i <= n; ++i) text += "line " + QByteArray::number(i) + '\n';
    return text;
}

void trackpad(EditorView* e, int dy) {
    const QPointF at(e->viewport()->width() / 2.0, 20);
    QWheelEvent event(at, e->mapToGlobal(at.toPoint()), QPoint(0, dy), QPoint(0, dy * 3), Qt::NoButton, Qt::NoModifier,
                      Qt::ScrollUpdate, false);
    QApplication::sendEvent(e->viewport(), &event);
}

void wheel(EditorView* e, int notches) {
    const QPointF at(e->viewport()->width() / 2.0, 20);
    QWheelEvent event(at, e->mapToGlobal(at.toPoint()), QPoint(), QPoint(0, 120 * notches), Qt::NoButton, Qt::NoModifier,
                      Qt::NoScrollPhase, false);
    QApplication::sendEvent(e->viewport(), &event);
}

int lineHeight(EditorView* e) {
    return int(e->send(SCI_TEXTHEIGHT, 0));
}

}  // namespace

class TestSmoothScroll : public QObject {
    Q_OBJECT

private slots:
    void pixels() {
        EditorView e;
        e.resize(400, 300);
        e.setContent(lines(500));
        e.show();
        QVERIFY(QTest::qWaitForWindowExposed(&e));
        const int line = lineHeight(&e);
        QVERIFY(line > 4);
        const int viewportTop = e.viewport()->y();

        // Down by less than a line: the first line stays, the text goes up by so many pixels.
        trackpad(&e, -3);
        QCOMPARE(e.send(SCI_GETFIRSTVISIBLELINE), sptr_t(0));
        QCOMPARE(e.scrollOffset(), 3.0);
        QCOMPARE(e.viewport()->y(), viewportTop - 3);
        // What is under the mouse is what Scintilla says is there.
        const QPoint inViewport(60, 2 * line + 3 + line / 2);
        QCOMPARE(e.send(SCI_LINEFROMPOSITION, e.send(SCI_POSITIONFROMPOINT, inViewport.x(), inViewport.y())), sptr_t(2));

        // Past a line: Scintilla's first line moves, the rest is pixels.
        trackpad(&e, -(line + 2));
        QCOMPARE(e.send(SCI_GETFIRSTVISIBLELINE), sptr_t(1));
        QCOMPARE(e.scrollOffset(), 5.0);
        QCOMPARE(e.viewport()->y(), viewportTop - 5);
        if (const QString dir = qEnvironmentVariable("PLUMACODE_SHOTS"); !dir.isEmpty()) {
            trackpad(&e, -(line / 2));
            QTest::qWait(50);
            e.grab().save(dir + QStringLiteral("/smooth-scroll.png"));
            trackpad(&e, line / 2);
        }

        // Back up past the top: the top, whole lines again.
        trackpad(&e, 5 * line);
        QCOMPARE(e.send(SCI_GETFIRSTVISIBLELINE), sptr_t(0));
        QCOMPARE(e.scrollOffset(), 0.0);
        QCOMPARE(e.viewport()->y(), viewportTop);

        // A key: whole lines again (to the nearer).
        trackpad(&e, -(10 * line + line - 2));
        QCOMPARE(e.send(SCI_GETFIRSTVISIBLELINE), sptr_t(10));
        e.send(SCI_SETEMPTYSELECTION, e.send(SCI_POSITIONFROMLINE, 15));
        QCOMPARE(e.send(SCI_GETFIRSTVISIBLELINE), sptr_t(10));
        QTest::keyClick(&e, Qt::Key_Right);
        QCOMPARE(e.scrollOffset(), 0.0);
        QCOMPARE(e.send(SCI_GETFIRSTVISIBLELINE), sptr_t(11));
        QCOMPARE(e.viewport()->y(), viewportTop);

        // The focus going and coming back (another window, another app) says the selection
        // changed, the caret not moved: where the wheel left it stays, the caret out of view.
        e.send(SCI_SETEMPTYSELECTION, 0);
        trackpad(&e, -(20 * line + 4));
        QCOMPARE(e.send(SCI_GETFIRSTVISIBLELINE), sptr_t(31));
        e.send(SCI_SETFOCUS, 0);
        e.send(SCI_SETFOCUS, 1);
        QCoreApplication::processEvents();
        QCOMPARE(e.send(SCI_GETFIRSTVISIBLELINE), sptr_t(31));
        QCOMPARE(e.scrollOffset(), 4.0);

        // Something else scrolls (go to a line): whole lines again.
        trackpad(&e, -4);
        QVERIFY(e.scrollOffset() > 0);
        e.send(SCI_SETFIRSTVISIBLELINE, 200);
        QTRY_COMPARE(e.scrollOffset(), 0.0);
        QCOMPARE(e.viewport()->y(), viewportTop);

        // The end: as far as the last line, all of it shown.
        e.send(SCI_SETENDATLASTLINE, 1);
        trackpad(&e, -1000 * line);
        const QPoint last = e.viewport()->mapTo(&e, QPoint(0, int(e.send(SCI_POINTYFROMPOSITION, 0, e.send(SCI_POSITIONFROMLINE, 499))) + line));
        QVERIFY2(last.y() <= e.height(), qPrintable(QString::number(last.y())));
        QVERIFY(last.y() > e.height() - 2 * line);
    }

    // SS-02: three lines a notch, in a few frames rather than at once.
    void wheelNotches() {
        EditorView e;
        e.resize(400, 300);
        e.setContent(lines(500));
        e.show();
        QVERIFY(QTest::qWaitForWindowExposed(&e));
        wheel(&e, -1);
        QCOMPARE(e.send(SCI_GETFIRSTVISIBLELINE), sptr_t(0));  // not yet
        QTRY_COMPARE(e.send(SCI_GETFIRSTVISIBLELINE), sptr_t(QApplication::wheelScrollLines()));
        QTRY_COMPARE(e.scrollOffset(), 0.0);
    }

    // SS-04: a frame (a few pixels and the repaint) of a big window of coloured C++.
    void frameCost() {
        QFile source(QStringLiteral(PLUMACODE_SOURCE_DIR "/src/ui/MainWindow.cpp"));
        QVERIFY(source.open(QIODevice::ReadOnly));
        EditorView e;
        e.resize(1600, 1000);
        e.setAppearance(plumacode::Theme::builtin(false), {}, 13);
        e.setLanguage(LanguageRegistry::forPath(QStringLiteral("x.cpp")));
        e.setContent(source.readAll());
        e.show();
        QVERIFY(QTest::qWaitForWindowExposed(&e));
        e.send(SCI_COLOURISE, 0, -1);
        QElapsedTimer t;
        t.start();
        constexpr int kFrames = 300;
        for (int i = 0; i < kFrames; ++i) {
            e.scrollByPixels(3);
            e.repaint();
            e.viewport()->repaint();
        }
        const double perFrame = double(t.elapsed()) / kFrames;
        qInfo("%.2f ms a frame", perFrame);
        QVERIFY2(perFrame < 30, qPrintable(QString::number(perFrame)));
    }

    // Off: whole lines, as Scintilla does.
    void off() {
        EditorView e;
        e.resize(400, 300);
        e.setContent(lines(500));
        plumacode::Settings::Display d = e.display();
        d.smoothScrolling = false;
        e.setDisplay(d);
        e.show();
        QVERIFY(QTest::qWaitForWindowExposed(&e));
        trackpad(&e, -3);
        QCOMPARE(e.scrollOffset(), 0.0);
        wheel(&e, -1);
        QCOMPARE(e.send(SCI_GETFIRSTVISIBLELINE), sptr_t(QApplication::wheelScrollLines()));
    }
};

QTEST_MAIN(TestSmoothScroll)
#include "tst_smoothscroll.moc"

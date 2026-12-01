// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Files the system asks PlumaCode to open (macOS: Finder, the Dock, `open -a`), which arrive as
// QFileOpenEvent at launch or while it runs.

#include <QFile>
#include <QFileOpenEvent>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>

#include "app/FileOpenHandler.h"
#include "ui/DocumentTab.h"
#include "ui/MainWindow.h"

namespace {

QString write(const QTemporaryDir& dir, const QString& name, const QByteArray& bytes) {
    const QString path = dir.filePath(name);
    QFile f(path);
    if (f.open(QIODevice::WriteOnly)) f.write(bytes);
    return path;
}

bool sendOpen(const QString& path) {
    QFileOpenEvent event(path);
    return QCoreApplication::sendEvent(qApp, &event);
}

}  // namespace

class TestFileOpen : public QObject {
    Q_OBJECT

private slots:
    void filesBeforeTheWindowWait() {
        QTemporaryDir dir;
        const QString a = write(dir, QStringLiteral("a.txt"), "a\n");
        const QString b = write(dir, QStringLiteral("b.md"), "# b\n");
        FileOpenHandler handler;
        qApp->installEventFilter(&handler);
        QVERIFY(sendOpen(a));
        QVERIFY(sendOpen(b));
        QCOMPARE(handler.pending().size(), 2);
        MainWindow w;
        handler.setWindow(&w);
        QVERIFY(handler.pending().isEmpty());
        // The untitled tab was replaced by the first file.
        QCOMPARE(w.tabs()->count(), 2);
        QCOMPARE(w.documents().at(0)->fileName(), QStringLiteral("a.txt"));
        QCOMPARE(w.currentDocument()->fileName(), QStringLiteral("b.md"));
        QVERIFY(w.currentDocument()->isMarkdownView());
        qApp->removeEventFilter(&handler);
    }

    void filesWhileRunningOpenInTabs() {
        QTemporaryDir dir;
        const QString a = write(dir, QStringLiteral("a.txt"), "a\n");
        FileOpenHandler handler;
        qApp->installEventFilter(&handler);
        MainWindow w;
        handler.setWindow(&w);
        w.showMinimized();
        QVERIFY(sendOpen(a));
        QCOMPARE(w.currentDocument()->fileName(), QStringLiteral("a.txt"));
        QVERIFY(!w.isMinimized());
        // Opening it again switches to its tab instead of adding one.
        w.newDocument();
        QVERIFY(sendOpen(a));
        QCOMPARE(w.tabs()->count(), 2);
        QCOMPARE(w.currentDocument()->fileName(), QStringLiteral("a.txt"));
        qApp->removeEventFilter(&handler);
    }

    void otherUrlsAreNotOurs() {
        FileOpenHandler handler;
        qApp->installEventFilter(&handler);
        QFileOpenEvent event(QUrl(QStringLiteral("plumacode-test://something")));
        QVERIFY(!QCoreApplication::sendEvent(qApp, &event) || handler.pending().isEmpty());
        QVERIFY(handler.pending().isEmpty());
        qApp->removeEventFilter(&handler);
    }
};

QTEST_MAIN(TestFileOpen)
#include "tst_fileopen.moc"

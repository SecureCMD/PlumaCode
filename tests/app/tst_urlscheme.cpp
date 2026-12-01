// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// MAC-02, MAC-03: plumacode:// URLs from Finder's extension. Any application can launch them,
// so they are checked; "New File…" asks for a name, numbers names that are taken and never
// writes over a file; folders open with the side bar.

#include <QDir>
#include <QFile>
#include <QFileOpenEvent>
#include <QLineEdit>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>

#include "app/FileOpenHandler.h"
#include "app/NewFile.h"
#include "app/UrlRequest.h"
#include "app/WindowManager.h"
#include "ui/DocumentTab.h"
#include "ui/MainWindow.h"
#include "ui/NewFileDialog.h"

namespace {

bool writeFile(const QString& path, const QByteArray& bytes = "x\n") {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
}

QUrl url(const QString& action, const QList<std::pair<QString, QString>>& items) {
    QUrl u;
    u.setScheme(QStringLiteral("plumacode"));
    u.setHost(action);
    // Encoded as Finder's extension does: everything but letters, digits and "-._~".
    QStringList query;
    for (const auto& [key, value] : items)
        query.append(key + QLatin1Char('=') + QString::fromLatin1(QUrl::toPercentEncoding(value)));
    u.setQuery(query.join(QLatin1Char('&')));
    return u;
}

QString canonical(const QString& path) {
    return QFileInfo(path).canonicalFilePath();
}

// Answers the New File dialog with `name`, and records errors instead of showing them.
class Window : public MainWindow {
public:
    QString name = QStringLiteral("notes.md");
    int asked = 0;
    QStringList errors;

protected:
    QString askNewFile(const QString& dir) override {
        ++asked;
        return name.isEmpty() ? QString() : newfile::create(dir, newfile::uniqueName(dir, name));
    }
    void showError(const QString&, const QString& text) override { errors.append(text); }
};

}  // namespace

class TestUrlScheme : public QObject {
    Q_OBJECT

private slots:
    void init() {
        QVERIFY(dir_.isValid());
        ++count_;
        root_ = dir_.filePath(QStringLiteral("case-%1").arg(count_));
        QVERIFY(QDir().mkpath(root_ + QStringLiteral("/folder with spaces")));
        QVERIFY(writeFile(root_ + QStringLiteral("/a.txt")));
        QVERIFY(writeFile(root_ + QStringLiteral("/ñandú é.md"), "# hola\n"));
    }

    void parseOpen() {
        const QString a = root_ + QStringLiteral("/a.txt");
        const QString md = root_ + QStringLiteral("/ñandú é.md");
        const QString folder = root_ + QStringLiteral("/folder with spaces");
        UrlRequest r = UrlRequest::parse(url(QStringLiteral("open"), {{QStringLiteral("path"), a},
                                                                       {QStringLiteral("path"), md},
                                                                       {QStringLiteral("path"), folder},
                                                                       {QStringLiteral("path"), a}}));
        QCOMPARE(r.action, UrlRequest::Action::Open);
        QCOMPARE(r.paths, QStringList({canonical(a), canonical(md), canonical(folder)}));
        // Paths are made canonical ("..", ".").
        r = UrlRequest::parse(url(QStringLiteral("open"),
                                  {{QStringLiteral("path"), root_ + QStringLiteral("/folder with spaces/../a.txt")}}));
        QCOMPARE(r.paths, QStringList({canonical(a)}));
        // The scheme and the action are not case-sensitive.
        r = UrlRequest::parse(QUrl(QStringLiteral("PlumaCode://OPEN?path=") + QString::fromUtf8(QUrl::toPercentEncoding(a))));
        QCOMPARE(r.action, UrlRequest::Action::Open);
        // Relative paths, paths that do not exist, unknown parameters and long paths are
        // left out; with nothing left the request is not valid.
        r = UrlRequest::parse(url(QStringLiteral("open"), {{QStringLiteral("path"), QStringLiteral("a.txt")},
                                                            {QStringLiteral("path"), root_ + QStringLiteral("/missing.txt")},
                                                            {QStringLiteral("file"), a},
                                                            {QStringLiteral("path"), QStringLiteral("/") + QString(5000, QLatin1Char('x'))},
                                                            {QStringLiteral("path"), QString()}}));
        QCOMPARE(r.action, UrlRequest::Action::None);
        QVERIFY(r.paths.isEmpty());
        QVERIFY(!r.error.isEmpty());
    }

    void parseLimitsAndOtherActions() {
        // At most 100 parameters.
        QList<std::pair<QString, QString>> many;
        for (int i = 0; i < UrlRequest::maxParameters + 1; ++i)
            many.append({QStringLiteral("path"), root_ + QStringLiteral("/a.txt")});
        QCOMPARE(UrlRequest::parse(url(QStringLiteral("open"), many)).action, UrlRequest::Action::None);
        many.removeLast();
        QCOMPARE(UrlRequest::parse(url(QStringLiteral("open"), many)).action, UrlRequest::Action::Open);
        // Unknown actions and other schemes.
        QCOMPARE(UrlRequest::parse(QUrl(QStringLiteral("plumacode://run?cmd=rm"))).action, UrlRequest::Action::None);
        QCOMPARE(UrlRequest::parse(QUrl(QStringLiteral("plumacode://"))).action, UrlRequest::Action::None);
        QCOMPARE(UrlRequest::parse(QUrl::fromLocalFile(root_ + QStringLiteral("/a.txt"))).action, UrlRequest::Action::None);
        QVERIFY(!UrlRequest::isPlumaUrl(QUrl(QStringLiteral("https://plumacode.app"))));
    }

    void parseNewFile() {
        const QString folder = root_ + QStringLiteral("/folder with spaces");
        UrlRequest r = UrlRequest::parse(url(QStringLiteral("new-file"), {{QStringLiteral("dir"), folder}}));
        QCOMPARE(r.action, UrlRequest::Action::NewFile);
        QCOMPARE(r.dir, canonical(folder));
        // The folder must exist and be a folder.
        for (const QString& bad : {root_ + QStringLiteral("/a.txt"), root_ + QStringLiteral("/missing"),
                                   QStringLiteral("relative"), QString()}) {
            r = UrlRequest::parse(url(QStringLiteral("new-file"), {{QStringLiteral("dir"), bad}}));
            QCOMPARE(r.action, UrlRequest::Action::None);
            QVERIFY(r.dir.isEmpty());
        }
        QCOMPARE(UrlRequest::parse(QUrl(QStringLiteral("plumacode://new-file"))).action, UrlRequest::Action::None);
    }

    void names() {
        QVERIFY(newfile::nameError(QStringLiteral("new file.txt")).isEmpty());
        QVERIFY(newfile::nameError(QStringLiteral(".env")).isEmpty());
        for (const QString& bad : {QString(), QStringLiteral("  "), QStringLiteral("."), QStringLiteral(".."),
                                   QStringLiteral("a/b.txt"), QStringLiteral("a:b.txt"), QString(300, QLatin1Char('n'))})
            QVERIFY2(!newfile::nameError(bad).isEmpty(), qPrintable(bad));
        QCOMPARE(newfile::withDefaultExtension(QStringLiteral("notes")), QStringLiteral("notes.txt"));
        QCOMPARE(newfile::withDefaultExtension(QStringLiteral("notes.md")), QStringLiteral("notes.md"));
        QCOMPARE(newfile::withDefaultExtension(QStringLiteral(".env")), QStringLiteral(".env"));
        QCOMPARE(newfile::withDefaultExtension(QStringLiteral("a.tar.gz")), QStringLiteral("a.tar.gz"));
        // Taken names get a number before the extension.
        QCOMPARE(newfile::uniqueName(root_, QStringLiteral("b.txt")), QStringLiteral("b.txt"));
        QCOMPARE(newfile::uniqueName(root_, QStringLiteral("a.txt")), QStringLiteral("a 2.txt"));
        QVERIFY(writeFile(root_ + QStringLiteral("/a 2.txt")));
        QCOMPARE(newfile::uniqueName(root_, QStringLiteral("a.txt")), QStringLiteral("a 3.txt"));
        QCOMPARE(newfile::uniqueName(root_, QStringLiteral("a 2.txt")), QStringLiteral("a 3.txt"));
        QCOMPARE(newfile::uniqueName(root_, QStringLiteral("a 7.txt")), QStringLiteral("a 7.txt"));
        QVERIFY(writeFile(root_ + QStringLiteral("/.env")));
        QCOMPARE(newfile::uniqueName(root_, QStringLiteral(".env")), QStringLiteral(".env 2"));
        QVERIFY(QDir().mkpath(root_ + QStringLiteral("/Makefile")));  // a folder takes the name too
        QCOMPARE(newfile::uniqueName(root_, QStringLiteral("Makefile")), QStringLiteral("Makefile 2"));
    }

    void createNeverOverwrites() {
        QString error;
        const QString path = newfile::create(root_, QStringLiteral("new.md"), &error);
        QCOMPARE(path, QDir(root_).filePath(QStringLiteral("new.md")));
        QVERIFY(QFileInfo(path).isFile());
        QCOMPARE(QFileInfo(path).size(), 0);
        // An existing file stays as it was.
        QVERIFY(newfile::create(root_, QStringLiteral("a.txt"), &error).isEmpty());
        QVERIFY(error.contains(QStringLiteral("already exists")));
        QFile a(root_ + QStringLiteral("/a.txt"));
        QVERIFY(a.open(QIODevice::ReadOnly));
        QCOMPARE(a.readAll(), QByteArray("x\n"));
        QVERIFY(newfile::create(root_ + QStringLiteral("/missing"), QStringLiteral("x.txt"), &error).isEmpty());
        QVERIFY(newfile::create(root_, QStringLiteral("a/b"), &error).isEmpty());
    }

    void dialog() {
        NewFileDialog dialog(root_);
        QVERIFY(dialog.windowTitle().contains(QFileInfo(root_).fileName()));
        QCOMPARE(dialog.nameField()->text(), QStringLiteral("new file.txt"));
        QCOMPARE(dialog.nameField()->selectedText(), QStringLiteral("new file"));
        // Invalid names cannot be created.
        dialog.nameField()->setText(QStringLiteral("a/b"));
        QVERIFY(!dialog.createButton()->isEnabled());
        QVERIFY(!dialog.error().isEmpty());
        // Without an extension, ".txt".
        dialog.nameField()->setText(QStringLiteral("notes"));
        QVERIFY(dialog.createButton()->isEnabled());
        QVERIFY(dialog.error().isEmpty());
        dialog.createButton()->click();
        QCOMPARE(dialog.result(), int(QDialog::Accepted));
        QCOMPARE(dialog.path(), QDir(root_).filePath(QStringLiteral("notes.txt")));
        QVERIFY(QFileInfo::exists(dialog.path()));

        // The next one proposes "new file 2.txt" when "new file.txt" exists.
        QVERIFY(writeFile(root_ + QStringLiteral("/new file.txt")));
        NewFileDialog second(root_);
        QCOMPARE(second.nameField()->text(), QStringLiteral("new file 2.txt"));
        QCOMPARE(second.nameField()->selectedText(), QStringLiteral("new file 2"));
        // Taken while the dialog was open: it says so and offers the next free name.
        QVERIFY(writeFile(root_ + QStringLiteral("/new file 2.txt"), "keep\n"));
        second.createButton()->click();
        QVERIFY(second.path().isEmpty());
        QVERIFY(second.error().contains(QStringLiteral("already exists")));
        QCOMPARE(second.nameField()->text(), QStringLiteral("new file 3.txt"));
        second.createButton()->click();
        QCOMPARE(second.path(), QDir(root_).filePath(QStringLiteral("new file 3.txt")));
        QFile kept(root_ + QStringLiteral("/new file 2.txt"));
        QVERIFY(kept.open(QIODevice::ReadOnly));
        QCOMPARE(kept.readAll(), QByteArray("keep\n"));
    }

    // "New File…" in Finder: the file is created and opened; a .md opens in the live preview.
    void newFileFromFinder() {
        FileOpenHandler handler;
        qApp->installEventFilter(&handler);
        const QString folder = root_ + QStringLiteral("/folder with spaces");
        // A URL from launch waits for the window.
        QFileOpenEvent event(url(QStringLiteral("new-file"), {{QStringLiteral("dir"), folder}}));
        QVERIFY(QCoreApplication::sendEvent(qApp, &event));
        QCOMPARE(handler.pending().size(), 1);
        Window w;
        handler.setWindow(&w);
        QVERIFY(handler.pending().isEmpty());
        QTRY_COMPARE(w.asked, 1);
        const QString created = QDir(canonical(folder)).filePath(QStringLiteral("notes.md"));
        QVERIFY(QFileInfo(created).isFile());
        QCOMPARE(w.currentDocument()->path(), created);
        QVERIFY(w.currentDocument()->isMarkdownView());
        QVERIFY(!w.currentDocument()->isModified());
        // Again: "notes 2.md".
        QVERIFY(QCoreApplication::sendEvent(qApp, &event));
        QTRY_COMPARE(w.asked, 2);
        QCOMPARE(w.currentDocument()->fileName(), QStringLiteral("notes 2.md"));
        // Cancelled: nothing is created.
        w.name.clear();
        QVERIFY(QCoreApplication::sendEvent(qApp, &event));
        QTRY_COMPARE(w.asked, 3);
        QCOMPARE(QDir(folder).entryList(QDir::Files).size(), 2);
        // Not valid (a file, not a folder): ignored, nothing asked.
        QFileOpenEvent bad(url(QStringLiteral("new-file"), {{QStringLiteral("dir"), root_ + QStringLiteral("/a.txt")}}));
        QVERIFY(QCoreApplication::sendEvent(qApp, &bad));
        QTest::qWait(20);
        QCOMPARE(w.asked, 3);
        QVERIFY(w.errors.isEmpty());
        qApp->removeEventFilter(&handler);
    }

    void folderWithoutWritePermission() {
        const QString locked = root_ + QStringLiteral("/locked");
        QVERIFY(QDir().mkpath(locked));
        QFile::setPermissions(locked, QFileDevice::ReadOwner | QFileDevice::ExeOwner);
        struct Restore {
            QString path;
            ~Restore() { QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner); }
        } restore{locked};
        if (QFileInfo(locked).isWritable()) QSKIP("Permissions do not apply (running as root, or not supported).");
        Window w;
        QVERIFY(!w.newFileIn(locked));
        QCOMPARE(w.asked, 0);
        QCOMPARE(w.errors.size(), 1);
        QVERIFY(w.errors[0].contains(QStringLiteral("permission")));
        QString error;
        QVERIFY(newfile::create(locked, QStringLiteral("x.txt"), &error).isEmpty());
        QVERIFY(error.contains(QStringLiteral("permission")));
    }

    // "Open in PlumaCode": files in tabs of the active window while it is empty, a folder with
    // the side bar in a window of its own (WS-16).
    void openFromFinder() {
        WindowManager manager;
        FileOpenHandler handler;
        handler.setManager(&manager);
        MainWindow* first = manager.newWindow();
        const QString a = root_ + QStringLiteral("/a.txt");
        const QString md = root_ + QStringLiteral("/ñandú é.md");
        handler.handle(url(QStringLiteral("open"), {{QStringLiteral("path"), a}, {QStringLiteral("path"), md}}));
        QCOMPARE(first->documents().size(), 2);
        QCOMPARE(first->currentDocument()->fileName(), QStringLiteral("ñandú é.md"));
        // The window has files now: the folder goes to a new one.
        handler.handle(url(QStringLiteral("open"), {{QStringLiteral("path"), root_}}));
        QCOMPARE(manager.windows().size(), 2);
        QVERIFY(first->folder().isEmpty());
        MainWindow* folderWindow = manager.windows().last();
        QCOMPARE(folderWindow->folder(), canonical(root_));
        // The same folder again: the same window.
        handler.handle(url(QStringLiteral("open"), {{QStringLiteral("path"), root_}}));
        QCOMPARE(manager.windows().size(), 2);
        // Another one: a window of its own.
        const QString other = root_ + QStringLiteral("/folder with spaces");
        handler.handle(url(QStringLiteral("open"), {{QStringLiteral("path"), other}}));
        QCOMPARE(manager.windows().size(), 3);
        QCOMPARE(manager.windows().last()->folder(), canonical(other));
        QCOMPARE(folderWindow->folder(), canonical(root_));
        for (MainWindow* w : manager.windows()) w->setClosingForQuit();
    }

private:
    QTemporaryDir dir_;
    QString root_;
    int count_ = 0;
};

QTEST_MAIN(TestUrlScheme)
#include "tst_urlscheme.moc"

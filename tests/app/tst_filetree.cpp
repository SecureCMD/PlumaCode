// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// F-08: the side bar's tree model (FileTreeModel), on the real disk and on a file system that
// answers only when told to, as a remote one does (phase 7). QAbstractItemModelTester checks
// that every change is a consistent model change.

#include <QAbstractItemModelTester>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <deque>

#include "fs/FileSystem.h"
#include "ui/FileTreeModel.h"

using plumacode::FileEntry;
using plumacode::FileSystem;
using plumacode::FileWatcher;

namespace {

bool writeFile(const QString& path, const QByteArray& bytes = "x\n") {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
}

QStringList rows(const FileTreeModel& model, const QModelIndex& parent = {}) {
    QStringList names;
    for (int r = 0; r < model.rowCount(parent); ++r) names << model.index(r, 0, parent).data().toString();
    return names;
}

// A file system in memory that keeps each listing until deliver() is called, and reports
// changes only when told to.
class FakeFileSystem : public FileSystem {
public:
    struct Watcher : FileWatcher {
        using FileWatcher::FileWatcher;
        QStringList dirs;
        void setFiles(const QStringList&) override {}
        QStringList files() const override { return {}; }
        void addDirectory(const QString& path) override { dirs.append(path); }
        void removeDirectory(const QString& path) override { dirs.removeOne(path); }
    };

    QHash<QString, QList<FileEntry>> folders;  // path → entries
    std::deque<std::function<void()>> pending;
    QList<QPointer<Watcher>> watchers;
    int listings = 0;

    void listDirectory(const QString& path, QObject* context, EntriesCallback done) override {
        ++listings;
        pending.push_back([this, path, context = QPointer<QObject>(context), done = std::move(done)] {
            if (!context) return;
            if (folders.contains(path)) done(folders.value(path), {});
            else done({}, QStringLiteral("No such folder"));
        });
    }
    void listFiles(const QString&, const plumacode::FolderFilter&, const Cancel&, QObject*, FilesCallback, FilesCallback) override {}
    void stat(const QString&, QObject*, StatCallback) override {}
    void readFile(const QString&, QObject*, ProgressCallback, ReadCallback) override {}
    void writeFile(const QString&, const QByteArray&, const std::optional<plumacode::FileInfo>&, QObject*,
                   WriteCallback) override {}
    void createFile(const QString&, QObject*, DoneCallback) override {}
    void makeFolder(const QString&, QObject*, DoneCallback) override {}
    void rename(const QString&, const QString&, QObject*, DoneCallback) override {}
    void remove(const QString&, QObject*, DoneCallback) override {}
    void copy(const QString&, const QString&, QObject*, DoneCallback) override {}
    FileWatcher* createWatcher(QObject* parent) override {
        auto* w = new Watcher(parent);
        watchers.append(w);
        return w;
    }
    // Answers the listings asked for so far, in order.
    void deliver() {
        while (!pending.empty()) {
            auto next = std::move(pending.front());
            pending.pop_front();
            next();
        }
    }
    void changed(const QString& path) {
        for (const auto& w : watchers)
            if (w) emit w->directoryChanged(path);
    }
    QStringList watched() const {
        QStringList all;
        for (const auto& w : watchers)
            if (w) all += w->dirs;
        all.sort();
        return all;
    }
};

}  // namespace

class TestFileTree : public QObject {
    Q_OBJECT

private slots:
    void listsTheDisk() {
        QTemporaryDir dir;
        const QString root = dir.path();
        QVERIFY(writeFile(root + QStringLiteral("/b.txt")));
        QVERIFY(writeFile(root + QStringLiteral("/A.txt")));
        QVERIFY(writeFile(root + QStringLiteral("/debug.log")));
        QVERIFY(writeFile(root + QStringLiteral("/.gitignore"), "*.log\n"));
        QVERIFY(writeFile(root + QStringLiteral("/src/main.cpp")));
        QVERIFY(writeFile(root + QStringLiteral("/src/main.o")));
        QVERIFY(writeFile(root + QStringLiteral("/src/util/str.h")));
        QVERIFY(writeFile(root + QStringLiteral("/.git/HEAD")));
        QVERIFY(writeFile(root + QStringLiteral("/node_modules/x/index.js")));
#ifndef Q_OS_WIN
        QVERIFY(QFile::link(root + QStringLiteral("/src"), root + QStringLiteral("/link-to-src")));
#endif
        FileTreeModel model;
        QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        QSignalSpy rootLoaded(&model, &FileTreeModel::rootLoaded);
        model.setRoot(root);
        QVERIFY(rootLoaded.wait());
        // Folders first, then files, by name; excluded ones left out; .gitignore not applied;
        // a link to a folder is a folder.
        QStringList expected{QStringLiteral("src"), QStringLiteral(".gitignore"), QStringLiteral("A.txt"),
                             QStringLiteral("b.txt"), QStringLiteral("debug.log")};
#ifndef Q_OS_WIN
        expected.insert(0, QStringLiteral("link-to-src"));
#endif
        QCOMPARE(rows(model), expected);
        const QModelIndex src = model.index(root + QStringLiteral("/src"));
        QVERIFY(model.isDir(src));
        model.fetchMore(src);
        QTRY_COMPARE(rows(model, model.index(root + QStringLiteral("/src"))),
                     (QStringList{QStringLiteral("util"), QStringLiteral("main.cpp")}));
        QCOMPARE(model.filePath(model.index(root + QStringLiteral("/src/main.cpp"))), root + QStringLiteral("/src/main.cpp"));
        QVERIFY(!model.isDir(model.index(root + QStringLiteral("/src/main.cpp"))));

#ifndef Q_OS_WIN
        model.fetchMore(model.index(root + QStringLiteral("/link-to-src")));
        QTRY_COMPARE(model.rowCount(model.index(root + QStringLiteral("/link-to-src"))), 2);
#endif
        // Changes on disk show up in the folders listed so far, under every path they are
        // shown with.
        QVERIFY(writeFile(root + QStringLiteral("/src/new.cpp")));
        QVERIFY(QFile::remove(root + QStringLiteral("/b.txt")));
        QTRY_COMPARE(rows(model, model.index(root + QStringLiteral("/src"))),
                     (QStringList{QStringLiteral("util"), QStringLiteral("main.cpp"), QStringLiteral("new.cpp")}));
        QTRY_VERIFY(!rows(model).contains(QStringLiteral("b.txt")));
#ifndef Q_OS_WIN
        QTRY_VERIFY(rows(model, model.index(root + QStringLiteral("/link-to-src"))).contains(QStringLiteral("new.cpp")));
#endif
    }

    // Only the root is listed until a folder is expanded. (No model tester here: it expands
    // every folder to check them.)
    void foldersAreListedWhenAsked() {
        FakeFileSystem fs;
        fs.folders[QStringLiteral("/r")] = {{QStringLiteral("sub"), true}, {QStringLiteral("f"), false}};
        fs.folders[QStringLiteral("/r/sub")] = {{QStringLiteral("g"), false}};
        FileTreeModel model;
        model.setFileSystem(&fs);
        model.setRoot(QStringLiteral("/r"));
        fs.deliver();
        QCOMPARE(fs.listings, 1);
        const QModelIndex sub = model.index(QStringLiteral("/r/sub"));
        QVERIFY(model.hasChildren(sub));  // it may have some
        QCOMPARE(model.rowCount(sub), 0);
        QVERIFY(model.canFetchMore(sub));
        QVERIFY(!model.canFetchMore(model.index(QStringLiteral("/r/f"))));
        QVERIFY(!model.index(QStringLiteral("/r/sub/g")).isValid());
        QCOMPARE(fs.watched(), QStringList{"/r"});
        model.fetchMore(sub);
        QVERIFY(!model.canFetchMore(sub));  // on its way
        model.fetchMore(sub);
        QCOMPARE(fs.listings, 2);
        fs.deliver();
        QVERIFY(model.index(QStringLiteral("/r/sub/g")).isValid());
        QCOMPARE(fs.watched(), (QStringList{"/r", "/r/sub"}));
    }

    void loadListsTheFoldersDownToAPath() {
        QTemporaryDir dir;
        const QString root = dir.path();
        QVERIFY(writeFile(root + QStringLiteral("/a/b/c/file.txt")));
        FileTreeModel model;
        QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        QSignalSpy loaded(&model, &FileTreeModel::pathLoaded);
        model.setRoot(root);
        model.load(root + QStringLiteral("/a/b/c/file.txt"));
        QTRY_COMPARE(loaded.size(), 1);
        QCOMPARE(loaded.at(0).at(0).toString(), root + QStringLiteral("/a/b/c/file.txt"));
        QVERIFY(model.index(root + QStringLiteral("/a/b/c/file.txt")).isValid());
        // Already listed: at once. Not there: at once too, with no row.
        model.load(root + QStringLiteral("/a/b/c/file.txt"));
        QCOMPARE(loaded.size(), 2);
        model.load(root + QStringLiteral("/a/missing/x.txt"));
        QCOMPARE(loaded.size(), 3);
        QVERIFY(!model.index(root + QStringLiteral("/a/missing/x.txt")).isValid());
    }

    // Rows that stay keep their children, so expanded folders stay expanded; only what
    // changed is inserted or removed.
    void changesMergeInPlace() {
        FakeFileSystem fs;
        fs.folders[QStringLiteral("/r")] = {{QStringLiteral("a"), true}, {QStringLiteral("c"), true}, {QStringLiteral("f1"), false},
                                            {QStringLiteral("f3"), false}};
        fs.folders[QStringLiteral("/r/a")] = {{QStringLiteral("inner"), false}};
        FileTreeModel model;
        model.setFileSystem(&fs);
        QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        model.setRoot(QStringLiteral("/r"));
        QCOMPARE(model.rowCount(), 0);  // nothing until the file system answers
        fs.deliver();
        QCOMPARE(rows(model), (QStringList{"a", "c", "f1", "f3"}));
        model.fetchMore(model.index(QStringLiteral("/r/a")));
        fs.deliver();
        QCOMPARE(rows(model, model.index(QStringLiteral("/r/a"))), QStringList{"inner"});
        QVERIFY(fs.watched().contains(QStringLiteral("/r/a")));
        const QPersistentModelIndex a = model.index(QStringLiteral("/r/a"));
        const QPersistentModelIndex f3 = model.index(QStringLiteral("/r/f3"));

        QSignalSpy inserted(&model, &QAbstractItemModel::rowsInserted);
        QSignalSpy removed(&model, &QAbstractItemModel::rowsRemoved);
        fs.folders[QStringLiteral("/r")] = {{QStringLiteral("a"), true}, {QStringLiteral("b"), true}, {QStringLiteral("f2"), false},
                                            {QStringLiteral("f3"), false}, {QStringLiteral("f4"), false}};
        fs.changed(QStringLiteral("/r"));
        QTRY_COMPARE(fs.pending.size(), size_t(1));  // listed again once changes settle
        fs.deliver();
        QCOMPARE(rows(model), (QStringList{"a", "b", "f2", "f3", "f4"}));
        QCOMPARE(removed.size(), 1);   // c and f1, next to each other: one run
        QCOMPARE(inserted.size(), 2);  // b and f2 (one run), then f4
        // The row that stayed is the same item, children and all.
        QVERIFY(a.isValid());
        QCOMPARE(a.data().toString(), QStringLiteral("a"));
        QCOMPARE(model.rowCount(a), 1);
        QCOMPARE(f3.row(), 3);
        // A folder that goes away stops being watched, with what was listed below it.
        fs.folders[QStringLiteral("/r")] = {{QStringLiteral("f3"), false}};
        fs.changed(QStringLiteral("/r"));
        QTRY_COMPARE(fs.pending.size(), size_t(1));
        fs.deliver();
        QCOMPARE(rows(model), QStringList{"f3"});
        QVERIFY(!a.isValid());
        QCOMPARE(fs.watched(), QStringList{"/r"});
    }

    void filterChangesKeepTheTree() {
        FakeFileSystem fs;
        fs.folders[QStringLiteral("/r")] = {{QStringLiteral("docs"), true}, {QStringLiteral("src"), true},
                                            {QStringLiteral("x.md"), false}, {QStringLiteral("y.o"), false}};
        fs.folders[QStringLiteral("/r/src")] = {{QStringLiteral("a.md"), false}, {QStringLiteral("a.cpp"), false}};
        FileTreeModel model;
        model.setFileSystem(&fs);
        QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        model.setRoot(QStringLiteral("/r"));
        fs.deliver();
        QCOMPARE(rows(model), (QStringList{"docs", "src", "x.md"}));  // *.o is excluded by default
        model.fetchMore(model.index(QStringLiteral("/r/src")));
        fs.deliver();
        const QPersistentModelIndex src = model.index(QStringLiteral("/r/src"));
        plumacode::FolderFilter filter;
        filter.folderExcludes = {QStringLiteral("docs")};
        filter.fileExcludes = {QStringLiteral("*.md")};
        model.setFilter(filter);
        fs.deliver();
        QCOMPARE(rows(model), (QStringList{"src", "y.o"}));
        QCOMPARE(rows(model, src), QStringList{"a.cpp"});
        QVERIFY(src.isValid());
        // Patterns with a "/" match the path from the root.
        filter.fileExcludes = {QStringLiteral("src/*.cpp")};
        model.setFilter(filter);
        fs.deliver();
        QCOMPARE(rows(model, src), QStringList{"a.md"});
        QCOMPARE(rows(model), (QStringList{"src", "x.md", "y.o"}));
    }

    void anotherRootDropsLateListings() {
        FakeFileSystem fs;
        fs.folders[QStringLiteral("/one")] = {{QStringLiteral("old.txt"), false}};
        fs.folders[QStringLiteral("/two")] = {{QStringLiteral("new.txt"), false}};
        FileTreeModel model;
        model.setFileSystem(&fs);
        QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        QSignalSpy rootLoaded(&model, &FileTreeModel::rootLoaded);
        model.setRoot(QStringLiteral("/one"));
        model.setRoot(QStringLiteral("/two"));  // before /one answered
        fs.deliver();
        QCOMPARE(rows(model), QStringList{"new.txt"});
        QCOMPARE(rootLoaded.size(), 1);
        QCOMPARE(fs.watched(), QStringList{"/two"});
        model.setRoot(QString());
        QCOMPARE(model.rowCount(), 0);
        QVERIFY(!model.hasChildren());
        QVERIFY(fs.watched().isEmpty());
    }

    // An unreadable folder, or one that is gone, shows as empty.
    void unreadableFolderIsEmpty() {
        FakeFileSystem fs;
        fs.folders[QStringLiteral("/r")] = {{QStringLiteral("locked"), true}};
        FileTreeModel model;
        model.setFileSystem(&fs);
        QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        model.setRoot(QStringLiteral("/r"));
        fs.deliver();
        model.fetchMore(model.index(QStringLiteral("/r/locked")));
        fs.deliver();
        QVERIFY(!model.hasChildren(model.index(QStringLiteral("/r/locked"))));
        QVERIFY(!model.canFetchMore(model.index(QStringLiteral("/r/locked"))));
    }
};

QTEST_MAIN(TestFileTree)
#include "tst_filetree.moc"

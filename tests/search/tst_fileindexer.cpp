// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD
//
// Listing the files of an open folder (B-03, B-05): .gitignore files at every level, the
// repository's rules above the folder, excluded folders and files, and the time it takes with
// tens of thousands of files.

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include "search/FileIndexer.h"

using plumacode::FileIndexer;
using plumacode::FolderFilter;
using plumacode::listFiles;

namespace {

// Slower machines scale the time limits (as the other benchmarks); sanitizers only check the
// result.
double benchFactor() {
#if defined(__SANITIZE_ADDRESS__)
    return 20;
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
    return 20;
#endif
#endif
    const double f = qEnvironmentVariable("PLUMAMD_BENCH_FACTOR").toDouble();
    return f > 0 ? f : 1;
}

bool writeFile(const QString& path, const QByteArray& bytes = "x") {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
}

}  // namespace

class TestFileIndexer : public QObject {
    Q_OBJECT

private slots:
    void init() { QVERIFY(dir_.isValid()); }

    void gitIgnoreAtEveryLevel() {
        const QString root = dir_.filePath(QStringLiteral("repo"));
        QVERIFY(QDir().mkpath(root + QStringLiteral("/.git/info")));
        QVERIFY(writeFile(root + QStringLiteral("/.git/HEAD")));
        QVERIFY(writeFile(root + QStringLiteral("/.git/info/exclude"), "secret.txt\n"));
        QVERIFY(writeFile(root + QStringLiteral("/.gitignore"), "*.log\nbuild/\n/top.txt\n!important.log\n"));
        QVERIFY(writeFile(root + QStringLiteral("/README.md")));
        QVERIFY(writeFile(root + QStringLiteral("/top.txt")));
        QVERIFY(writeFile(root + QStringLiteral("/secret.txt")));
        QVERIFY(writeFile(root + QStringLiteral("/debug.log")));
        QVERIFY(writeFile(root + QStringLiteral("/important.log")));
        QVERIFY(writeFile(root + QStringLiteral("/build/out.txt")));
        QVERIFY(writeFile(root + QStringLiteral("/src/main.cpp")));
        QVERIFY(writeFile(root + QStringLiteral("/src/top.txt")));  // "/top.txt" is the root's only
        QVERIFY(writeFile(root + QStringLiteral("/src/build/gen.cpp")));  // "build/" at any depth
        QVERIFY(writeFile(root + QStringLiteral("/src/.gitignore"), "*.tmp\n!keep.log\n"));
        QVERIFY(writeFile(root + QStringLiteral("/src/x.tmp")));
        QVERIFY(writeFile(root + QStringLiteral("/src/keep.log")));
        QVERIFY(writeFile(root + QStringLiteral("/docs/x.tmp")));  // src's rules stay in src
        QVERIFY(writeFile(root + QStringLiteral("/node_modules/lib/index.js")));
        QVERIFY(writeFile(root + QStringLiteral("/src/main.o")));
        QVERIFY(writeFile(root + QStringLiteral("/.DS_Store")));

        const QStringList expected{
            QStringLiteral(".gitignore"),     QStringLiteral("important.log"), QStringLiteral("README.md"),
            QStringLiteral("docs/x.tmp"),     QStringLiteral("src/.gitignore"), QStringLiteral("src/keep.log"),
            QStringLiteral("src/main.cpp"),   QStringLiteral("src/top.txt"),
        };
        QCOMPARE(listFiles(root, FolderFilter::defaults()), expected);

        // Without .gitignore, only the excluded folders and files are left out.
        FolderFilter all = FolderFilter::defaults();
        all.gitIgnore = false;
        const QStringList everything = listFiles(root, all);
        QVERIFY(everything.contains(QStringLiteral("debug.log")));
        QVERIFY(everything.contains(QStringLiteral("build/out.txt")));
        QVERIFY(!everything.contains(QStringLiteral("node_modules/lib/index.js")));
        QVERIFY(!everything.contains(QStringLiteral("src/main.o")));
        QVERIFY(!everything.contains(QStringLiteral(".git/HEAD")));
        // Patterns with a slash are paths from the folder.
        all.folderExcludes << QStringLiteral("src/build");
        QVERIFY(!listFiles(root, all).contains(QStringLiteral("src/build/gen.cpp")));
    }

    // A folder inside a repository follows the rules of the folders above it.
    void subfolderOfARepository() {
        const QString repo = dir_.filePath(QStringLiteral("outer"));
        QVERIFY(QDir().mkpath(repo + QStringLiteral("/.git")));
        QVERIFY(writeFile(repo + QStringLiteral("/.gitignore"), "/app/gen/\n*.bak\n"));
        QVERIFY(writeFile(repo + QStringLiteral("/app/.gitignore"), "local.cfg\n"));
        QVERIFY(writeFile(repo + QStringLiteral("/app/lib/.gitignore"), "/cache\n"));
        QVERIFY(writeFile(repo + QStringLiteral("/app/lib/a.c")));
        QVERIFY(writeFile(repo + QStringLiteral("/app/lib/a.bak")));
        QVERIFY(writeFile(repo + QStringLiteral("/app/lib/local.cfg")));
        QVERIFY(writeFile(repo + QStringLiteral("/app/lib/cache/c.txt")));
        QVERIFY(writeFile(repo + QStringLiteral("/app/lib/gen/g.c")));  // not /app/gen
        QCOMPARE(listFiles(repo + QStringLiteral("/app/lib"), FolderFilter::defaults()),
                 (QStringList{QStringLiteral(".gitignore"), QStringLiteral("a.c"), QStringLiteral("gen/g.c")}));
        QVERIFY(writeFile(repo + QStringLiteral("/app/gen/x.c")));
        QVERIFY(!listFiles(repo + QStringLiteral("/app"), FolderFilter::defaults()).contains(QStringLiteral("gen/x.c")));
    }

    // A folder's .gitignore outside a repository still applies (as Sublime does).
    void outsideARepository() {
        const QString root = dir_.filePath(QStringLiteral("plain"));
        QVERIFY(writeFile(root + QStringLiteral("/.gitignore"), "*.tmp\n"));
        QVERIFY(writeFile(root + QStringLiteral("/a.txt")));
        QVERIFY(writeFile(root + QStringLiteral("/b.tmp")));
        QCOMPARE(listFiles(root, FolderFilter::defaults()), (QStringList{QStringLiteral(".gitignore"), QStringLiteral("a.txt")}));
        QVERIFY(listFiles(dir_.filePath(QStringLiteral("missing")), FolderFilter::defaults()).isEmpty());
    }

    void symbolicLinksToFoldersAreNotFollowed() {
#ifdef Q_OS_WIN
        QSKIP("Creating symbolic links needs privileges on Windows");
#else
        const QString root = dir_.filePath(QStringLiteral("links"));
        QVERIFY(writeFile(root + QStringLiteral("/real/a.txt")));
        QVERIFY(writeFile(root + QStringLiteral("/file.txt")));
        QVERIFY(QFile::link(root + QStringLiteral("/real"), root + QStringLiteral("/loop")));
        QVERIFY(QFile::link(root, root + QStringLiteral("/real/up")));
        QVERIFY(QFile::link(root + QStringLiteral("/file.txt"), root + QStringLiteral("/alias.txt")));
        QCOMPARE(listFiles(root, FolderFilter::defaults()),
                 (QStringList{QStringLiteral("alias.txt"), QStringLiteral("file.txt"), QStringLiteral("real/a.txt")}));
#endif
    }

    void indexerListsInTheBackground() {
        const QString root = dir_.filePath(QStringLiteral("indexed"));
        QVERIFY(writeFile(root + QStringLiteral("/a.txt")));
        FileIndexer indexer;
        QSignalSpy changed(&indexer, &FileIndexer::filesChanged);
        indexer.setRoot(root);
        QVERIFY(indexer.isScanning());
        QTRY_COMPARE(indexer.generation(), 1);
        QVERIFY(!indexer.isScanning());
        QCOMPARE(indexer.files(), QStringList{QStringLiteral("a.txt")});
        QCOMPARE(changed.size(), 1);
        // Again after a change.
        QVERIFY(writeFile(root + QStringLiteral("/b.txt")));
        indexer.refresh();
        QTRY_COMPARE(indexer.generation(), 2);
        QCOMPARE(indexer.files(), (QStringList{QStringLiteral("a.txt"), QStringLiteral("b.txt")}));
        // A new filter lists it again.
        FolderFilter filter = indexer.filter();
        filter.fileExcludes << QStringLiteral("b.*");
        indexer.setFilter(filter);
        QTRY_COMPARE(indexer.generation(), 3);
        QCOMPARE(indexer.files(), QStringList{QStringLiteral("a.txt")});
        // Several refreshes in a row: only the last one counts.
        indexer.refresh();
        indexer.refresh();
        QTRY_VERIFY(!indexer.isScanning());
        QCOMPARE(indexer.generation(), 4);
        // No folder: nothing.
        indexer.setRoot(QString());
        QVERIFY(indexer.files().isEmpty());
        QVERIFY(!indexer.isScanning());
        // Destroyed while listing.
        {
            FileIndexer gone;
            gone.setRoot(root);
        }
        QTest::qWait(50);
    }

    // Roadmap: a repository of about 50 000 files stays fluid.
    void fiftyThousandFiles() {
        const QString root = dir_.filePath(QStringLiteral("big"));
        const int folders = 500;
        const int perFolder = 100;
        QElapsedTimer timer;
        timer.start();
        QVERIFY(writeFile(root + QStringLiteral("/.gitignore"), "*.log\ngenerated/\n"));
        for (int d = 0; d < folders; ++d) {
            const QString folder = root + QStringLiteral("/module%1/sub%2/").arg(d / 20).arg(d % 20);
            QVERIFY(QDir().mkpath(folder));
            for (int f = 0; f < perFolder; ++f) {
                QFile file(folder + (f % 10 == 9 ? QStringLiteral("trace%1.log") : QStringLiteral("file%1.cpp")).arg(f));
                QVERIFY(file.open(QIODevice::WriteOnly));
            }
        }
        qInfo("Created %d files in %lld ms", folders * perFolder, timer.elapsed());

        timer.restart();
        const QStringList files = listFiles(root, FolderFilter::defaults());
        const qint64 ms = timer.elapsed();
        qInfo("Listed %lld files in %lld ms", qint64(files.size()), ms);
        QCOMPARE(files.size(), folders * perFolder * 9 / 10 + 1);
        QVERIFY2(ms < 1000 * benchFactor(), qPrintable(QStringLiteral("%1 ms").arg(ms)));
    }

private:
    QTemporaryDir dir_;
};

QTEST_GUILESS_MAIN(TestFileIndexer)
#include "tst_fileindexer.moc"

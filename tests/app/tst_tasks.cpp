// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// TK-01: a folder's tasks, as read from its .plumacode/tasks.jsonc.

#include <QDir>
#include <QTest>

#include "app/Tasks.h"

class TestTasks : public QObject {
    Q_OBJECT

private slots:
    void parsesTheFields() {
        QStringList problems;
        const QList<tasks::Task> list = tasks::parse(R"([
            // a comment, and a trailing comma
            { "name": "Server", "command": "python manage.py runserver 8080", "keys": "F5" },
            { "name": "Tests", "command": "python test.py", "keys": "Ctrl+Shift+T", "cwd": "backend" },
            { "name": "Plain", "command": "make" },
        ])", &problems, QStringLiteral("linux"));
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join(u'\n')));
        QCOMPARE(list.size(), 3);
        QCOMPARE(list[0].name, QStringLiteral("Server"));
        QCOMPARE(list[0].command, QStringLiteral("python manage.py runserver 8080"));
        QCOMPARE(list[0].keys, QKeySequence(Qt::Key_F5));
        QCOMPARE(list[1].keys, QKeySequence::fromString(QStringLiteral("Ctrl+Shift+T"), QKeySequence::PortableText));
        QCOMPARE(list[1].cwd, QStringLiteral("backend"));
        QVERIFY(list[2].keys.isEmpty());
    }

    void eachProblemTold() {
        QStringList problems;
        const QList<tasks::Task> list = tasks::parse(R"([
            { "name": "A", "command": "a", "keys": "F6" },
            { "name": "A", "command": "again" },
            { "command": "nameless" },
            { "name": "Empty", "command": "  " },
            { "name": "Bad keys", "command": "b", "keys": "Ctrl+Bogus" },
            { "name": "Same keys", "command": "c", "keys": "F6" },
            { "name": "Typo", "comand": "d" },
            { "name": "Where", "command": "e", "platform": "beos" },
            "F7",
        ])", &problems, QStringLiteral("linux"));
        // The good one, and the one whose keys another has (without them).
        QCOMPARE(list.size(), 2);
        QCOMPARE(list[0].name, QStringLiteral("A"));
        QCOMPARE(list[1].name, QStringLiteral("Same keys"));
        QVERIFY(list[1].keys.isEmpty());
        const QString all = problems.join(u'\n');
        QVERIFY2(problems.size() == 9, qPrintable(all));  // the typo also leaves "command" missing
        QVERIFY(all.contains(QStringLiteral("task 2: there is already a task named \"A\"")));
        QVERIFY(all.contains(QStringLiteral("task 3: \"name\" must be")));
        QVERIFY(all.contains(QStringLiteral("task 5: \"Ctrl+Bogus\" is not a key combination")));
        QVERIFY(all.contains(QStringLiteral("task 6: another task has the keys")));
        QVERIFY(all.contains(QStringLiteral("task 7: \"comand\" is not a field")));
        QVERIFY(all.contains(QStringLiteral("task 8: \"platform\" must be")));
        QVERIFY(all.contains(QStringLiteral("task 9: must be an object")));
    }

    void notAList() {
        QStringList problems;
        QVERIFY(tasks::parse(R"({ "name": "A", "command": "a" })", &problems, QStringLiteral("macos")).isEmpty());
        QCOMPARE(problems.size(), 1);
        problems.clear();
        QVERIFY(tasks::parse("[ { \"name\": ", &problems, QStringLiteral("macos")).isEmpty());
        QVERIFY(problems.first().contains(QStringLiteral("line")));
    }

    void onlyThisSystemsOnes() {
        const QByteArray jsonc = R"([
            { "name": "Mac", "command": "open .", "platform": "macos" },
            { "name": "Unix", "command": "ls", "platform": ["macos", "linux"] },
            { "name": "Any", "command": "echo" },
        ])";
        QStringList problems;
        QCOMPARE(tasks::parse(jsonc, &problems, QStringLiteral("linux")).size(), 2);
        QCOMPARE(tasks::parse(jsonc, &problems, QStringLiteral("macos")).size(), 3);
        QCOMPARE(tasks::parse(jsonc, &problems, QStringLiteral("windows")).size(), 1);
        QVERIFY(problems.isEmpty());
    }

    void whereItRuns() {
        // Absolute on every system ("/p/app" has no drive on Windows).
        const QString root = QDir::rootPath();  // "/" or "C:/"
        const QString app = root + QStringLiteral("p/app");
        tasks::Task task;
        QCOMPARE(tasks::directoryOf(task, app), app);
        task.cwd = QStringLiteral("backend/");
        QCOMPARE(tasks::directoryOf(task, app), app + QStringLiteral("/backend"));
        task.cwd = QStringLiteral("../other");
        QCOMPARE(tasks::directoryOf(task, app), root + QStringLiteral("p/other"));
        task.cwd = root + QStringLiteral("tmp");
        QCOMPARE(tasks::directoryOf(task, app), root + QStringLiteral("tmp"));
        task.cwd = QStringLiteral("~/src");
        QCOMPARE(tasks::directoryOf(task, app), QDir::homePath() + QStringLiteral("/src"));
        QCOMPARE(tasks::pathFor(app), app + QStringLiteral("/.plumacode/tasks.jsonc"));
    }

    // What Configure Tasks writes is a list of good tasks.
    void theTemplateIsValid() {
        QStringList problems;
        QCOMPARE(tasks::parse(tasks::templateJsonc(), &problems, QStringLiteral("linux")).size(), 1);
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join(u'\n')));
    }
};

QTEST_GUILESS_MAIN(TestTasks)
#include "tst_tasks.moc"

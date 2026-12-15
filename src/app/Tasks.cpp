// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "app/Tasks.h"

#include <QCoreApplication>
#include <QDir>
#include <QJsonArray>
#include <QJsonObject>
#include <QSet>

#include "core/Jsonc.h"
#include "remote/RemotePath.h"

namespace tasks {

QString pathFor(const QString& folder) { return folder + QStringLiteral("/.plumacode/tasks.jsonc"); }

QList<Task> parse(const QByteArray& jsonc, QStringList* problems, const QString& platform) {
    auto problem = [problems](const QString& text) {
        if (problems) problems->append(text);
    };
    QString error;
    const QJsonDocument document = plumacode::parseJsonc(jsonc, &error);
    if (!error.isEmpty()) {
        problem(error);
        return {};
    }
    if (!document.isArray()) {
        problem(QCoreApplication::translate("Tasks", "the file must be a list of tasks: [ { \"name\": …, \"command\": … } ]"));
        return {};
    }
    static const QStringList fields = {QStringLiteral("name"), QStringLiteral("command"), QStringLiteral("keys"),
                                       QStringLiteral("cwd"), QStringLiteral("platform")};
    static const QStringList known = {QStringLiteral("macos"), QStringLiteral("windows"), QStringLiteral("linux")};
    QList<Task> tasks;
    QSet<QString> names;
    QSet<QKeySequence> keys;
    const QJsonArray array = document.array();
    for (qsizetype i = 0; i < array.size(); ++i) {
        const QString where = QCoreApplication::translate("Tasks", "task %1").arg(i + 1);
        if (!array[i].isObject()) {
            problem(QCoreApplication::translate("Tasks", "%1: must be an object").arg(where));
            continue;
        }
        const QJsonObject object = array[i].toObject();
        bool ok = true;
        for (auto it = object.begin(); it != object.end(); ++it) {
            if (!fields.contains(it.key())) {
                problem(QCoreApplication::translate("Tasks", "%1: \"%2\" is not a field (the fields are \"name\", \"command\", \"keys\", \"cwd\" and \"platform\")")
                            .arg(where, it.key()));
                ok = false;
            }
        }
        Task task;
        task.name = object.value(QLatin1String("name")).toString().trimmed();
        task.command = object.value(QLatin1String("command")).toString();
        if (task.name.isEmpty()) {
            problem(QCoreApplication::translate("Tasks", "%1: \"name\" must be a text, the name it is shown with").arg(where));
            ok = false;
        } else if (names.contains(task.name)) {
            problem(QCoreApplication::translate("Tasks", "%1: there is already a task named \"%2\"").arg(where, task.name));
            ok = false;
        }
        if (task.command.trimmed().isEmpty()) {
            problem(QCoreApplication::translate("Tasks", "%1: \"command\" must be a text, the command to run").arg(where));
            ok = false;
        }
        if (const QJsonValue cwd = object.value(QLatin1String("cwd")); !cwd.isUndefined()) {
            if (!cwd.isString()) {
                problem(QCoreApplication::translate("Tasks", "%1: \"cwd\" must be a folder, relative to the project's or absolute").arg(where));
                ok = false;
            }
            task.cwd = cwd.toString();
        }
        if (const QJsonValue value = object.value(QLatin1String("keys")); !value.isUndefined()) {
            task.keys = QKeySequence::fromString(value.toString(), QKeySequence::PortableText);
            bool valid = value.isString() && !task.keys.isEmpty();
            for (int k = 0; k < task.keys.count(); ++k)
                if (task.keys[k].key() == Qt::Key_unknown || task.keys[k].key() == 0) valid = false;
            if (!valid) {
                problem(QCoreApplication::translate("Tasks", "%1: \"%2\" is not a key combination (as \"F5\" or \"Ctrl+Shift+B\")").arg(where, value.toString()));
                ok = false;
            }
        }
        const QJsonValue platforms = object.value(QLatin1String("platform"));
        QStringList systems;
        if (platforms.isString()) systems << platforms.toString();
        else if (platforms.isArray())
            for (const QJsonValue& v : platforms.toArray()) systems << v.toString();
        else if (!platforms.isUndefined()) systems << QString();
        for (const QString& system : systems) {
            if (!known.contains(system)) {
                problem(QCoreApplication::translate("Tasks", "%1: \"platform\" must be \"macos\", \"windows\", \"linux\" or a list of them").arg(where));
                ok = false;
                break;
            }
        }
        if (!ok) continue;
        if (!systems.isEmpty() && !systems.contains(platform)) continue;
        if (!task.keys.isEmpty() && keys.contains(task.keys)) {
            problem(QCoreApplication::translate("Tasks", "%1: another task has the keys %2 already").arg(where, task.keys.toString(QKeySequence::NativeText)));
            task.keys = {};
        }
        if (!task.keys.isEmpty()) keys.insert(task.keys);
        names.insert(task.name);
        tasks.append(task);
    }
    return tasks;
}

QString directoryOf(const Task& task, const QString& folder) {
    if (task.cwd.isEmpty()) return folder;
    // TK-03: a folder on a server: the path there ("~" is the server's home, which the agent knows).
    if (const auto remote = plumacode::remote::parse(folder)) {
        const QString& cwd = task.cwd;
        if (cwd == QLatin1String("~") || cwd.startsWith(QLatin1String("~/")) || cwd.startsWith(u'/'))
            return plumacode::remote::join(remote->destination, cwd.startsWith(u'~') ? cwd : QDir::cleanPath(cwd));
        return plumacode::remote::join(remote->destination, QDir::cleanPath(remote->path + u'/' + cwd));
    }
    QString cwd = task.cwd;
    if (cwd == QLatin1String("~") || cwd.startsWith(QLatin1String("~/"))) cwd = QDir::homePath() + cwd.mid(1);
    return QDir::cleanPath(QDir(folder).absoluteFilePath(cwd));
}

QByteArray templateJsonc() {
    return QByteArrayLiteral(
        "// This folder's tasks: commands run in a terminal of their own, from Terminal > Run Task\n"
        "// or by their keys. Run again, a task runs in the same terminal (stopping it first if it is\n"
        "// still running), and the terminal stays open when it ends, its output in sight.\n"
        "//\n"
        "//   \"name\"      the name it is shown with\n"
        "//   \"command\"   what runs, as typed in a shell\n"
        "//   \"keys\"      optional: the keys that run it, as \"F5\" or \"Ctrl+Shift+B\" (Ctrl is Command\n"
        "//               on macOS, Meta is Control); they win over the editor's own while the folder is open\n"
        "//   \"cwd\"       optional: where it runs, relative to this folder or absolute\n"
        "//   \"platform\"  optional: \"macos\", \"windows\", \"linux\" or a list of them\n"
        "[\n"
        "    { \"name\": \"Run\", \"command\": \"echo Hello from PlumaCode\", \"keys\": \"F5\" },\n"
        "]\n");
}

}  // namespace tasks

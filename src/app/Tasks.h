// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QByteArray>
#include <QKeySequence>
#include <QList>
#include <QString>
#include <QStringList>

// TK-01: a folder's tasks, in its .plumacode/tasks.jsonc: commands run in a terminal of their
// own, from the Terminal menu or by their keys. A list of objects:
//
//   { "name": "Server", "command": "python manage.py runserver 8080", "keys": "F5" }
//
// with, optionally, "cwd" (where it runs: relative to the folder, or absolute) and "platform"
// ("macos", "windows", "linux" or a list of them, as in keybindings.jsonc).
namespace tasks {

struct Task {
    QString name;
    QString command;
    QKeySequence keys;  // none if it has none
    QString cwd;        // as written; empty: the folder
};

// Where a folder keeps them.
QString pathFor(const QString& folder);

// The tasks for `platform`, the wrong ones left out, each told in `problems` (with its number
// in the list). A file that is not a list at all gives none.
QList<Task> parse(const QByteArray& jsonc, QStringList* problems, const QString& platform);

// Where a task runs: its "cwd" against the folder.
QString directoryOf(const Task& task, const QString& folder);

// What Configure Tasks puts in a new file.
QByteArray templateJsonc();

}  // namespace tasks

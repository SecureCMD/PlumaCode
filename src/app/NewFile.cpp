// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "app/NewFile.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

#include <utility>

namespace newfile {

namespace {

QString tr(const char* text) {
    return QCoreApplication::translate("NewFile", text);
}

// "notes.tar.gz" → {"notes.tar", ".gz"}; ".env" → {".env", ""}.
std::pair<QString, QString> split(const QString& name) {
    const qsizetype dot = name.lastIndexOf(QLatin1Char('.'));
    if (dot <= 0) return {name, {}};
    return {name.left(dot), name.mid(dot)};
}

}  // namespace

QString nameError(const QString& name) {
    if (name.trimmed().isEmpty()) return tr("Type a name.");
    if (name == QLatin1String(".") || name == QLatin1String(".."))
        return tr("“%1” is not a valid name.").arg(name);
    if (name.contains(QLatin1Char('/')) || name.contains(QLatin1Char(':')))
        return tr("The name cannot contain “/” or “:”.");
    if (name.contains(QChar(0))) return tr("The name contains invalid characters.");
    if (name.toUtf8().size() > 255) return tr("The name is too long.");
    return {};
}

QString withDefaultExtension(const QString& name) {
    if (!split(name).second.isEmpty() || name.startsWith(QLatin1Char('.'))) return name;
    return name + QStringLiteral(".txt");
}

QString uniqueName(const QString& dir, const QString& name) {
    const QDir folder(dir);
    if (!QFileInfo::exists(folder.filePath(name))) return name;
    auto [base, extension] = split(name);
    // "new file 2.txt" is taken: "new file 3.txt", not "new file 2 2.txt".
    int n = 2;
    static const QRegularExpression numbered(QStringLiteral("^(.+) ([0-9]{1,6})$"));
    if (const QRegularExpressionMatch m = numbered.match(base); m.hasMatch()) {
        base = m.captured(1);
        n = m.captured(2).toInt() + 1;
    }
    for (;; ++n) {
        const QString candidate = QStringLiteral("%1 %2%3").arg(base).arg(n).arg(extension);
        if (!QFileInfo::exists(folder.filePath(candidate))) return candidate;
    }
}

QString create(const QString& dir, const QString& name, QString* error) {
    auto fail = [error](const QString& text) {
        if (error) *error = text;
        return QString();
    };
    if (const QString problem = nameError(name); !problem.isEmpty()) return fail(problem);
    const QFileInfo folder(dir);
    if (!folder.isDir())
        return fail(tr("The folder %1 does not exist.").arg(QDir::toNativeSeparators(dir)));
    const QString path = QDir(dir).filePath(name);
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        if (QFileInfo::exists(path))
            return fail(tr("“%1” already exists.").arg(name));
        if (!folder.isWritable())
            return fail(tr("You do not have permission to create files in “%1”.").arg(folder.fileName()));
        return fail(tr("Cannot create “%1”: %2").arg(name, file.errorString()));
    }
    return path;
}

}  // namespace newfile

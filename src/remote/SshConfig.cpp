// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "remote/SshConfig.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

namespace plumacode::remote {

namespace {

// A config line's words: keyword and arguments, separated by spaces or one "=", with quotes.
QStringList words(const QString& line) {
    QStringList out;
    QString current;
    bool quoted = false, any = false;
    for (const QChar c : line) {
        if (c == u'"') {
            quoted = !quoted;
            any = true;
        } else if (!quoted && (c.isSpace() || (c == u'=' && out.isEmpty()))) {
            if (any) out.append(current);
            current.clear();
            any = false;
        } else {
            current += c;
            any = true;
        }
    }
    if (any) out.append(current);
    return out;
}

void read(const QString& path, QStringList& hosts, int depth) {
    QFile file(path);
    if (depth > 8 || !file.open(QIODevice::ReadOnly | QIODevice::Text)) return;
    const QString sshDir = QDir::homePath() + QStringLiteral("/.ssh");
    while (!file.atEnd()) {
        const QString line = QString::fromUtf8(file.readLine()).trimmed();
        if (line.isEmpty() || line.startsWith(u'#')) continue;
        const QStringList w = words(line);
        if (w.size() < 2) continue;
        const QString keyword = w.first().toLower();
        if (keyword == QLatin1String("host")) {
            for (qsizetype i = 1; i < w.size(); ++i) {
                const QString& name = w[i];
                if (name.contains(u'*') || name.contains(u'?') || name.startsWith(u'!')) continue;
                if (!hosts.contains(name)) hosts.append(name);
            }
        } else if (keyword == QLatin1String("include")) {
            for (qsizetype i = 1; i < w.size(); ++i) {
                QString pattern = w[i];
                if (pattern.startsWith(QLatin1String("~/"))) pattern = QDir::homePath() + pattern.mid(1);
                else if (QFileInfo(pattern).isRelative()) pattern = sshDir + u'/' + pattern;
                const QFileInfo info(pattern);
                const QDir dir = info.dir();
                QStringList files = dir.entryList({info.fileName()}, QDir::Files, QDir::Name);
                for (const QString& f : files) read(dir.filePath(f), hosts, depth + 1);
            }
        }
    }
}

}  // namespace

QStringList sshConfigHosts(const QString& configPath) {
    QStringList hosts;
    read(configPath.isEmpty() ? QDir::homePath() + QStringLiteral("/.ssh/config") : configPath, hosts, 0);
    return hosts;
}

}  // namespace plumacode::remote

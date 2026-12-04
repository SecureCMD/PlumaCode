// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "remote/Wsl.h"

#include <QProcess>
#include <QStandardPaths>

#include "remote/RemotePath.h"

namespace plumacode::remote::wsl {

namespace {
std::optional<bool> availableForTesting;
}

void setAvailableForTesting(std::optional<bool> on) { availableForTesting = on; }

bool available() {
    if (availableForTesting) return *availableForTesting;
#ifdef Q_OS_WIN
    return !QStandardPaths::findExecutable(QStringLiteral("wsl.exe")).isEmpty();
#else
    return false;
#endif
}

QStringList parseDistributions(const QByteArray& output) {
    QString text;
    // wsl.exe writes UTF-16 little-endian unless WSL_UTF8 is set: zero bytes give it away.
    if (output.size() >= 2 && output.count('\0') >= output.size() / 4) {
        qsizetype start = output.startsWith("\xFF\xFE") ? 2 : 0;
        text = QString::fromUtf16(reinterpret_cast<const char16_t*>(output.constData() + start), (output.size() - start) / 2);
    } else {
        text = QString::fromUtf8(output);
    }
    QStringList names;
    for (QString line : text.split(u'\n')) {
        line = line.trimmed();
        line.remove(QChar(0xFEFF));
        if (line.isEmpty() || !isWslDistributionName(line)) continue;
        if (line.startsWith(QLatin1String("docker-desktop"), Qt::CaseInsensitive)) continue;
        if (!names.contains(line)) names << line;
    }
    return names;
}

QStringList distributions(int timeoutMs) {
    if (!available()) return {};
    QProcess process;
    process.start(QStringLiteral("wsl.exe"), {QStringLiteral("-l"), QStringLiteral("-q")});
    if (!process.waitForFinished(timeoutMs) || process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        process.kill();
        return {};
    }
    return parseDistributions(process.readAllStandardOutput());
}

}  // namespace plumacode::remote::wsl

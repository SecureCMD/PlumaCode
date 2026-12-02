// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// SYS-01 on Windows: the extension's class in HKCU\Software\Classes, with PlumaCode's class
// (PlumaCode.File, as the installer makes it) made for the running PlumaCode.exe if it is not
// there (the .zip). A choice the user made in Windows (UserChoice) wins over the class and only
// Windows can write it, so its "Open with" window asks then.

#include "app/FileAssociations.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QWidget>

#include <iterator>
#include <string>

#include <windows.h>
#include <shlobj.h>
#include <shlwapi.h>

namespace fileassoc {

namespace {

const wchar_t* const kProgId = L"PlumaCode.File";

std::wstring wide(const QString& s) {
    return s.toStdWString();
}

QString classes(const QString& key) {
    return QStringLiteral("Software\\Classes\\") + key;
}

// A string value of HKCU (`name` "": the key's default); nullopt-like "" with `found` false.
QString readString(const QString& key, const QString& name, bool* found = nullptr) {
    wchar_t buffer[2048];
    DWORD size = sizeof(buffer);
    const LSTATUS status = RegGetValueW(HKEY_CURRENT_USER, wide(key).c_str(), name.isEmpty() ? nullptr : wide(name).c_str(),
                                        RRF_RT_REG_SZ, nullptr, buffer, &size);
    if (found) *found = status == ERROR_SUCCESS;
    return status == ERROR_SUCCESS ? QString::fromWCharArray(buffer) : QString();
}

bool writeString(const QString& key, const QString& name, const QString& value) {
    const std::wstring v = wide(value);
    return RegSetKeyValueW(HKEY_CURRENT_USER, wide(key).c_str(), name.isEmpty() ? nullptr : wide(name).c_str(), REG_SZ, v.c_str(),
                           DWORD((v.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}

bool deleteValue(const QString& key, const QString& name) {
    const LSTATUS status = RegDeleteKeyValueW(HKEY_CURRENT_USER, wide(key).c_str(), name.isEmpty() ? nullptr : wide(name).c_str());
    return status == ERROR_SUCCESS || status == ERROR_FILE_NOT_FOUND;
}

QString exe() {
    return QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
}

// PlumaCode.File, opening this PlumaCode.exe.
void ensureProgId() {
    const QString key = classes(QString::fromWCharArray(kProgId));
    const QString command = QStringLiteral("\"%1\" \"%2\"").arg(exe(), QStringLiteral("%1"));
    if (readString(key + QStringLiteral("\\shell\\open\\command"), {}) == command) return;
    writeString(key, {}, windows::textDocument());
    writeString(key + QStringLiteral("\\DefaultIcon"), {}, exe() + QStringLiteral(",0"));
    writeString(key + QStringLiteral("\\shell\\open\\command"), {}, command);
}

void notifyShell() {
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}

// The program that opens files of `extension` now.
QString opener(const QString& extension) {
    wchar_t buffer[MAX_PATH * 2];
    DWORD size = DWORD(std::size(buffer));
    const std::wstring dotted = wide(u'.' + extension);
    if (FAILED(AssocQueryStringW(ASSOCF_NONE, ASSOCSTR_EXECUTABLE, dotted.c_str(), L"open", buffer, &size))) return {};
    return QString::fromWCharArray(buffer);
}

bool opensWithMe(const QString& extension) {
    const QString program = opener(extension);
    if (program.isEmpty()) return false;
    const QString a = QFileInfo(program).canonicalFilePath();
    const QString b = QFileInfo(QCoreApplication::applicationFilePath()).canonicalFilePath();
    return !a.isEmpty() && a.compare(b, Qt::CaseInsensitive) == 0;
}

QString userChoiceKey(const QString& extension) {
    return QStringLiteral("Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts\\.%1\\UserChoice").arg(extension);
}

class WindowsSystem : public System {
public:
    QString unavailable() const override { return {}; }

    QHash<QString, bool> defaults(const QStringList& extensions) const override {
        QHash<QString, bool> out;
        for (const QString& ext : extensions) out.insert(ext, opensWithMe(ext));
        return out;
    }

    bool setDefault(const QString& extension, bool on, QString* error) override {
        const QString key = classes(u'.' + extension);
        const QString mine = QString::fromWCharArray(kProgId);
        if (on) {
            ensureProgId();
            bool found = false;
            const QString before = readString(key, {}, &found);
            if (before != mine) setPreviousHandler(extension, found && !before.isEmpty() ? before : QStringLiteral("-"));
            writeString(key + QStringLiteral("\\OpenWithProgids"), mine, {});
            writeString(key, {}, mine);
            notifyShell();
            if (opensWithMe(extension)) return true;
            // The user chose another application in Windows: only Windows' window can change it.
            const std::wstring file = wide(QStringLiteral("file.") + extension);
            OPENASINFO info{};
            info.pcszFile = file.c_str();
            info.oaifInFlags = OAIF_ALLOW_REGISTRATION | OAIF_REGISTER_EXT | OAIF_FORCE_REGISTRATION;
            QWidget* window = QApplication::activeWindow();
            SHOpenWithDialog(window ? HWND(window->winId()) : nullptr, &info);
            notifyShell();
            if (opensWithMe(extension)) return true;
            if (error) *error = windows::keepsAnother(extension);
            return false;
        }
        // Back to the class it had (or none).
        const QString before = previousHandler(extension);
        if (readString(key, {}) == mine) {
            if (before.isEmpty() || before == QLatin1String("-")) deleteValue(key, {});
            else writeString(key, {}, before);
        }
        setPreviousHandler(extension, {});
        // A choice of PlumaCode made in Windows: forgotten, so Windows asks again.
        const QString choice = readString(userChoiceKey(extension), QStringLiteral("ProgId"));
        if (choice == mine || choice.contains(QLatin1String("PlumaCode"), Qt::CaseInsensitive))
            RegDeleteTreeW(HKEY_CURRENT_USER, wide(userChoiceKey(extension)).c_str());
        notifyShell();
        if (!opensWithMe(extension)) return true;
        if (error) *error = windows::keepsPlumaCode(extension);
        return false;
    }
};

}  // namespace

System& platformSystem() {
    static WindowsSystem system;
    return system;
}

}  // namespace fileassoc

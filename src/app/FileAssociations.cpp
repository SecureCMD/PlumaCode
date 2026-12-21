// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "app/FileAssociations.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>

#if !defined(Q_OS_MACOS) && !defined(Q_OS_WIN)
#include <QMimeDatabase>
#endif

namespace fileassoc {

namespace {

System* testSystem = nullptr;

}  // namespace

namespace {

// #228: on Windows these are programs (or scripts Windows runs with a double click): PlumaCode
// never offers to open them. The context menu's "Open with PlumaCode" edits them.
QList<Group> withoutPrograms(QList<Group> groups) {
#if defined(Q_OS_WIN)
    static const QStringList programs = {QStringLiteral("bat"), QStringLiteral("cmd"), QStringLiteral("ps1"),
                                         QStringLiteral("psm1"), QStringLiteral("js"), QStringLiteral("py"),
                                         QStringLiteral("pyw")};
    for (Group& g : groups) g.extensions.removeIf([](const QString& ext) { return programs.contains(ext); });
#endif
    return groups;
}

}  // namespace

const QList<Group>& groups() {
    static const QList<Group> all = withoutPrograms({
        {QT_TRANSLATE_NOOP("FileAssociations", "Text"), {QStringLiteral("txt"), QStringLiteral("text"), QStringLiteral("log")}},
        {QT_TRANSLATE_NOOP("FileAssociations", "Markdown"), {QStringLiteral("md"), QStringLiteral("markdown")}},
        {QT_TRANSLATE_NOOP("FileAssociations", "Data and configuration"),
         {QStringLiteral("json"), QStringLiteral("jsonc"), QStringLiteral("yaml"), QStringLiteral("yml"), QStringLiteral("toml"),
          QStringLiteral("ini"), QStringLiteral("cfg"), QStringLiteral("conf"), QStringLiteral("env"), QStringLiteral("properties"),
          QStringLiteral("csv"), QStringLiteral("tsv"), QStringLiteral("xml"), QStringLiteral("xsd"), QStringLiteral("xsl"),
          QStringLiteral("plist")}},
        {QT_TRANSLATE_NOOP("FileAssociations", "Web"),
         {QStringLiteral("html"), QStringLiteral("htm"), QStringLiteral("css"), QStringLiteral("scss"), QStringLiteral("js"),
          QStringLiteral("mjs"), QStringLiteral("cjs"), QStringLiteral("jsx"), QStringLiteral("ts"), QStringLiteral("mts"),
          QStringLiteral("cts"), QStringLiteral("tsx"), QStringLiteral("vue"), QStringLiteral("svelte")}},
        {QT_TRANSLATE_NOOP("FileAssociations", "Code"),
         {QStringLiteral("c"), QStringLiteral("h"), QStringLiteral("cc"), QStringLiteral("cpp"), QStringLiteral("cxx"),
          QStringLiteral("hh"), QStringLiteral("hpp"), QStringLiteral("hxx"), QStringLiteral("ipp"), QStringLiteral("m"),
          QStringLiteral("mm"), QStringLiteral("cs"), QStringLiteral("java"), QStringLiteral("kt"), QStringLiteral("go"),
          QStringLiteral("rs"), QStringLiteral("swift"), QStringLiteral("py"), QStringLiteral("pyw"), QStringLiteral("pyi"),
          QStringLiteral("rb"), QStringLiteral("php"), QStringLiteral("pl"), QStringLiteral("lua"), QStringLiteral("r"),
          QStringLiteral("sql")}},
        {QT_TRANSLATE_NOOP("FileAssociations", "Shell and build"),
         {QStringLiteral("sh"), QStringLiteral("bash"), QStringLiteral("zsh"), QStringLiteral("ksh"), QStringLiteral("fish"),
          QStringLiteral("ps1"), QStringLiteral("psm1"), QStringLiteral("bat"), QStringLiteral("cmd"), QStringLiteral("cmake"),
          QStringLiteral("mk"), QStringLiteral("gradle"), QStringLiteral("diff"), QStringLiteral("patch")}},
        {QT_TRANSLATE_NOOP("FileAssociations", "Dotfiles"),
         {QStringLiteral("gitignore"), QStringLiteral("gitattributes"), QStringLiteral("editorconfig"), QStringLiteral("bashrc"),
          QStringLiteral("zshrc"), QStringLiteral("profile"), QStringLiteral("bash_profile"), QStringLiteral("zprofile")}},
    });
    return all;
}

QStringList allExtensions() {
    QStringList out;
    for (const Group& g : groups()) out += g.extensions;
    return out;
}

void setSystemForTesting(System* system) {
    testSystem = system;
}

System& system() {
    return testSystem ? *testSystem : platformSystem();
}

QString previousHandler(const QString& extension) {
    return QSettings().value(QStringLiteral("fileAssociations/previous/") + extension).toString();
}

void setPreviousHandler(const QString& extension, const QString& handler) {
    QSettings settings;
    if (handler.isEmpty()) settings.remove(QStringLiteral("fileAssociations/previous/") + extension);
    else settings.setValue(QStringLiteral("fileAssociations/previous/") + extension, handler);
}

namespace mac {

QString onlyTheApp() {
    return QCoreApplication::translate("FileAssociations", "Only PlumaCode.app can be the default application.");
}

QString noType(const QString& extension) {
    return QCoreApplication::translate("FileAssociations", "macOS has no type for .%1").arg(extension);
}

QString nothingToGiveBack(const QString& extension) {
    return QCoreApplication::translate("FileAssociations", "there is no application to give .%1 back to").arg(extension);
}

QString noAnswer() {
    return QCoreApplication::translate("FileAssociations", "macOS did not answer");
}

}  // namespace mac

namespace windows {

QString keepsAnother(const QString& extension) {
    return QCoreApplication::translate("FileAssociations",
                                       "Windows keeps another application for .%1: choose PlumaCode in the window Windows shows, "
                                       "with “Always”.")
        .arg(extension);
}

QString keepsPlumaCode(const QString& extension) {
    return QCoreApplication::translate("FileAssociations",
                                       "Windows keeps PlumaCode for .%1: choose another application in Settings → Apps → Default apps.")
        .arg(extension);
}

QString textDocument() {
    return QCoreApplication::translate("FileAssociations", "Text document");
}

}  // namespace windows

namespace xdg {

namespace {

// The values of `key` in the [section] of an .ini-like `content`.
QString valueIn(const QByteArray& content, const QByteArray& section, const QString& key) {
    bool in = false;
    for (QByteArray line : content.split('\n')) {
        line = line.trimmed();
        if (line.startsWith('[')) {
            in = line == '[' + section + ']';
            continue;
        }
        if (!in) continue;
        const qsizetype eq = line.indexOf('=');
        if (eq > 0 && QString::fromUtf8(line.left(eq).trimmed()) == key) return QString::fromUtf8(line.mid(eq + 1).trimmed());
    }
    return {};
}

QStringList envList(const char* name, const QStringList& fallback) {
    const QString value = qEnvironmentVariable(name);
    QStringList out;
    for (const QString& p : value.split(u':', Qt::SkipEmptyParts)) out << p;
    return out.isEmpty() ? fallback : out;
}

}  // namespace

QString defaultFor(const QString& mime, const QStringList& files, const std::function<bool(const QString&)>& exists) {
    for (const QString& path : files) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) continue;
        const QByteArray content = file.readAll();
        // defaults.list has the same section; mimeapps.list may also remove associations, which
        // does not change the default.
        for (const QString& desktop : valueIn(content, "Default Applications", mime).split(u';', Qt::SkipEmptyParts))
            if (exists(desktop.trimmed())) return desktop.trimmed();
    }
    return {};
}

QByteArray withDefault(const QByteArray& content, const QString& mime, const QString& desktop) {
    QList<QByteArray> lines = content.split('\n');
    if (!lines.isEmpty() && lines.last().isEmpty()) lines.removeLast();
    const QByteArray key = mime.toUtf8();
    const QByteArray entry = key + '=' + desktop.toUtf8() + ';';
    qsizetype section = -1;
    qsizetype end = lines.size();  // where the section ends
    for (qsizetype i = 0; i < lines.size(); ++i) {
        const QByteArray line = lines[i].trimmed();
        if (line.startsWith('[')) {
            if (section >= 0) {
                end = i;
                break;
            }
            if (line == "[Default Applications]") section = i;
        }
    }
    if (section >= 0) {
        for (qsizetype i = section + 1; i < end; ++i) {
            const QByteArray line = lines[i].trimmed();
            const qsizetype eq = line.indexOf('=');
            if (eq > 0 && line.left(eq).trimmed() == key) {
                if (desktop.isEmpty()) lines.removeAt(i);
                else lines[i] = entry;
                return lines.join('\n') + '\n';
            }
        }
        if (desktop.isEmpty()) return content;
        // At the end of the section, before its blank lines.
        qsizetype at = end;
        while (at > section + 1 && lines[at - 1].trimmed().isEmpty()) --at;
        lines.insert(at, entry);
        return lines.join('\n') + '\n';
    }
    if (desktop.isEmpty()) return content;
    QByteArray out = lines.join('\n');
    if (!out.isEmpty()) out += "\n\n";
    return out + "[Default Applications]\n" + entry + '\n';
}

QStringList listFiles() {
    const QString home = QDir::homePath();
    QStringList out;
    const QString configHome = envList("XDG_CONFIG_HOME", {home + QStringLiteral("/.config")}).first();
    out << configHome + QStringLiteral("/mimeapps.list");
    for (const QString& dir : envList("XDG_CONFIG_DIRS", {QStringLiteral("/etc/xdg")})) out << dir + QStringLiteral("/mimeapps.list");
    const QString dataHome = envList("XDG_DATA_HOME", {home + QStringLiteral("/.local/share")}).first();
    out << dataHome + QStringLiteral("/applications/mimeapps.list") << dataHome + QStringLiteral("/applications/defaults.list");
    for (const QString& dir : envList("XDG_DATA_DIRS", {QStringLiteral("/usr/local/share"), QStringLiteral("/usr/share")}))
        out << dir + QStringLiteral("/applications/mimeapps.list") << dir + QStringLiteral("/applications/defaults.list");
    return out;
}

QString userFile() {
    return listFiles().first();
}

}  // namespace xdg

#if !defined(Q_OS_MACOS) && !defined(Q_OS_WIN)

namespace {

// Linux and the other systems with XDG: the user's mimeapps.list.
class XdgSystem : public System {
public:
    static constexpr const char* kDesktop = "plumacode.desktop";

    QString unavailable() const override {
        if (QStandardPaths::locate(QStandardPaths::ApplicationsLocation, QString::fromLatin1(kDesktop)).isEmpty())
            return QCoreApplication::translate("FileAssociations",
                                               "PlumaCode's plumacode.desktop file is not installed: install the .deb package, or "
                                               "add the AppImage to your applications menu first.");
        return {};
    }

    QHash<QString, bool> defaults(const QStringList& extensions) const override {
        QHash<QString, bool> out;
        const QStringList files = xdg::listFiles();
        QHash<QString, QString> byMime;
        for (const QString& ext : extensions) {
            const QString mime = mimeOf(ext);
            if (!byMime.contains(mime)) byMime.insert(mime, xdg::defaultFor(mime, files, exists));
            out.insert(ext, byMime.value(mime) == QLatin1String(kDesktop));
        }
        return out;
    }

    bool setDefault(const QString& extension, bool on, QString* error) override {
        const QString mime = mimeOf(extension);
        QString desktop;
        if (on) {
            const QString before = xdg::defaultFor(mime, xdg::listFiles(), exists);
            if (before != QLatin1String(kDesktop)) setPreviousHandler(extension, before);
            desktop = QString::fromLatin1(kDesktop);
        } else {
            desktop = previousHandler(extension);
            if (desktop == QLatin1String(kDesktop) || !exists(desktop)) desktop.clear();
            setPreviousHandler(extension, {});
        }
        const QString path = xdg::userFile();
        QFile in(path);
        const QByteArray content = in.open(QIODevice::ReadOnly) ? in.readAll() : QByteArray();
        in.close();
        QDir().mkpath(QFileInfo(path).absolutePath());
        QSaveFile out(path);
        const QByteArray changed = xdg::withDefault(content, mime, desktop);
        if (!out.open(QIODevice::WriteOnly) || out.write(changed) != changed.size() || !out.commit()) {
            if (error) *error = out.errorString();
            return false;
        }
        return true;
    }

private:
    static QString mimeOf(const QString& extension) {
        const QMimeType type = QMimeDatabase().mimeTypeForFile(QStringLiteral("file.") + extension, QMimeDatabase::MatchExtension);
        // Unknown extensions are text to PlumaCode; without shared-mime-info every type is
        // unknown (and not even the default type: invalid).
        return !type.isValid() || type.isDefault() ? QStringLiteral("text/plain") : type.name();
    }

    static bool exists(const QString& desktop) {
        return !desktop.isEmpty() && !QStandardPaths::locate(QStandardPaths::ApplicationsLocation, desktop).isEmpty();
    }
};

}  // namespace

System& platformSystem() {
    static XdgSystem system;
    return system;
}

#endif

}  // namespace fileassoc

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "app/SettingsStore.h"

#include "core/Jsonc.h"
#include "fs/Paths.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QSaveFile>
#include <QStandardPaths>
#include <QThread>
#include <QTimer>

namespace {

// A save that fails is tried this many times, this far apart (see setValue).
constexpr int kSaveAttempts = 5;
constexpr unsigned long kSaveRetryMs = 100;

QString& testPath() {
    static QString path;
    return path;
}

// The file a user starts from: every setting, commented out, with its explanation.
QByteArray userTemplate() {
    QByteArray out =
        "// Your PlumaCode settings. Remove the // in front of a setting to change it; the\n"
        "// changes apply when you save. The values shown are the defaults.\n";
    const QList<QByteArray> lines = plumacode::Settings::defaultsJsonc().split('\n');
    bool inBody = false;
    for (QByteArray line : lines) {
        if (line.endsWith('\r')) line.chop(1);  // a checkout with CRLF line endings
        if (!inBody) {  // skip the defaults file's own header
            if (line.startsWith('{')) {
                inBody = true;
                out += "{\n";
            }
            continue;
        }
        const QByteArray trimmed = line.trimmed();
        // Everything but comments and the closing brace of the whole object is commented out
        // (nested objects too, so that the file stays valid JSON).
        if (trimmed.isEmpty() || trimmed.startsWith("//") || line == "}") {
            out += line + '\n';
            continue;
        }
        out += line.left(line.indexOf(trimmed)) + "// " + trimmed + '\n';
    }
    while (out.endsWith("\n\n")) out.chop(1);
    return out;
}

// keybindings.jsonc to start from: the defaults of every system, commented out.
QByteArray keybindingsTemplate() {
    QByteArray out =
        "// Your PlumaCode key bindings. They go on top of the defaults below: copy a line, remove\n"
        "// the // and change its keys. A binding with \"command\": \"\" unbinds its keys. On macOS,\n"
        "// Ctrl means the Command key and Meta the Control key. Changes apply when you save.\n";
    bool inBody = false;
    for (QByteArray line : Keymap::defaultsJsonc().split('\n')) {
        if (line.endsWith('\r')) line.chop(1);
        if (!inBody) {
            if (line.startsWith('[')) {
                inBody = true;
                out += "[\n";
            }
            continue;
        }
        const QByteArray trimmed = line.trimmed();
        if (trimmed.isEmpty() || trimmed.startsWith("//") || line == "]") {
            out += line + '\n';
            continue;
        }
        out += line.left(line.indexOf(trimmed)) + "// " + trimmed + '\n';
    }
    while (out.endsWith("\n\n")) out.chop(1);
    return out;
}

}  // namespace

SettingsStore::SettingsStore(const QString& path, QObject* parent) : QObject(parent), path_(path) {
    debounce_ = new QTimer(this);
    debounce_->setSingleShot(true);
    debounce_->setInterval(100);
    connect(debounce_, &QTimer::timeout, this, &SettingsStore::reload);
    settings_ = plumacode::Settings::defaults();
    reload();
}

QString SettingsStore::userPath() {
    if (!testPath().isEmpty()) return testPath();
    // Another settings file for this run (a portable setup, or trying settings out).
    if (const QString path = qEnvironmentVariable("PLUMACODE_SETTINGS"); !path.isEmpty()) return QFileInfo(path).absoluteFilePath();
#if defined(Q_OS_MACOS)
    const QString base = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
#elif defined(Q_OS_WIN)
    QString base = qEnvironmentVariable("APPDATA");
    if (base.isEmpty()) base = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
#else
    const QString base = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
#endif
    return base + QStringLiteral("/PlumaCode/settings.jsonc");
}

void SettingsStore::setUserPathForTesting(const QString& path) {
    testPath() = path;
}

QString SettingsStore::folder() const {
    return QFileInfo(path_).absolutePath();
}

QString SettingsStore::keybindingsPath() const {
    return QDir(folder()).absoluteFilePath(QStringLiteral("keybindings.jsonc"));
}

bool SettingsStore::ensureKeybindingsFile(QString* error) {
    const QString path = keybindingsPath();
    if (QFileInfo::exists(path)) return true;
    QDir().mkpath(folder());
    QSaveFile file(path);
    const QByteArray content = keybindingsTemplate();
    if (!file.open(QIODevice::WriteOnly) || file.write(content) != content.size() || !file.commit()) {
        if (error) *error = file.errorString();
        return false;
    }
    watch();
    return true;
}

void SettingsStore::reloadKeymap() {
    QStringList problems;
    QList<Keymap::Binding> user;
    QFile file(keybindingsPath());
    if (file.exists()) {
        if (!file.open(QIODevice::ReadOnly)) {
            problems << tr("Cannot read %1: %2").arg(QDir::toNativeSeparators(file.fileName()), file.errorString());
            user = userBindings_;
        } else if (const auto parsed = Keymap::parse(file.readAll(), &problems)) {
            user = *parsed;
        } else {
            user = userBindings_;  // a broken file keeps what was working until it is fixed
        }
    }
    if (user == userBindings_ && problems == keymapProblems_) return;
    userBindings_ = user;
    keymapProblems_ = problems;
    keymap_ = Keymap::defaults();
    keymap_.add(user);
    emit keymapChanged();
}

bool SettingsStore::ensureFile(QString* error) {
    if (QFileInfo::exists(path_)) return true;
    QDir().mkpath(folder());
    QSaveFile file(path_);
    const QByteArray content = userTemplate();
    if (!file.open(QIODevice::WriteOnly) || file.write(content) != content.size() || !file.commit()) {
        if (error) *error = file.errorString();
        return false;
    }
    watch();
    return true;
}

bool SettingsStore::setValue(const QStringList& path, const QJsonValue& value, QString* error) {
    if (!ensureFile(error)) return false;
    QFile file(path_);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error) *error = file.errorString();
        return false;
    }
    const std::optional<QByteArray> changed = plumacode::setJsoncValue(file.readAll(), path, value);
    file.close();
    if (!changed) {
        if (error) *error = tr("%1 has a mistake; fix it first.").arg(QDir::toNativeSeparators(path_));
        return false;
    }
    // On Windows the replace fails while another process (an antivirus, the indexer) briefly has
    // the file open, so a failed save is tried again a few times before it is reported.
    QString lastError;
    bool saved = false;
    for (int attempt = 0; attempt < kSaveAttempts && !saved; ++attempt) {
        if (attempt > 0) QThread::msleep(kSaveRetryMs);
        QSaveFile out(path_);
        saved = out.open(QIODevice::WriteOnly) && out.write(*changed) == changed->size() && out.commit();
        if (!saved) lastError = out.errorString();
    }
    if (!saved) {
        if (error) *error = lastError;
        return false;
    }
    watch();  // the file was replaced
    reload();
    return true;
}

void SettingsStore::setWorkspaceFolder(const QString& folder) {
    const QString path = folder.isEmpty() || plumacode::paths::isRemote(folder) ? QString()
                                                                                 : folder + QStringLiteral("/.plumacode/settings.jsonc");
    if (path == workspacePath_) return;
    workspacePath_ = path;
    // Most folders have no settings of their own: nothing to read again, only to watch for.
    if (workspaceContent_.isEmpty() && (path.isEmpty() || !QFileInfo::exists(path))) {
        watch();
        return;
    }
    reload();
}

void SettingsStore::reload() {
    QStringList problems;
    plumacode::Settings settings = plumacode::Settings::defaults();
    QFile file(path_);
    if (file.exists()) {
        if (!file.open(QIODevice::ReadOnly)) {
            problems << tr("Cannot read %1: %2").arg(QDir::toNativeSeparators(path_), file.errorString());
            settings = settings_;  // keep what was working
        } else if (const std::optional<plumacode::Settings> parsed =
                       plumacode::Settings::fromJsonc(file.readAll(), plumacode::Settings::defaults(), &problems)) {
            settings = *parsed;
        } else {
            settings = settings_;  // a broken file keeps what was working until it is fixed
        }
    }
    // WS-12: the folder's settings on top, for this window. Their problems are told with the
    // file's name.
    QByteArray workspaceContent;
    if (QFile workspace(workspacePath_); !workspacePath_.isEmpty() && workspace.open(QIODevice::ReadOnly)) {
        workspaceContent = workspace.readAll();
        QStringList folderProblems;
        if (const std::optional<plumacode::Settings> parsed = plumacode::Settings::fromJsonc(workspaceContent, settings, &folderProblems))
            settings = *parsed;
        for (const QString& p : std::as_const(folderProblems)) problems << QStringLiteral(".plumacode/settings.jsonc: ") + p;
    }
    // A theme file is checked here so that its problems show with the others.
    QByteArray themeContent;
    if (settings.theme == plumacode::Settings::ThemeChoice::File) {
        settings.resolveTheme(false, folder(), &problems);
        QFile theme(QDir(folder()).absoluteFilePath(settings.themeFile));
        if (theme.open(QIODevice::ReadOnly)) themeContent = theme.readAll();
    }
    const bool same = settings == settings_ && problems == problems_ && themeContent == themeContent_ &&
                      workspaceContent == workspaceContent_;
    workspaceContent_ = workspaceContent;
    settings_ = settings;
    problems_ = problems;
    themeContent_ = themeContent;
    watch();
    reloadKeymap();
    if (same) return;
    emit changed();
}

void SettingsStore::watch() {
    if (!watcher_) {
        watcher_ = new QFileSystemWatcher(this);
        connect(watcher_, &QFileSystemWatcher::fileChanged, debounce_, qOverload<>(&QTimer::start));
        connect(watcher_, &QFileSystemWatcher::directoryChanged, debounce_, qOverload<>(&QTimer::start));
    }
    // The folder too: editors save by replacing the file, and the file may not exist yet.
    QStringList wanted;
    if (QFileInfo::exists(path_)) wanted << path_;
    if (QFileInfo::exists(keybindingsPath())) wanted << keybindingsPath();
    if (QFileInfo::exists(folder())) wanted << folder();
    if (!workspacePath_.isEmpty()) {  // the file, and its folder for when it is made or replaced
        if (QFileInfo::exists(workspacePath_)) wanted << workspacePath_;
        if (const QString dir = QFileInfo(workspacePath_).absolutePath(); QFileInfo::exists(dir)) wanted << dir;
    }
    if (settings_.theme == plumacode::Settings::ThemeChoice::File) {
        const QString theme = QDir(folder()).absoluteFilePath(settings_.themeFile);
        if (QFileInfo::exists(theme)) wanted << theme;
    }
    const QStringList current = watcher_->files() + watcher_->directories();
    for (const QString& path : current)
        if (!wanted.contains(path)) watcher_->removePath(path);
    for (const QString& path : wanted)
        if (!current.contains(path)) watcher_->addPath(path);
}

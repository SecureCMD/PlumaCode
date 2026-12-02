// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QJsonValue>
#include <QObject>
#include <QString>
#include <QStringList>

#include "app/Keymap.h"
#include "core/Settings.h"

class QFileSystemWatcher;
class QTimer;

// The user's settings file (C-01) and key bindings file (C-02), in the same folder: read at
// startup, watched, and read again when they (or the theme file the settings name) change, so
// that saving them applies them at once.
class SettingsStore : public QObject {
    Q_OBJECT

public:
    // `path` is the user's settings.jsonc; it does not need to exist.
    explicit SettingsStore(const QString& path, QObject* parent = nullptr);

    // Where the user's settings live: ~/Library/Application Support/PlumaCode/settings.jsonc
    // on macOS, %APPDATA%\PlumaCode on Windows, ~/.config/PlumaCode on Linux, unless the
    // PLUMACODE_SETTINGS environment variable names another file. Tests point it elsewhere
    // with setUserPathForTesting().
    static QString userPath();
    static void setUserPathForTesting(const QString& path);

    QString path() const { return path_; }
    QString folder() const;
    const plumacode::Settings& settings() const { return settings_; }
    // What is wrong with the file, one entry per problem; empty when all is well.
    const QStringList& problems() const { return problems_; }

    // C-05: settings.jsonc's settings that are commented out with a value other than the one in
    // effect (the // left there by mistake, most likely).
    const QList<plumacode::Settings::Commented>& commentedOut() const { return commentedOut_; }

    // Creates the file, an empty object to put settings in (as VS Code's), if it does not exist yet.
    bool ensureFile(QString* error = nullptr);
    // C-05: the default settings, read-only beside the user's: written (again, if PlumaCode's
    // changed) in defaults/default-settings.jsonc in the settings folder.
    QString defaultsPath() const;
    bool ensureDefaultsFile(QString* error = nullptr);
    // Reads the files again now (changed() or keymapChanged() follow if anything changed).
    void reload();
    // WS-12: the open folder's own settings, .plumacode/settings.jsonc in it, go on top of the
    // user's for this window ("" for none, and for a folder on a server).
    void setWorkspaceFolder(const QString& folder);
    QString workspacePath() const { return workspacePath_; }
    // Sets one setting in the file (creating it if needed), keeping the rest of it and its
    // comments, and reads it again. `path`: the keys, e.g. {"markdown", "remoteImages"}.
    bool setValue(const QStringList& path, const QJsonValue& value, QString* error = nullptr);

    // keybindings.jsonc, next to settings.jsonc.
    QString keybindingsPath() const;
    // The default bindings with the user's on top.
    const Keymap& keymap() const { return keymap_; }
    // The user's bindings alone, to check their commands.
    const QList<Keymap::Binding>& userBindings() const { return userBindings_; }
    const QStringList& keymapProblems() const { return keymapProblems_; }
    // Creates keybindings.jsonc, with the defaults commented out, if it does not exist yet.
    bool ensureKeybindingsFile(QString* error = nullptr);

signals:
    // The settings or the problems changed.
    void changed();
    // The key bindings or their problems changed.
    void keymapChanged();

private:
    void watch();
    void reloadKeymap();

    QString path_;
    QString workspacePath_;  // WS-12
    QByteArray workspaceContent_;
    plumacode::Settings settings_;
    QStringList problems_;
    QList<plumacode::Settings::Commented> commentedOut_;
    QByteArray themeContent_;  // a theme file's text, to notice when only it changed
    Keymap keymap_ = Keymap::defaults();
    QList<Keymap::Binding> userBindings_;
    QStringList keymapProblems_;
    QFileSystemWatcher* watcher_ = nullptr;
    QTimer* debounce_ = nullptr;
};

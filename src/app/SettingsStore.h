// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

#include "core/Settings.h"

class QFileSystemWatcher;
class QTimer;

// The user's settings file (C-01): read at startup, watched, and read again when it (or the
// theme file it names) changes, so that saving it applies the settings at once.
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

    // Creates the file, with every setting commented out, if it does not exist yet.
    bool ensureFile(QString* error = nullptr);
    // Reads the file again now (changed() follows if anything changed).
    void reload();

signals:
    // The settings or the problems changed.
    void changed();

private:
    void watch();

    QString path_;
    plumacode::Settings settings_;
    QStringList problems_;
    QByteArray themeContent_;  // a theme file's text, to notice when only it changed
    QFileSystemWatcher* watcher_ = nullptr;
    QTimer* debounce_ = nullptr;
};

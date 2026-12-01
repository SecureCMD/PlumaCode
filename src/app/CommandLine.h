// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QString>
#include <QStringList>

#include "app/SingleInstance.h"

// MAC-05: the `plumacode` terminal command (like Sublime's `subl`). The script in
// Contents/Resources/bin runs PlumaCode with --cli first: it hands the files to the PlumaCode
// that is running, starting it if needed, without a window or Dock icon of its own.
namespace cli {

struct Options {
    OpenRequest request;
    bool help = false;
    bool version = false;
    QString error;
};

// The arguments after "--cli". Paths are made absolute from `cwd`.
Options parse(const QStringList& arguments, const QString& cwd);
QString usage();

// The --cli mode: returns the exit code.
int run(int argc, char* argv[]);

// Contents/Resources/bin/plumacode of the running app ("" if there is none).
QString scriptPath();
inline constexpr const char* defaultLink = "/usr/local/bin/plumacode";

enum class Install { Installed, NeedsAdmin, Failed };
// Links `link` to `script`, replacing a link that was there (not a file). NeedsAdmin when the
// folder cannot be written.
Install install(const QString& script, const QString& link, QString* error = nullptr);
// The same, as an administrator: macOS asks for the password.
bool installAsAdmin(const QString& script, const QString& link, QString* error = nullptr);

}  // namespace cli

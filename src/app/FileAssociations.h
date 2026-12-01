// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// SYS-01: PlumaCode as the application that opens files of an extension by default, chosen
// from the app. Each system has its own way:
//  - macOS: LaunchServices, by the extension's type (several extensions may share one: .yml and
//    .yaml are public.yaml), only from the app in its bundle.
//  - Windows: the extension's class in the user's registry (HKCU\Software\Classes); when the
//    user chose another application for it in Windows (its UserChoice), only Windows can change
//    that, so its own "Open with" window asks.
//  - Linux: the user's mimeapps.list ([Default Applications]), by the extension's MIME type, as
//    xdg-mime does; with PlumaCode's .desktop file installed.
// Turned off, the extension goes back to the application it had before, when it is known.

#pragma once

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

#include <functional>

namespace fileassoc {

// The extensions offered (without the dot), in groups. The same ones the packages declare
// (Info.plist, the Windows installer, the .desktop file): a test checks it.
struct Group {
    const char* name;  // QT_TR_NOOP: translate with QCoreApplication::translate("FileAssociations", …)
    QStringList extensions;
};
const QList<Group>& groups();
QStringList allExtensions();

class System {
public:
    virtual ~System() = default;
    // "" when PlumaCode can be made the default here; otherwise why it cannot.
    virtual QString unavailable() const = 0;
    // Whether PlumaCode opens files of `extension` now, for each of them.
    virtual QHash<QString, bool> defaults(const QStringList& extensions) const = 0;
    // `on`: PlumaCode opens them; off: the application before. False, with `error`, if it could
    // not be done (or the person said no in the system's own window).
    virtual bool setDefault(const QString& extension, bool on, QString* error) = 0;
};

// The running system's (or the one for tests).
System& system();
// The running system's: one for each system, in its own file.
System& platformSystem();
// Tests: another (nullptr: the system's again).
void setSystemForTesting(System* system);

// The application an extension had before PlumaCode, kept to give it back (an id: a bundle
// identifier, a .desktop file, a registry class).
QString previousHandler(const QString& extension);
void setPreviousHandler(const QString& extension, const QString& handler);

// macOS's and Windows' messages, here so that the translations (updated on any system, and
// checked on Linux) have them.
namespace mac {
QString onlyTheApp();
QString noType(const QString& extension);
QString nothingToGiveBack(const QString& extension);
QString noAnswer();
}  // namespace mac

namespace windows {
QString keepsAnother(const QString& extension);
QString keepsPlumaCode(const QString& extension);
QString textDocument();
}  // namespace windows

namespace xdg {

// Linux, here so that it is tested everywhere. The default application of `mime` from the
// mimeapps.list and defaults.list files `files` (in their order of precedence: the first that
// names one whose .desktop file `exists` wins).
QString defaultFor(const QString& mime, const QStringList& files, const std::function<bool(const QString&)>& exists);
// `content` (a mimeapps.list) with `desktop` as the default for `mime` ("" removes it).
QByteArray withDefault(const QByteArray& content, const QString& mime, const QString& desktop);
// The files in their order (XDG_CONFIG_HOME, XDG_CONFIG_DIRS, XDG_DATA_HOME/applications,
// XDG_DATA_DIRS/applications).
QStringList listFiles();
// The user's, where defaults are written.
QString userFile();

}  // namespace xdg

}  // namespace fileassoc

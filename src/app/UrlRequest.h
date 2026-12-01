// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QString>
#include <QStringList>

class QUrl;

// A `plumacode://` URL (MAC-02, MAC-03): what Finder's extension asks for. Any application or
// web page can launch these URLs, so they are checked here and never trusted:
// - `plumacode://open?path=/a&path=/b` opens files or folders to look at them; it never runs,
//   sends or changes anything;
// - `plumacode://new-file?dir=/folder` asks for a name before creating anything.
// Paths must be absolute and exist, and they are made canonical. At most 100 parameters and
// 4 KB per path; unknown actions and parameters are ignored.
struct UrlRequest {
    enum class Action { None, Open, NewFile };

    Action action = Action::None;
    QStringList paths;  // Open: canonical paths of files and folders that exist
    QString dir;        // NewFile: the canonical folder
    QString error;      // why the request is not valid (with Action::None)

    static constexpr int maxParameters = 100;
    static constexpr int maxPathBytes = 4096;

    static bool isPlumaUrl(const QUrl& url);
    static UrlRequest parse(const QUrl& url);
};

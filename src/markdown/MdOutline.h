// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QList>
#include <QString>
#include <QStringView>

namespace plumamd {

// The headings of a document (MD-11), for the outline panel.
struct OutlineHeading {
    int level = 1;    // 1-6
    int line = 0;     // 0-based line of the heading (the text line of a setext heading)
    QString text;     // as written, inline markup included
    bool operator==(const OutlineHeading&) const = default;
};

QList<OutlineHeading> outline(QStringView markdown);

// The destination of the link (inline, reference or autolink) that contains the character at
// `offset` in `markdown`, unescaped; empty if there is none.
QString linkAt(QStringView markdown, int offset);

}  // namespace plumamd

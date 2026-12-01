// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// E-09: colour codes written as in CSS (#RGB, #RGBA, #RRGGBB, #RRGGBBAA), found in a text so
// that the code editor and the Markdown view can show each one in its colour.

#pragma once

#include <QList>
#include <QStringView>

namespace plumacode::colours {

struct ColourCode {
    qsizetype start = 0;  // of the '#'
    qsizetype length = 7;
    quint32 colour = 0;   // 0xRRGGBB
    int alpha = 255;
};

// The colour codes in `text`: a '#' and 3, 4, 6 or 8 hex digits, not inside a longer word or
// number ("a#123456", "#12345" and "&#123456;" are not codes). A short code of decimal digits
// only is more often an issue or a number ("fixes #123"): it counts when its digits are all the
// same (#000, #333, #9999).
QList<ColourCode> find(QStringView text);

// The code's colour as it looks over `background` (0xRRGGBB): its alpha blended in.
quint32 over(const ColourCode& code, quint32 background);

// Black (0x000000) or white (0xFFFFFF), whichever reads better on `background` (0xRRGGBB).
quint32 textOn(quint32 background);

}  // namespace plumacode::colours

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD
//
// E-09: colour codes written as #RRGGBB, found in a text so that the code editor and the
// Markdown view can show each one in its colour.

#pragma once

#include <QList>
#include <QStringView>

namespace plumacode::colours {

struct ColourCode {
    qsizetype start = 0;  // of the '#'
    qsizetype length = 7;
    quint32 colour = 0;  // 0xRRGGBB
};

// The #RRGGBB codes in `text`: a '#' and six hex digits, not inside a longer word or number
// ("a#123456", "#1234567" and "#12345678" are not codes).
QList<ColourCode> find(QStringView text);

// Black (0x000000) or white (0xFFFFFF), whichever reads better on `background` (0xRRGGBB).
quint32 textOn(quint32 background);

}  // namespace plumacode::colours

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "core/ColourCodes.h"

#include <cmath>

namespace plumacode::colours {

namespace {

int hexValue(QChar c) {
    const char16_t u = c.unicode();
    if (u >= u'0' && u <= u'9') return u - u'0';
    if (u >= u'a' && u <= u'f') return u - u'a' + 10;
    if (u >= u'A' && u <= u'F') return u - u'A' + 10;
    return -1;
}

bool isWordChar(QChar c) {
    return c.isLetterOrNumber() || c == u'_';
}

}  // namespace

QList<ColourCode> find(QStringView text) {
    QList<ColourCode> codes;
    const qsizetype n = text.size();
    for (qsizetype i = text.indexOf(u'#'); i >= 0 && i + 7 <= n; i = text.indexOf(u'#', i + 1)) {
        if (i > 0 && (isWordChar(text[i - 1]) || text[i - 1] == u'#' || text[i - 1] == u'&')) continue;  // "&#123456;"
        quint32 rgb = 0;
        qsizetype k = 1;
        for (; k <= 6; ++k) {
            const int v = hexValue(text[i + k]);
            if (v < 0) break;
            rgb = (rgb << 4) | quint32(v);
        }
        if (k <= 6) continue;
        if (i + 7 < n && (isWordChar(text[i + 7]) || text[i + 7] == u'#')) continue;
        codes.append({i, 7, rgb});
        i += 6;
    }
    return codes;
}

quint32 textOn(quint32 background) {
    // Relative luminance (WCAG): black on light colours, white on dark ones.
    auto channel = [](int v) {
        const double c = v / 255.0;
        return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
    };
    const double l = 0.2126 * channel(int(background >> 16) & 0xFF) + 0.7152 * channel(int(background >> 8) & 0xFF) +
                     0.0722 * channel(int(background) & 0xFF);
    // The luminance where black and white contrast the same.
    return l > 0.179 ? 0x000000 : 0xFFFFFF;
}

}  // namespace plumacode::colours

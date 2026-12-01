// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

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
    for (qsizetype i = text.indexOf(u'#'); i >= 0 && i + 4 <= n; i = text.indexOf(u'#', i + 1)) {
        if (i > 0 && (isWordChar(text[i - 1]) || text[i - 1] == u'#' || text[i - 1] == u'&')) continue;  // "&#123456;"
        qsizetype digits = 0;
        bool decimal = true;
        while (i + 1 + digits < n && digits < 9 && hexValue(text[i + 1 + digits]) >= 0) {
            decimal = decimal && text[i + 1 + digits].isDigit();
            ++digits;
        }
        if (digits != 3 && digits != 4 && digits != 6 && digits != 8) continue;
        const qsizetype end = i + 1 + digits;
        if (end < n && (isWordChar(text[end]) || text[end] == u'#')) continue;
        const QStringView hex = text.sliced(i + 1, digits);
        if (digits <= 4 && decimal && hex.count(hex[0]) != digits) continue;  // "#123": an issue
        auto value = [&](qsizetype at, bool shortForm) {
            return shortForm ? hexValue(hex[at]) * 17 : hexValue(hex[2 * at]) * 16 + hexValue(hex[2 * at + 1]);
        };
        const bool shortForm = digits <= 4;
        ColourCode code;
        code.start = i;
        code.length = 1 + digits;
        code.colour = quint32(value(0, shortForm)) << 16 | quint32(value(1, shortForm)) << 8 | quint32(value(2, shortForm));
        if (digits == 4 || digits == 8) code.alpha = value(3, shortForm);
        codes.append(code);
        i = end - 1;
    }
    return codes;
}

quint32 over(const ColourCode& code, quint32 background) {
    auto mix = [&](int shift) {
        const int top = int(code.colour >> shift) & 0xFF;
        const int bottom = int(background >> shift) & 0xFF;
        return quint32((top * code.alpha + bottom * (255 - code.alpha) + 127) / 255) << shift;
    };
    return mix(16) | mix(8) | mix(0);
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

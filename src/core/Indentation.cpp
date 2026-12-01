// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "core/Indentation.h"

#include <array>
#include <cstdlib>

namespace plumacode {

std::optional<Indentation> detectIndentation(QByteArrayView text, int maxLines) {
    constexpr int kMaxWidth = 8;
    int tabLines = 0;
    int spaceLines = 0;
    std::array<int, kMaxWidth + 1> changes{};  // changes[n]: lines indented n more or less than the last
    int previous = 0;  // spaces before the previous line that counts; -1 after a tab-indented line

    qsizetype pos = 0;
    for (int line = 0; line < maxLines && pos < text.size(); ++line) {
        qsizetype end = text.indexOf('\n', pos);
        if (end < 0) end = text.size();
        const QByteArrayView row = text.sliced(pos, end - pos);
        pos = end + 1;

        qsizetype spaces = 0;
        while (spaces < row.size() && row[spaces] == ' ') ++spaces;
        if (spaces == row.size() || row[spaces] == '\r') continue;  // blank lines say nothing
        if (row[spaces] == '\t') {
            if (spaces == 0) {
                ++tabLines;
                previous = -1;
            }
            continue;  // spaces then a tab: alignment, not indentation
        }
        // " * text" continues a block comment: one space of alignment, not a level.
        if (row[spaces] == '*' && spaces % 2 == 1) continue;
        if (spaces > 0) ++spaceLines;
        if (previous >= 0) {
            const int change = std::abs(int(spaces) - previous);
            if (change > 0 && change <= kMaxWidth) ++changes[size_t(change)];
        }
        previous = int(spaces);
    }

    if (tabLines == 0 && spaceLines == 0) return std::nullopt;
    if (tabLines > spaceLines) return Indentation{true, 0};
    // The most frequent change; changes of one space are alignment more often than not, so
    // they count only when there is nothing else. Ties go to the smaller width.
    int width = 0;
    for (int n = 2; n <= kMaxWidth; ++n)
        if (changes[size_t(n)] > (width ? changes[size_t(width)] : 0)) width = n;
    if (width == 0 && changes[1] > 0) width = 1;
    if (width == 0) return std::nullopt;  // indented lines, but no level change to measure
    return Indentation{false, width};
}

}  // namespace plumacode

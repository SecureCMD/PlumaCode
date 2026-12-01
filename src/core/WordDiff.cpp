// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "core/WordDiff.h"

#include <vector>

namespace plumacode::worddiff {

namespace {

constexpr qsizetype kMaxTokens = 400;

bool wordByte(char c) {
    const auto u = static_cast<unsigned char>(c);
    return u >= 0x80 || (u >= '0' && u <= '9') || (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') || u == '_';
}

bool spaceByte(char c) { return c == ' ' || c == '\t'; }

QList<Range> tokens(QByteArrayView line) {
    QList<Range> list;
    qsizetype i = 0;
    while (i < line.size()) {
        const qsizetype start = i;
        if (wordByte(line[i])) {
            while (i < line.size() && wordByte(line[i])) ++i;
        } else if (spaceByte(line[i])) {
            while (i < line.size() && spaceByte(line[i])) ++i;
        } else {
            ++i;
        }
        list.append({start, i - start});
    }
    return list;
}

// Adjacent ranges joined, and ranges of only spaces between two changed ones folded in.
void add(QList<Range>& out, const Range& r) {
    if (!out.isEmpty() && out.last().start + out.last().length == r.start) out.last().length += r.length;
    else out.append(r);
}

}  // namespace

Changes compare(QByteArrayView before, QByteArrayView after) {
    const QList<Range> a = tokens(before);
    const QList<Range> b = tokens(after);
    if (a.size() > kMaxTokens || b.size() > kMaxTokens || a.isEmpty() || b.isEmpty()) return {};
    auto same = [&](qsizetype i, qsizetype j) {
        return before.sliced(a[i].start, a[i].length) == after.sliced(b[j].start, b[j].length);
    };
    // Longest common subsequence of tokens, from the end, so it can be walked from the start.
    const qsizetype n = a.size();
    const qsizetype m = b.size();
    std::vector<int> table(size_t((n + 1) * (m + 1)), 0);
    auto at = [&](qsizetype i, qsizetype j) -> int& { return table[size_t(i * (m + 1) + j)]; };
    for (qsizetype i = n - 1; i >= 0; --i)
        for (qsizetype j = m - 1; j >= 0; --j)
            at(i, j) = same(i, j) ? at(i + 1, j + 1) + 1 : std::max(at(i + 1, j), at(i, j + 1));
    Changes changes;
    qsizetype common = 0;
    qsizetype i = 0;
    qsizetype j = 0;
    while (i < n || j < m) {
        if (i < n && j < m && same(i, j)) {
            common += a[i].length;
            ++i, ++j;
        } else if (j >= m || (i < n && at(i + 1, j) >= at(i, j + 1))) {
            add(changes.removed, a[i++]);
        } else {
            add(changes.added, b[j++]);
        }
    }
    // So different that marking the words says nothing more than the line's colour: less than
    // a third in common, not counting spaces... roughly: of the longer line.
    const qsizetype longer = std::max(before.size(), after.size());
    if (common * 3 < longer) return {};
    return changes;
}

}  // namespace plumacode::worddiff

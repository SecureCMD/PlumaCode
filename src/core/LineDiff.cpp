// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "core/LineDiff.h"

#include <QHashFunctions>

#include <algorithm>
#include <vector>

namespace plumacode {

namespace {

struct Line {
    QByteArrayView text;
    size_t hash = 0;
    bool operator==(const Line& other) const { return hash == other.hash && text == other.text; }
};

std::vector<Line> splitLines(QByteArrayView text) {
    std::vector<Line> lines;
    qsizetype start = 0;
    for (qsizetype i = 0; i < text.size(); ++i) {
        if (text[i] != '\n') continue;
        const QByteArrayView line = text.sliced(start, i - start);
        lines.push_back({line, qHash(line)});
        start = i + 1;
    }
    const QByteArrayView last = text.sliced(start);
    lines.push_back({last, qHash(last)});  // the last line, empty after a final '\n'
    return lines;
}

}  // namespace

std::optional<QList<LineChange>> diffLines(QByteArrayView base, QByteArrayView current, const std::atomic<bool>* cancel,
                                           qsizetype maxEdits) {
    const std::vector<Line> a = splitLines(base);
    const std::vector<Line> b = splitLines(current);
    // The same lines at the start and at the end are left out: typing changes a few lines in
    // the middle of a long text.
    qsizetype head = 0;
    while (head < qsizetype(a.size()) && head < qsizetype(b.size()) && a[size_t(head)] == b[size_t(head)]) ++head;
    qsizetype tail = 0;
    while (tail < qsizetype(a.size()) - head && tail < qsizetype(b.size()) - head &&
           a[a.size() - 1 - size_t(tail)] == b[b.size() - 1 - size_t(tail)])
        ++tail;
    const qsizetype n = qsizetype(a.size()) - head - tail;  // base lines in the middle
    const qsizetype m = qsizetype(b.size()) - head - tail;  // current lines in the middle
    QList<LineChange> changes;
    if (n == 0 && m == 0) return changes;
    auto A = [&](qsizetype i) -> const Line& { return a[size_t(head + i)]; };
    auto B = [&](qsizetype j) -> const Line& { return b[size_t(head + j)]; };

    // Myers' O(ND) diff on the middle, keeping each step's furthest points to walk back.
    const qsizetype max = std::min(n + m, maxEdits);
    const qsizetype offset = max + 1;
    std::vector<qsizetype> v(size_t(2 * max + 3), 0);
    std::vector<std::vector<qsizetype>> trace;
    qsizetype found = -1;
    for (qsizetype d = 0; d <= max && found < 0; ++d) {
        if (cancel && cancel->load(std::memory_order_relaxed)) return std::nullopt;
        trace.push_back(v);
        for (qsizetype k = -d; k <= d; k += 2) {
            qsizetype x = (k == -d || (k != d && v[size_t(offset + k - 1)] < v[size_t(offset + k + 1)]))
                              ? v[size_t(offset + k + 1)]       // down: a line inserted
                              : v[size_t(offset + k - 1)] + 1;  // right: a line deleted
            qsizetype y = x - k;
            while (x < n && y < m && A(x) == B(y)) {
                ++x;
                ++y;
            }
            v[size_t(offset + k)] = x;
            if (x >= n && y >= m) {
                found = d;
                break;
            }
        }
    }
    if (found < 0) return std::nullopt;  // too different

    // Walk back: each step is a deleted base line (x moves) or an inserted current line (y).
    std::vector<bool> deleted(size_t(n), false);
    std::vector<bool> inserted(size_t(m), false);
    qsizetype x = n;
    qsizetype y = m;
    for (qsizetype d = found; d > 0; --d) {
        const std::vector<qsizetype>& pv = trace[size_t(d)];
        const qsizetype k = x - y;
        const bool down = k == -d || (k != d && pv[size_t(offset + k - 1)] < pv[size_t(offset + k + 1)]);
        const qsizetype prevK = down ? k + 1 : k - 1;
        const qsizetype prevX = pv[size_t(offset + prevK)];
        const qsizetype prevY = prevX - prevK;
        while (x > prevX && y > prevY) {  // the same lines after the step
            --x;
            --y;
        }
        if (down) inserted[size_t(prevY)] = true;
        else deleted[size_t(prevX)] = true;
        x = prevX;
        y = prevY;
    }

    // Runs of deleted and inserted lines between equal ones become the changes.
    qsizetype i = 0;
    qsizetype j = 0;
    while (i < n || j < m) {
        if (i < n && j < m && !deleted[size_t(i)] && !inserted[size_t(j)]) {
            ++i;
            ++j;
            continue;
        }
        qsizetype gone = 0;
        qsizetype added = 0;
        const qsizetype at = j;
        const qsizetype from = i;
        while (i < n && deleted[size_t(i)]) {
            ++i;
            ++gone;
        }
        while (j < m && inserted[size_t(j)]) {
            ++j;
            ++added;
        }
        while (i < n && deleted[size_t(i)]) {  // deletions after the insertions, same run
            ++i;
            ++gone;
        }
        if (gone == 0 && added == 0) break;  // cannot happen: the walk covers both texts
        if (added == 0) changes.append({LineChange::Kind::Deleted, head + at, gone, head + from, gone});
        else if (gone == 0) changes.append({LineChange::Kind::Added, head + at, added, head + from, 0});
        else changes.append({LineChange::Kind::Modified, head + at, added, head + from, gone});
    }
    return changes;
}

qsizetype mapLine(const QList<LineChange>& changes, qsizetype baseLine) {
    // How far the current text is from the base, after the changes passed.
    qsizetype shift = 0;
    for (const LineChange& c : changes) {
        if (c.kind == LineChange::Kind::Added) {
            // Inserted before base line c.baseLine.
            if (c.baseLine > baseLine) break;
            shift += c.count;
            continue;
        }
        if (baseLine < c.baseLine) break;
        if (baseLine < c.baseLine + c.baseCount) {
            if (c.kind == LineChange::Kind::Deleted) return c.line;
            return c.line + std::min(baseLine - c.baseLine, std::max<qsizetype>(c.count, 1) - 1);
        }
        shift += (c.kind == LineChange::Kind::Deleted ? 0 : c.count) - c.baseCount;
    }
    return baseLine + shift;
}

}  // namespace plumacode

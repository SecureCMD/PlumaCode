// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "core/GitLog.h"

namespace plumacode::gitlog {

const char* const kLogFormat = "%H%x00%P%x00%an%x00%ae%x00%at%x00%D%x00%s%x1e";
const char* const kPatchLogFormat = "%x1e%H%x00%P%x00%an%x00%ae%x00%at%x00%D%x00%s%x00";

QList<Commit> parseLog(QByteArrayView out) {
    QList<Commit> commits;
    qsizetype at = 0;
    while (at < out.size()) {
        qsizetype end = out.indexOf('\x1e', at);
        if (end < 0) end = out.size();
        QByteArrayView record = out.sliced(at, end - at);
        at = end + 1;
        // git puts a newline between records.
        while (!record.isEmpty() && (record.front() == '\n' || record.front() == '\r')) record = record.sliced(1);
        if (record.isEmpty()) continue;
        QList<QByteArrayView> f;
        qsizetype from = 0;
        for (int i = 0; i < 6; ++i) {
            const qsizetype nul = record.indexOf('\0', from);
            if (nul < 0) break;
            f.append(record.sliced(from, nul - from));
            from = nul + 1;
        }
        if (f.size() < 6) continue;
        QByteArrayView subject = record.sliced(from);
        // kPatchLogFormat: what follows the subject is not part of it.
        if (const qsizetype nul = subject.indexOf('\0'); nul >= 0) subject = subject.first(nul);
        f.append(subject);
        Commit c;
        c.oid = QString::fromLatin1(f[0]);
        c.parents = QString::fromLatin1(f[1]).split(u' ', Qt::SkipEmptyParts);
        c.author = QString::fromUtf8(f[2]);
        c.email = QString::fromUtf8(f[3]);
        c.date = f[4].toLongLong();
        for (const QString& r : QString::fromUtf8(f[5]).split(QStringLiteral(", "), Qt::SkipEmptyParts)) c.refs << r.trimmed();
        c.subject = QString::fromUtf8(f[6]);
        commits.append(c);
    }
    return commits;
}

void Graph::clear() {
    lanes_.clear();
    nextColour_ = 0;
}

QList<Row> Graph::add(const QList<Commit>& commits) {
    QList<Row> rows;
    rows.reserve(commits.size());
    for (const Commit& c : commits) {
        Row row;
        row.merge = c.parents.size() > 1;
        // The lanes coming down into this commit: the first is where its dot goes.
        QList<int> into;
        for (int i = 0; i < lanes_.size(); ++i)
            if (lanes_[i].oid == c.oid) into << i;
        int lane;
        int colour;
        if (into.isEmpty()) {
            // A branch's tip nothing above leads to: the first free lane.
            lane = 0;
            while (lane < lanes_.size() && !lanes_[lane].oid.isEmpty()) ++lane;
            if (lane == lanes_.size()) lanes_.append(Lane{});
            colour = nextColour_++;
        } else {
            lane = into.first();
            colour = lanes_[lane].colour;
        }
        row.lane = lane;
        const QList<Lane> before = lanes_;
        // Lines from the top into the dot.
        for (int i : into) row.lines.append(Row::Line{i, lane, false, true, before[i].colour});
        for (int i : into) lanes_[i].oid.clear();
        // The parents below: the first goes on in the dot's lane, the others in a lane that
        // already leads to them, or a new one.
        QList<int> out;
        for (qsizetype p = 0; p < c.parents.size(); ++p) {
            const QString& parent = c.parents[p];
            int target = -1;
            if (p == 0 && lanes_[lane].oid.isEmpty()) {
                target = lane;
                lanes_[lane] = {parent, colour};
            } else {
                for (int i = 0; i < lanes_.size(); ++i)
                    if (lanes_[i].oid == parent) target = i;
                if (target < 0) {
                    target = 0;
                    while (target < lanes_.size() && !lanes_[target].oid.isEmpty()) ++target;
                    if (target == lanes_.size()) lanes_.append(Lane{});
                    lanes_[target] = {parent, p == 0 ? colour : nextColour_++};
                }
            }
            out << target;
            row.lines.append(Row::Line{lane, target, true, false, lanes_[target].colour});
        }
        // Every other lane goes straight on.
        for (int i = 0; i < before.size(); ++i)
            if (!before[i].oid.isEmpty() && before[i].oid != c.oid) row.lines.append(Row::Line{i, i, false, false, before[i].colour});
        // Free lanes at the right end go.
        while (!lanes_.isEmpty() && lanes_.last().oid.isEmpty()) lanes_.removeLast();
        row.lanes = int(std::max(before.size(), lanes_.size()));
        row.lanes = std::max(row.lanes, lane + 1);
        rows.append(row);
    }
    return rows;
}

}  // namespace plumacode::gitlog

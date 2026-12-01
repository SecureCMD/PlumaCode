// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "core/Conflicts.h"

namespace plumacode::conflicts {

namespace {

// The lines, each with its ending ("\n" or "\r\n"; the last may have none).
QList<QByteArrayView> lines(QByteArrayView text) {
    QList<QByteArrayView> out;
    qsizetype at = 0;
    while (at < text.size()) {
        const qsizetype nl = text.indexOf('\n', at);
        const qsizetype end = nl < 0 ? text.size() : nl + 1;
        out.append(text.sliced(at, end - at));
        at = end;
    }
    return out;
}

bool marker(QByteArrayView line, char c) {
    // Seven of them, then a space, the end of the line, or nothing.
    if (line.size() < 7) return false;
    for (int i = 0; i < 7; ++i)
        if (line[i] != c) return false;
    return line.size() == 7 || line[7] == ' ' || line[7] == '\n' || line[7] == '\r';
}

QString label(QByteArrayView line) { return QString::fromUtf8(line.sliced(std::min<qsizetype>(7, line.size()))).trimmed(); }

}  // namespace

QList<Conflict> find(QByteArrayView text) {
    QList<Conflict> found;
    const QList<QByteArrayView> ls = lines(text);
    Conflict c;
    enum { Outside, Ours, Base, Theirs } state = Outside;
    for (int i = 0; i < ls.size(); ++i) {
        const QByteArrayView l = ls[i];
        if (marker(l, '<')) {
            // A new start inside one: the earlier start was not a conflict.
            c = Conflict();
            c.start = i;
            c.oursLabel = label(l);
            state = Ours;
        } else if (state == Ours && marker(l, '|')) {
            c.base = i;
            state = Base;
        } else if ((state == Ours || state == Base) && marker(l, '=')) {
            c.middle = i;
            state = Theirs;
        } else if (state == Theirs && marker(l, '>')) {
            c.end = i;
            c.theirsLabel = label(l);
            found.append(c);
            state = Outside;
        }
    }
    return found;
}

QByteArray resolution(QByteArrayView text, const Conflict& c, Keep keep) {
    const QList<QByteArrayView> ls = lines(text);
    QByteArray out;
    const int oursEnd = c.base >= 0 ? c.base : c.middle;
    if (keep == Keep::Ours || keep == Keep::Both)
        for (int i = c.start + 1; i < oursEnd && i < ls.size(); ++i) out += ls[i];
    if (keep == Keep::Theirs || keep == Keep::Both)
        for (int i = c.middle + 1; i < c.end && i < ls.size(); ++i) out += ls[i];
    // The last line kept goes on with the next one as the >>>>>>> line did: with an ending if
    // it had one.
    if (!out.isEmpty() && !out.endsWith('\n') && c.end < ls.size() && ls[c.end].endsWith('\n'))
        out += ls[c.end].endsWith("\r\n") ? QByteArrayView("\r\n") : QByteArrayView("\n");
    return out;
}

}  // namespace plumacode::conflicts

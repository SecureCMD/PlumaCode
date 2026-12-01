// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// GT-30: the history as Tower shows it: commits read from `git log` (kLogFormat), and the
// graph of branches beside them, laid out in lanes a page at a time (the layout goes on where
// the previous page ended, so a history of hundreds of thousands of commits is read in pieces).

#pragma once

#include <QByteArrayView>
#include <QList>
#include <QString>
#include <QStringList>

namespace plumacode::gitlog {

struct Commit {
    QString oid;
    QStringList parents;
    QString author;
    QString email;
    qint64 date = 0;     // the author's, seconds since 1970
    QStringList refs;    // "HEAD -> main", "origin/main", "tag: v1.0" as git decorates them
    QString subject;
};

// For `git log --format=` with parseLog(): fields separated by NUL, commits by 0x1e.
extern const char* const kLogFormat;
// The same with the separator first and a NUL after the subject: for output with more after
// each commit (`git log -L` puts the line's changes there), which parseLog() leaves out.
extern const char* const kPatchLogFormat;
QList<Commit> parseLog(QByteArrayView out);

// One row of the graph: where its commit's dot is and the lines through the row. Lanes are
// columns, 0 at the left; a line goes from the top edge of the row (or the dot) to the bottom
// edge (or the dot).
struct Row {
    int lane = 0;                 // the dot
    int lanes = 1;                // how many lanes the row is wide
    struct Line {
        int from = 0;             // a lane at the top (or the dot's, `fromDot`)
        int to = 0;               // a lane at the bottom (or the dot's, `toDot`)
        bool fromDot = false;
        bool toDot = false;
        int colour = 0;           // which colour: the lane it started in
    };
    QList<Line> lines;
    bool merge = false;           // more than one parent
};

// The layout, kept from page to page.
class Graph {
public:
    // Lays out the next commits (in the order git gave them: children before parents).
    QList<Row> add(const QList<Commit>& commits);
    void clear();

private:
    struct Lane {
        QString oid;   // the commit it goes on to; empty: free
        int colour = 0;
    };
    QList<Lane> lanes_;
    int nextColour_ = 0;
};

}  // namespace plumacode::gitlog

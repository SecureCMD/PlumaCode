// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// GT-40: the conflicts git left in a file, shown in the code editor: the lines of each side on
// their own tint (mine, theirs) and the marker lines dimmed, and over each conflict's first
// line the buttons Keep Mine, Keep Theirs and Keep Both, which put the chosen lines in its place
// (one step of undo).

#pragma once

#include <QList>
#include <QObject>
#include <QPointer>

#include "core/Conflicts.h"

class EditorView;
class QTimer;
class QWidget;

class ConflictMarkers : public QObject {
    Q_OBJECT

public:
    explicit ConflictMarkers(EditorView* editor);

    // Looks for conflicts again soon (the text changed).
    void schedule();
    void scanNow();
    const QList<plumacode::conflicts::Conflict>& conflicts() const { return conflicts_; }
    // Keeps one side (or both) of the conflict whose lines hold `line`; false if none does.
    bool keep(int line, plumacode::conflicts::Keep keep);
    // The buttons over the conflicts on screen (tests).
    QList<QWidget*> bars() const;

private:
    void place();

    QPointer<EditorView> editor_;
    QTimer* timer_ = nullptr;
    QList<plumacode::conflicts::Conflict> conflicts_;
    QList<QWidget*> bars_;
};

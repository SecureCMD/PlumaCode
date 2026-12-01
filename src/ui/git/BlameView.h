// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// GT-42: a file's blame, in a window of its own: each line with the commit that changed it
// last, its author and date (once for each run of lines from the same commit), and the
// commit's subject in the tooltip. Double-click a line to see its commit in the history.

#pragma once

#include <QPointer>
#include <QWidget>

#include "core/GitParse.h"

class GitRepository;
class QLabel;
class QTreeWidget;

class BlameView : public QWidget {
    Q_OBJECT

public:
    // `path` from the repository's root; `line` (1-based) chosen once it is read.
    BlameView(GitRepository* repository, const QString& path, int line, QWidget* parent = nullptr);

    QTreeWidget* list() const { return list_; }
    bool loaded() const { return loaded_; }
    const QList<plumacode::gitparse::BlameLine>& lines() const { return lines_; }

signals:
    void commitRequested(const QString& oid);

private:
    QPointer<GitRepository> repository_;
    QString path_;
    QLabel* title_ = nullptr;
    QTreeWidget* list_ = nullptr;
    QList<plumacode::gitparse::BlameLine> lines_;
    bool loaded_ = false;
};

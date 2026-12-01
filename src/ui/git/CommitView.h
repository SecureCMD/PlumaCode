// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// GT-31: a commit, at the right of the history: its hash, author, date, parents and whole
// message, the files it changed (with their state letters), and the chosen file's changes in
// the same diff viewer as the working copy's.

#pragma once

#include <QPointer>
#include <QWidget>

#include "core/Theme.h"
#include "git/GitRepository.h"

class DiffView;
class QLabel;
class QTextBrowser;
class QTreeWidget;

class CommitView : public QWidget {
    Q_OBJECT

public:
    explicit CommitView(QWidget* parent = nullptr);

    void setRepository(GitRepository* repository);
    void setAppearance(const plumacode::Theme& theme, const QString& fontFamily, double fontSize);
    void showCommit(const QString& oid);
    void clear();
    QString oid() const { return oid_; }
    bool loading() const { return loading_; }

    QTextBrowser* header() const { return header_; }
    QTreeWidget* files() const { return files_; }
    DiffView* diff() const { return diff_; }

signals:
    // A parent's link: show that commit.
    void commitLinkActivated(const QString& oid);
    // Open the file in the editor (as it is now in the working copy).
    void openRequested(const QString& path, int line);

private:
    void showFile(int index);

    QPointer<GitRepository> repository_;
    QTextBrowser* header_ = nullptr;
    QTreeWidget* files_ = nullptr;
    DiffView* diff_ = nullptr;
    GitRepository::CommitDetail detail_;
    QString oid_;
    plumacode::Theme theme_;
    int request_ = 0;
    bool loading_ = false;
};

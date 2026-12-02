// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// GT-30: the history as Tower shows it: one row per commit with the graph of branches at the
// left, its branch and tag labels, the subject, the author, the date and the short hash. It
// loads a page at a time as it is scrolled down. Above it: the current branch or all of them,
// and a search by message, author, hash or file.

#pragma once

#include <QAbstractTableModel>
#include <QPointer>
#include <QWidget>

#include "core/GitLog.h"
#include "core/Theme.h"
#include "git/GitRepository.h"

class QComboBox;
class QLabel;
class QLineEdit;
class QMenu;
class QTimer;
class QTreeView;

class HistoryModel : public QAbstractTableModel {
    Q_OBJECT

public:
    enum Column { Subject, Author, Date, Hash, Columns };
    static constexpr int kRowRole = Qt::UserRole;  // the graph's row (a gitlog::Row*)

    using QAbstractTableModel::QAbstractTableModel;
    int rowCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : int(commits_.size()); }
    int columnCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : Columns; }
    QVariant data(const QModelIndex& index, int role) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;
    bool canFetchMore(const QModelIndex& parent) const override { return !parent.isValid() && more_; }
    void fetchMore(const QModelIndex& parent) override;

    void clear();
    void append(const QList<plumacode::gitlog::Commit>& commits, bool more);
    void setGraph(bool graph) { graph_ = graph; }
    bool graph() const { return graph_; }
    const plumacode::gitlog::Commit& commit(int row) const { return commits_[row]; }
    const plumacode::gitlog::Row& graphRow(int row) const { return rows_[row]; }
    int maxLanes() const { return maxLanes_; }

signals:
    void moreWanted();

private:
    QList<plumacode::gitlog::Commit> commits_;
    QList<plumacode::gitlog::Row> rows_;
    plumacode::gitlog::Graph layout_;
    bool more_ = false;
    bool asked_ = false;
    bool graph_ = true;
    int maxLanes_ = 1;
};

class HistoryView : public QWidget {
    Q_OBJECT

public:
    explicit HistoryView(QWidget* parent = nullptr);

    void setRepository(GitRepository* repository);
    void setColours(const plumacode::Theme& theme);
    // The history of `ref` (empty: the current branch).
    void showRef(const QString& ref);
    QString ref() const { return query_.ref; }
    // GT-42: the reflog; a file's history (across renames); the history of some lines of a
    // file ("12,14:src/a.cpp"); the history from one commit.
    void showQuery(const GitRepository::LogQuery& query, const QString& title);
    void showReflog();
    void showFileHistory(const QString& path);
    void showLineHistory(const QString& path, int first, int last);
    // What the title says (a comparison, a stash).
    void setTitle(const QString& title);
    // Reads it again from the start (the repository changed), keeping the commit chosen.
    void reload();
    // Read again only if the branches moved since it was read.
    void refreshIfMoved();

    QTreeView* list() const { return list_; }
    HistoryModel* model() const { return model_; }
    QLineEdit* searchField() const { return search_; }
    QComboBox* searchKind() const { return searchKind_; }
    QComboBox* scope() const { return scope_; }
    bool loading() const { return loading_; }
    // The commit chosen; empty if none.
    QString currentOid() const;
    bool choose(const QString& oid);

    // GT-32, GT-34: what the window puts in a commit's context menu.
    std::function<void(QMenu* menu, const QString& oid)> menuHook;

signals:
    void commitChosen(const QString& oid);

private:
    void load(bool more);
    void queryChanged();
    QString signature() const;

    QPointer<GitRepository> repository_;
    QLabel* title_ = nullptr;
    QComboBox* scope_ = nullptr;
    QComboBox* searchKind_ = nullptr;
    QLineEdit* search_ = nullptr;
    QTimer* searchTimer_ = nullptr;
    QTreeView* list_ = nullptr;
    HistoryModel* model_ = nullptr;
    GitRepository::LogQuery query_;
    QString keep_;  // the commit to choose again after a reload
    QString signature_;
    int request_ = 0;
    bool loading_ = false;
};

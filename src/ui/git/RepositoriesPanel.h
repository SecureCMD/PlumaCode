// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// MR-05: the repositories of a folder of projects, in a view of the side bar: each one's
// branch, its changes and how far it is from its remote branch; fetch or pull them all at
// once (or one, from its menu), and open one in its window.

#pragma once

#include <QHash>
#include <QPointer>
#include <QWidget>

class GitRepository;
class QLabel;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;
class RepositorySet;

class RepositoriesPanel : public QWidget {
    Q_OBJECT

public:
    explicit RepositoriesPanel(QWidget* parent = nullptr);

    void setRepositories(RepositorySet* repositories);
    // How Pull brings the remote's commits ("gitPullRebase").
    void setPullRebase(bool rebase) { rebase_ = rebase; }

    // Fetches every one (without asking for passwords: those that need one say so), or pulls
    // every one that follows a remote branch; a few at a time.
    void fetchAll();
    void pullAll();
    void fetch(GitRepository* repository);
    void pull(GitRepository* repository);
    // Reads them all again (when the view is shown).
    void refresh();

    QTreeWidget* list() const { return list_; }
    QPushButton* fetchButton() const { return fetch_; }
    QPushButton* pullButton() const { return pull_; }
    QLabel* summary() const { return summary_; }
    bool busy() const { return running_ > 0 || !queue_.isEmpty(); }
    GitRepository* repositoryAt(int row) const;

    enum Column { Name, Branch, State };

signals:
    // Open in Git (a double click, Enter, its menu).
    void openRequested(GitRepository* repository);
    // Its folder in the Explorer.
    void revealRequested(const QString& path);

protected:
    void showEvent(QShowEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    enum class Action { Fetch, Pull };
    struct Job {
        QPointer<GitRepository> repository;
        Action action;
    };
    void fill();
    void update(QTreeWidgetItem* item, GitRepository* repository);
    void enqueue(GitRepository* repository, Action action);
    void runNext();
    void finished(GitRepository* repository, Action action, bool ok, const QString& message);
    QTreeWidgetItem* itemOf(const GitRepository* repository) const;

    QPointer<RepositorySet> repositories_;
    QTreeWidget* list_ = nullptr;
    QPushButton* fetch_ = nullptr;
    QPushButton* pull_ = nullptr;
    QLabel* summary_ = nullptr;
    bool rebase_ = false;
    QList<Job> queue_;
    int running_ = 0;
    // What the last action did to each, while it runs or when it failed (shown instead of its state).
    QHash<const GitRepository*, QString> notes_;
    QHash<const GitRepository*, bool> failed_;
    // The batch running: how many, and those that failed.
    int batchDone_ = 0;
    int batchSize_ = 0;
    QStringList batchFailed_;
    Action batchAction_ = Action::Fetch;
};

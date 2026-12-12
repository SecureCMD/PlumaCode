// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// DP-01: GitHub Actions in the repository window. The runs in the middle (of every branch or of
// the current one, newest first), the one chosen at the right with its jobs and their steps and
// how long each has taken; and following the runs of one commit (the one a merge made, the one
// pushed) until they are done, for the status bar. Everything refreshes by itself while
// something is running.

#pragma once

#include <QHash>
#include <QPointer>
#include <QSet>
#include <QWidget>

#include "github/GitHubSession.h"

class QAction;
class QComboBox;
class QMenu;
class QLabel;
class QPlainTextEdit;
class QSplitter;
class QPushButton;
class QStackedWidget;
class QTimer;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

class RunList : public QWidget {
    Q_OBJECT

public:
    explicit RunList(QWidget* parent = nullptr);

    void setSession(plumacode::github::Session* session);
    // The branch "This branch" shows.
    void setCurrentBranch(const QString& branch);
    // The runs of this commit are in bold (the one being followed).
    void setFollowed(const QString& sha);
    void reload();
    void select(qint64 id);
    qint64 currentId() const;
    const QList<plumacode::github::WorkflowRun>& runs() const { return runs_; }
    // How many are not done (the side bar's number).
    int activeCount() const;

    QTreeWidget* list() const { return list_; }
    QComboBox* scopeBox() const { return scope_; }
    // AW-01: "All Workflows" or one of them.
    QComboBox* workflowBox() const { return workflow_; }
    const QList<plumacode::github::Workflow>& workflows() const { return workflows_; }
    void chooseWorkflow(qint64 id);
    // AW-05: "Run Workflow…" for the workflow chosen.
    QPushButton* runWorkflowButton() const { return runWorkflow_; }
    QString currentBranch() const { return branch_; }
    QPushButton* signInButton() const { return signIn_; }
    QLabel* messageLabel() const { return message_; }
    bool loading() const { return loading_; }

signals:
    void runChosen(qint64 id);
    void signInRequested();
    void activeCountChanged(int count);
    void runWorkflowRequested(const plumacode::github::Workflow& workflow);

private:
    void sessionChanged();
    void fill();
    void tick();
    void loadWorkflows();
    void fillWorkflows();
    void workflowChosen();

    QPointer<plumacode::github::Session> session_;
    QComboBox* scope_ = nullptr;
    QComboBox* workflow_ = nullptr;
    QPushButton* runWorkflow_ = nullptr;
    QList<plumacode::github::Workflow> workflows_;
    QToolButton* refresh_ = nullptr;
    QStackedWidget* stack_ = nullptr;
    QTreeWidget* list_ = nullptr;
    QWidget* signedOut_ = nullptr;
    QPushButton* signIn_ = nullptr;
    QLabel* message_ = nullptr;
    QTimer* timer_ = nullptr;
    QList<plumacode::github::WorkflowRun> runs_;
    QString branch_;
    QString followed_;
    int active_ = -1;
    int request_ = 0;
    int idleTicks_ = 0;
    bool loading_ = false;
};

class RunView : public QWidget {
    Q_OBJECT

public:
    explicit RunView(QWidget* parent = nullptr);

    void setSession(plumacode::github::Session* session);
    // Shows run `id` (0: nothing), asking GitHub for it and its jobs.
    void showRun(qint64 id);
    void reload();
    qint64 runId() const { return id_; }
    const plumacode::github::WorkflowRun& run() const { return run_; }
    const QList<plumacode::github::WorkflowJob>& jobs() const { return jobs_; }
    // DP-02: where its commit was deployed.
    const QList<plumacode::github::Deployment>& deployments() const { return deployments_; }
    bool loading() const { return loading_ > 0; }

    QLabel* titleLabel() const { return title_; }
    QLabel* stateLabel() const { return state_; }
    QLabel* infoLabel() const { return info_; }
    QTreeWidget* jobList() const { return jobList_; }
    QTreeWidget* deploymentList() const { return deployList_; }
    QPushButton* webButton() const { return web_; }
    // DP-04: run the failed jobs again; cancel it while it runs.
    // AW-02: its menu: the failed jobs, all of them, and debug logging.
    QPushButton* rerunButton() const { return rerun_; }
    QAction* rerunFailedAction() const { return rerunFailed_; }
    QAction* rerunAllAction() const { return rerunAll_; }
    QAction* debugLoggingAction() const { return debug_; }
    QPushButton* cancelButton() const { return cancel_; }
    // AW-04: which attempt is shown (0: the latest), and the box that chooses it.
    QComboBox* attemptBox() const { return attemptBox_; }
    int shownAttempt() const { return attempt_; }
    void showAttempt(int attempt);
    // AW-03: the menu of a job of the list (tests).
    QMenu* jobMenu(QTreeWidgetItem* item);
    // DP-04: the log of the chosen job (of the first failed one, if none was chosen).
    QPlainTextEdit* logView() const { return log_; }
    qint64 logJobId() const { return logJob_; }
    void showLog(qint64 jobId);
    void rerunFailed();
    void rerunAll();
    void rerunJob(qint64 jobId);
    void cancelRun();

signals:
    void failed(const QString& what, const QString& error);
    // DP-04: GitHub took the order; the run's commit is worth following again.
    void restarted(const QString& sha, const QString& branch);

private:
    void render();
    void renderLog();
    // What a re-run asked for: kind "failed", "all", "job" (`jobId`).
    void rerun(const QString& kind, qint64 jobId);
    qint64 chosenJob() const;

    QPointer<plumacode::github::Session> session_;
    qint64 id_ = 0;
    int request_ = 0;
    int loading_ = 0;
    plumacode::github::WorkflowRun run_;
    QList<plumacode::github::WorkflowJob> jobs_;
    QList<plumacode::github::Deployment> deployments_;
    QStackedWidget* stack_ = nullptr;
    QLabel* deployLabel_ = nullptr;
    QTreeWidget* deployList_ = nullptr;
    QLabel* empty_ = nullptr;
    QLabel* title_ = nullptr;
    QLabel* state_ = nullptr;
    QLabel* info_ = nullptr;
    QPushButton* web_ = nullptr;
    QToolButton* refresh_ = nullptr;
    QTreeWidget* jobList_ = nullptr;
    QPushButton* rerun_ = nullptr;
    QAction* rerunFailed_ = nullptr;
    QAction* rerunAll_ = nullptr;
    QAction* debug_ = nullptr;
    QPushButton* cancel_ = nullptr;
    QComboBox* attemptBox_ = nullptr;
    int attempt_ = 0;
    int latestAttempt_ = 1;
    QSplitter* split_ = nullptr;
    QLabel* logTitle_ = nullptr;
    QPlainTextEdit* log_ = nullptr;
    QTimer* timer_ = nullptr;
    // The job whose log is shown, its logs as read (done jobs only), and those being read.
    qint64 logJob_ = 0;
    bool logChosen_ = false;
    QHash<qint64, plumacode::github::JobLog> logs_;
    QHash<qint64, QString> logErrors_;
    QSet<qint64> logReading_;
};

// Follows the runs of one commit until all of them are done: they show up a few seconds after
// the push or the merge, so it asks until some do (giving up after a few minutes without any).
class RunFollower : public QObject {
    Q_OBJECT

public:
    explicit RunFollower(QObject* parent = nullptr);

    void setSession(plumacode::github::Session* session);
    void follow(const QString& sha, const QString& branch);
    void stop();
    QString sha() const { return sha_; }
    QString branch() const { return branch_; }
    const QList<plumacode::github::WorkflowRun>& runs() const { return runs_; }
    // DP-02: the commit's deployments (the latest of each environment).
    const QList<plumacode::github::Deployment>& deployments() const { return deployments_; }
    // overallRuns() of the runs and the deployments; "" while no run showed up.
    QString overall() const;
    // Still asking GitHub.
    bool following() const;
    // No run showed up in time, or they took too long to finish.
    bool gaveUp() const { return gaveUp_; }
    // What it knows of the runs and deployments (the time passing aside): changes only when one
    // of them starts, ends or changes state.
    QString stateKey() const;

    // How long between questions, how long to wait for the first run, and (0: as they are) after
    // how long it asks less often and when it stops (tests).
    static void setIntervalsForTesting(int pollMs, int waitMs, int slowAfterMs = 0, int giveUpAfterMs = 0);

    // The words the status bar shows.
    QString summary() const;

signals:
    void changed();
    // DP-03: it stopped following by itself: everything done, or nothing ran.
    void finished();

private:
    void ask();
    void settle(bool keepAsking);

    QPointer<plumacode::github::Session> session_;
    QTimer* timer_ = nullptr;
    QString sha_;
    QString branch_;
    QList<plumacode::github::WorkflowRun> runs_;
    QList<plumacode::github::Deployment> deployments_;
    qint64 since_ = 0;
    int request_ = 0;
    bool gaveUp_ = false;
    bool active_ = false;
};

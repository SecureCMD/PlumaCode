// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// DP-01: GitHub Actions as the repository window shows them: the workflow runs of a repository
// (of a commit, of a branch), their jobs and each job's steps, read from the REST API into plain
// structs. No network here.

#pragma once

#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>

namespace plumacode::github {

struct WorkflowStep {
    int number = 0;
    QString name;
    QString status;      // "queued", "in_progress", "completed"
    QString conclusion;  // "success", "failure", "skipped", "cancelled"…
    QDateTime started;
    QDateTime completed;
};

struct WorkflowJob {
    qint64 id = 0;
    qint64 runId = 0;
    QString name;
    QString status;
    QString conclusion;
    QDateTime started;
    QDateTime completed;
    QString url;  // on the web
    QList<WorkflowStep> steps;
};

struct WorkflowRun {
    qint64 id = 0;
    QString name;     // the workflow's ("CI")
    QString title;    // what started it (the commit's subject, the pull request's title)
    QString event;    // "push", "pull_request", "workflow_dispatch"…
    QString status;   // "queued", "in_progress", "waiting", "requested", "pending", "completed"
    QString conclusion;
    QString branch;
    QString sha;
    int number = 0;   // the workflow's run number
    int attempt = 1;
    QString actor;
    QDateTime created;
    QDateTime started;
    QDateTime updated;
    QString url;
    bool active() const { return status != QLatin1String("completed"); }
};

// AW-01: a workflow of the repository (a file in .github/workflows).
struct Workflow {
    qint64 id = 0;
    QString name;
    QString path;   // ".github/workflows/ci.yml"
    QString state;  // "active", "disabled_manually", "disabled_inactivity"…
    QString url;
    bool enabled() const { return state == QLatin1String("active"); }
};
QList<Workflow> parseWorkflows(const QJsonObject& json);

// DP-02: a deployment of a commit to an environment, with its latest status.
struct Deployment {
    qint64 id = 0;
    QString environment;  // "production", "staging", "github-pages"…
    QString sha;
    QString ref;
    QString creator;
    QDateTime created;
    QString state;           // the latest status: "queued", "pending", "in_progress", "success", "failure", "error", "inactive"; "" none yet
    QString environmentUrl;  // where it is deployed, when it says
    QString logUrl;
    QDateTime updated;
    bool active() const;
};

QList<Deployment> parseDeployments(const QJsonArray& json);
// Its latest status (GitHub lists them newest first) into `deployment`.
void applyDeploymentStatus(Deployment& deployment, const QJsonArray& statuses);
// A deployment's state in stateOf()'s words; "inactive" (a later one replaced it) is "neutral".
QString deploymentState(const QString& state);

QList<WorkflowRun> parseRuns(const QJsonObject& json);
WorkflowRun parseRun(const QJsonObject& json);
QList<WorkflowJob> parseJobs(const QJsonObject& json);

// What a run, job or step is at, in one word: "queued", "in_progress", "success", "failure",
// "cancelled", "skipped" or "neutral". Waiting, requested and pending count as queued; timed
// out, startup failure and action required as failure; stale as cancelled.
QString stateOf(const QString& status, const QString& conclusion);

// All of them as one: "" (none), "in_progress" while any is not done, else "failure" if any
// failed, else "cancelled" if any was, else "success".
QString overallRuns(const QList<WorkflowRun>& runs);

// How long it took, or has taken up to `now`: "45 s", "3 min 12 s", "1 h 4 min"; empty
// without a start.
QString duration(const QDateTime& start, const QDateTime& end, const QDateTime& now);

// DP-04: a job's log as people read it: without the time at the start of each line, the colour
// codes and the runner's markers ("##[group]Run x" → "▸ Run x", "##[error]x" → "Error: x").
// `errorLines`: the lines that say an error (from 0). Only the end of a very long log is kept.
struct JobLog {
    QString text;
    QList<int> errorLines;
    bool cut = false;
};
JobLog readableLog(const QByteArray& raw, qsizetype keep = 8 * 1024 * 1024);

}  // namespace plumacode::github

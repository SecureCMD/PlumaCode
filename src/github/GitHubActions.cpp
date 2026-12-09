// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "github/GitHubActions.h"

#include <QCoreApplication>
#include <QJsonArray>

#include <algorithm>

namespace plumacode::github {

namespace {

QDateTime date(const QJsonValue& v) {
    if (!v.isString()) return {};
    return QDateTime::fromString(v.toString(), Qt::ISODate);
}

}  // namespace

WorkflowRun parseRun(const QJsonObject& o) {
    WorkflowRun r;
    r.id = qint64(o.value(u"id").toDouble());
    r.name = o.value(u"name").toString();
    r.title = o.value(u"display_title").toString();
    r.event = o.value(u"event").toString();
    r.status = o.value(u"status").toString();
    r.conclusion = o.value(u"conclusion").toString();
    r.branch = o.value(u"head_branch").toString();
    r.sha = o.value(u"head_sha").toString();
    r.number = o.value(u"run_number").toInt();
    r.attempt = o.value(u"run_attempt").toInt(1);
    r.actor = o.value(u"actor").toObject().value(u"login").toString();
    r.created = date(o.value(u"created_at"));
    r.started = date(o.value(u"run_started_at"));
    if (!r.started.isValid()) r.started = r.created;
    r.updated = date(o.value(u"updated_at"));
    r.url = o.value(u"html_url").toString();
    return r;
}

QList<WorkflowRun> parseRuns(const QJsonObject& json) {
    QList<WorkflowRun> out;
    for (const QJsonValue& v : json.value(u"workflow_runs").toArray()) out << parseRun(v.toObject());
    return out;
}

QList<WorkflowJob> parseJobs(const QJsonObject& json) {
    QList<WorkflowJob> out;
    for (const QJsonValue& v : json.value(u"jobs").toArray()) {
        const QJsonObject o = v.toObject();
        WorkflowJob j;
        j.id = qint64(o.value(u"id").toDouble());
        j.runId = qint64(o.value(u"run_id").toDouble());
        j.name = o.value(u"name").toString();
        j.status = o.value(u"status").toString();
        j.conclusion = o.value(u"conclusion").toString();
        j.started = date(o.value(u"started_at"));
        j.completed = date(o.value(u"completed_at"));
        j.url = o.value(u"html_url").toString();
        for (const QJsonValue& s : o.value(u"steps").toArray()) {
            const QJsonObject so = s.toObject();
            j.steps << WorkflowStep{so.value(u"number").toInt(), so.value(u"name").toString(), so.value(u"status").toString(),
                                    so.value(u"conclusion").toString(), date(so.value(u"started_at")), date(so.value(u"completed_at"))};
        }
        out << j;
    }
    return out;
}

QString stateOf(const QString& status, const QString& conclusion) {
    if (status == QLatin1String("in_progress")) return QStringLiteral("in_progress");
    if (status != QLatin1String("completed")) return QStringLiteral("queued");
    if (conclusion == QLatin1String("success")) return QStringLiteral("success");
    if (conclusion == QLatin1String("skipped")) return QStringLiteral("skipped");
    if (conclusion == QLatin1String("neutral")) return QStringLiteral("neutral");
    if (conclusion == QLatin1String("cancelled") || conclusion == QLatin1String("stale")) return QStringLiteral("cancelled");
    return QStringLiteral("failure");
}

QString overallRuns(const QList<WorkflowRun>& runs) {
    if (runs.isEmpty()) return {};
    bool failed = false;
    bool cancelled = false;
    for (const WorkflowRun& r : runs) {
        const QString s = stateOf(r.status, r.conclusion);
        if (s == QLatin1String("in_progress") || s == QLatin1String("queued")) return QStringLiteral("in_progress");
        failed = failed || s == QLatin1String("failure");
        cancelled = cancelled || s == QLatin1String("cancelled");
    }
    if (failed) return QStringLiteral("failure");
    if (cancelled) return QStringLiteral("cancelled");
    return QStringLiteral("success");
}

QString duration(const QDateTime& start, const QDateTime& end, const QDateTime& now) {
    if (!start.isValid()) return {};
    const qint64 s = std::max<qint64>(0, start.secsTo(end.isValid() ? end : now));
    if (s < 60) return QCoreApplication::translate("Actions", "%1 s").arg(s);
    if (s < 3600) return QCoreApplication::translate("Actions", "%1 min %2 s").arg(s / 60).arg(s % 60);
    return QCoreApplication::translate("Actions", "%1 h %2 min").arg(s / 3600).arg(s % 3600 / 60);
}

}  // namespace plumacode::github

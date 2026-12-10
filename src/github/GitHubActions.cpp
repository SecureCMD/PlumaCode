// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "github/GitHubActions.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QRegularExpression>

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

QList<Workflow> parseWorkflows(const QJsonObject& json) {
    QList<Workflow> out;
    for (const QJsonValue& v : json.value(u"workflows").toArray()) {
        const QJsonObject o = v.toObject();
        Workflow w;
        w.id = qint64(o.value(u"id").toDouble());
        w.name = o.value(u"name").toString();
        w.path = o.value(u"path").toString();
        w.state = o.value(u"state").toString();
        w.url = o.value(u"html_url").toString();
        if (w.name.isEmpty()) w.name = w.path.section(u'/', -1);
        out << w;
    }
    std::sort(out.begin(), out.end(), [](const Workflow& a, const Workflow& b) { return a.name.localeAwareCompare(b.name) < 0; });
    return out;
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

bool Deployment::active() const {
    const QString s = deploymentState(state);
    return s == QLatin1String("queued") || s == QLatin1String("in_progress");
}

QList<Deployment> parseDeployments(const QJsonArray& json) {
    QList<Deployment> out;
    for (const QJsonValue& v : json) {
        const QJsonObject o = v.toObject();
        Deployment d;
        d.id = qint64(o.value(u"id").toDouble());
        d.environment = o.value(u"environment").toString();
        d.sha = o.value(u"sha").toString();
        d.ref = o.value(u"ref").toString();
        d.creator = o.value(u"creator").toObject().value(u"login").toString();
        d.created = date(o.value(u"created_at"));
        d.updated = date(o.value(u"updated_at"));
        out << d;
    }
    return out;
}

void applyDeploymentStatus(Deployment& deployment, const QJsonArray& statuses) {
    if (statuses.isEmpty()) return;
    const QJsonObject o = statuses.first().toObject();
    deployment.state = o.value(u"state").toString();
    deployment.environmentUrl = o.value(u"environment_url").toString();
    deployment.logUrl = o.value(u"log_url").toString();
    if (deployment.logUrl.isEmpty()) deployment.logUrl = o.value(u"target_url").toString();
    deployment.updated = date(o.value(u"created_at"));
}

QString deploymentState(const QString& state) {
    if (state.isEmpty() || state == QLatin1String("queued") || state == QLatin1String("pending") || state == QLatin1String("waiting"))
        return QStringLiteral("queued");
    if (state == QLatin1String("in_progress")) return QStringLiteral("in_progress");
    if (state == QLatin1String("success")) return QStringLiteral("success");
    if (state == QLatin1String("inactive")) return QStringLiteral("neutral");
    return QStringLiteral("failure");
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

JobLog readableLog(const QByteArray& raw, qsizetype keep) {
    JobLog out;
    QByteArray bytes = raw;
    if (bytes.size() > keep) {
        bytes = bytes.right(keep);
        bytes.remove(0, bytes.indexOf('\n') + 1);  // from a whole line
        out.cut = true;
    }
    if (bytes.startsWith("\xEF\xBB\xBF")) bytes.remove(0, 3);
    static const QRegularExpression stamp(QStringLiteral("^\\d{4}-\\d\\d-\\d\\dT\\d\\d:\\d\\d:\\d\\d(\\.\\d+)?Z ?"));
    static const QRegularExpression ansi(QStringLiteral("\x1B\\[[0-9;]*[A-Za-z]"));
    QStringList lines;
    const QStringList in = QString::fromUtf8(bytes).split(u'\n');
    for (QString line : in) {
        if (line.endsWith(u'\r')) line.chop(1);
        line.remove(stamp);
        line.remove(ansi);
        if (line.startsWith(QLatin1String("##[endgroup]"))) continue;
        if (line.startsWith(QLatin1String("##[group]"))) {
            line = QStringLiteral("▸ ") + line.mid(9);
        } else if (line.startsWith(QLatin1String("##[error]"))) {
            out.errorLines << int(lines.size());
            line = QCoreApplication::translate("Actions", "Error: %1").arg(line.mid(9));
        } else if (line.startsWith(QLatin1String("##[warning]"))) {
            line = QCoreApplication::translate("Actions", "Warning: %1").arg(line.mid(11));
        } else if (line.startsWith(QLatin1String("##["))) {
            const qsizetype close = line.indexOf(u']');
            if (close > 0) line = line.mid(close + 1);
        }
        lines << line;
    }
    while (!lines.isEmpty() && lines.last().isEmpty()) lines.removeLast();
    out.text = lines.join(u'\n');
    return out;
}

}  // namespace plumacode::github

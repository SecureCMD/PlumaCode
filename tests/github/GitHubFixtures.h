// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// What the fake GitHub answers in the tests: a pull request #7 of o/r with all it has.

#pragma once

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include "FakeGitHub.h"

namespace githubfixtures {


inline QJsonObject user(const QString& login) { return {{QStringLiteral("login"), login}}; }

inline QJsonObject pullJson(int number, const QString& title, const QString& head = QStringLiteral("feature/x")) {
    return QJsonObject{
        {QStringLiteral("number"), number},
        {QStringLiteral("node_id"), QStringLiteral("PR_%1").arg(number)},
        {QStringLiteral("title"), title},
        {QStringLiteral("body"), QStringLiteral("The **description**")},
        {QStringLiteral("state"), QStringLiteral("open")},
        {QStringLiteral("draft"), false},
        {QStringLiteral("user"), user(QStringLiteral("ana"))},
        {QStringLiteral("head"), QJsonObject{{QStringLiteral("ref"), head}, {QStringLiteral("sha"), QStringLiteral("abc123")},
                                             {QStringLiteral("repo"), QJsonObject{{QStringLiteral("full_name"), QStringLiteral("o/r")}}}}},
        {QStringLiteral("base"), QJsonObject{{QStringLiteral("ref"), QStringLiteral("develop")}}},
        {QStringLiteral("created_at"), QStringLiteral("2026-12-01T10:00:00Z")},
        {QStringLiteral("updated_at"), QStringLiteral("2026-12-02T10:00:00Z")},
        {QStringLiteral("comments"), 1},
        {QStringLiteral("review_comments"), 2},
        {QStringLiteral("labels"), QJsonArray{QJsonObject{{QStringLiteral("name"), QStringLiteral("bug")}}}},
        {QStringLiteral("html_url"), QStringLiteral("https://github.com/o/r/pull/%1").arg(number)},
    };
}

inline QJsonObject commentJson(qint64 id, const QString& who, const QString& when, const QString& body) {
    return {{QStringLiteral("id"), id}, {QStringLiteral("user"), user(who)}, {QStringLiteral("created_at"), when},
            {QStringLiteral("body"), body}};
}

inline QJsonObject codeCommentJson(qint64 id, qint64 review, qint64 replyTo, const QString& when, const QString& body) {
    QJsonObject o = commentJson(id, QStringLiteral("bea"), when, body);
    o.insert(QStringLiteral("path"), QStringLiteral("src/a.cpp"));
    o.insert(QStringLiteral("line"), 12);
    o.insert(QStringLiteral("side"), QStringLiteral("RIGHT"));
    o.insert(QStringLiteral("diff_hunk"), QStringLiteral("@@ -10,3 +10,3 @@\n a\n-b\n+c"));
    o.insert(QStringLiteral("pull_request_review_id"), review);
    if (replyTo) o.insert(QStringLiteral("in_reply_to_id"), replyTo);
    return o;
}

// A whole pull request #7 on the fake: comments, a review with a thread and a reply, events,
// commits, files and checks.
inline void serveDetail(FakeGitHub& gh) {
    gh.on("GET /repos/o/r/pulls/7", pullJson(7, QStringLiteral("Dark mode")));
    gh.on("GET /repos/o/r/issues/7/comments",
          QJsonArray{commentJson(1, QStringLiteral("carl"), QStringLiteral("2026-12-01T11:00:00Z"), QStringLiteral("Nice"))});
    gh.on("GET /repos/o/r/pulls/7/reviews",
          QJsonArray{QJsonObject{{QStringLiteral("id"), 50}, {QStringLiteral("user"), user(QStringLiteral("bea"))},
                                 {QStringLiteral("state"), QStringLiteral("CHANGES_REQUESTED")}, {QStringLiteral("body"), QStringLiteral("Fix it")},
                                 {QStringLiteral("submitted_at"), QStringLiteral("2026-12-01T12:00:00Z")}},
                     QJsonObject{{QStringLiteral("id"), 51}, {QStringLiteral("user"), user(QStringLiteral("ana"))},
                                 {QStringLiteral("state"), QStringLiteral("COMMENTED")}, {QStringLiteral("body"), QString()},
                                 {QStringLiteral("submitted_at"), QStringLiteral("2026-12-01T13:00:00Z")}}});
    gh.on("GET /repos/o/r/pulls/7/comments",
          QJsonArray{codeCommentJson(100, 50, 0, QStringLiteral("2026-12-01T12:00:00Z"), QStringLiteral("Why?")),
                     codeCommentJson(101, 51, 100, QStringLiteral("2026-12-01T13:00:00Z"), QStringLiteral("Because"))});
    gh.on("GET /repos/o/r/issues/7/events",
          QJsonArray{QJsonObject{{QStringLiteral("event"), QStringLiteral("closed")}, {QStringLiteral("actor"), user(QStringLiteral("ana"))},
                                 {QStringLiteral("created_at"), QStringLiteral("2026-12-01T14:00:00Z")}},
                     QJsonObject{{QStringLiteral("event"), QStringLiteral("subscribed")}, {QStringLiteral("actor"), user(QStringLiteral("ana"))},
                                 {QStringLiteral("created_at"), QStringLiteral("2026-12-01T14:00:00Z")}}});
    auto commit = [](const QString& sha, const QString& message, const QString& when) {
        return QJsonObject{{QStringLiteral("sha"), sha}, {QStringLiteral("author"), user(QStringLiteral("ana"))},
                           {QStringLiteral("commit"), QJsonObject{{QStringLiteral("message"), message},
                                                                  {QStringLiteral("committer"), QJsonObject{{QStringLiteral("date"), when}}}}}};
    };
    gh.on("GET /repos/o/r/pulls/7/commits", QJsonArray{commit(QStringLiteral("c1"), QStringLiteral("One"), QStringLiteral("2026-12-01T09:00:00Z")),
                                                      commit(QStringLiteral("c2"), QStringLiteral("Two"), QStringLiteral("2026-12-01T09:30:00Z"))});
    gh.on("GET /repos/o/r/pulls/7/files",
          QJsonArray{QJsonObject{{QStringLiteral("filename"), QStringLiteral("src/a.cpp")}, {QStringLiteral("status"), QStringLiteral("modified")},
                                 {QStringLiteral("additions"), 1}, {QStringLiteral("deletions"), 1},
                                 {QStringLiteral("patch"), QStringLiteral("@@ -10,3 +10,3 @@\n a\n-b\n+c\n d")}}});
    gh.on("GET /repos/o/r/commits/abc123/check-runs",
          QJsonObject{{QStringLiteral("check_runs"), QJsonArray{QJsonObject{{QStringLiteral("name"), QStringLiteral("build")},
                                                                            {QStringLiteral("status"), QStringLiteral("completed")},
                                                                            {QStringLiteral("conclusion"), QStringLiteral("success")}}}}});
    gh.on("GET /repos/o/r/commits/abc123/status", QJsonObject{{QStringLiteral("statuses"), QJsonArray{}}});
    gh.on("POST /graphql",
          QJsonDocument::fromJson(R"({"data":{"repository":{"pullRequest":{"reviewThreads":{"nodes":[
              {"id":"T_1","isResolved":true,"comments":{"nodes":[{"databaseId":100}]}}]}}}}})")
              .object());
}

// DP-01: a workflow run of o/r, and its jobs.
inline QJsonObject runJson(qint64 id, const QString& name, const QString& status, const QString& conclusion,
                           const QString& sha = QStringLiteral("m3rg3"), const QString& branch = QStringLiteral("develop")) {
    return QJsonObject{
        {QStringLiteral("id"), double(id)},
        {QStringLiteral("name"), name},
        {QStringLiteral("display_title"), QStringLiteral("Merge pull request #7 from o/feature/x")},
        {QStringLiteral("event"), QStringLiteral("push")},
        {QStringLiteral("status"), status},
        {QStringLiteral("conclusion"), conclusion.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(conclusion)},
        {QStringLiteral("head_branch"), branch},
        {QStringLiteral("head_sha"), sha},
        {QStringLiteral("run_number"), 41},
        {QStringLiteral("run_attempt"), 1},
        {QStringLiteral("actor"), user(QStringLiteral("ana"))},
        {QStringLiteral("created_at"), QStringLiteral("2026-12-09T10:00:00Z")},
        {QStringLiteral("run_started_at"), QStringLiteral("2026-12-09T10:00:05Z")},
        {QStringLiteral("updated_at"), QStringLiteral("2026-12-09T10:03:00Z")},
        {QStringLiteral("html_url"), QStringLiteral("https://github.com/o/r/actions/runs/%1").arg(id)},
    };
}

inline QJsonObject runsJson(const QJsonArray& runs) {
    return {{QStringLiteral("total_count"), runs.size()}, {QStringLiteral("workflow_runs"), runs}};
}

inline QJsonObject stepJson(int number, const QString& name, const QString& status, const QString& conclusion, const QString& start,
                            const QString& end) {
    return {{QStringLiteral("number"), number}, {QStringLiteral("name"), name}, {QStringLiteral("status"), status},
            {QStringLiteral("conclusion"), conclusion.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(conclusion)},
            {QStringLiteral("started_at"), start}, {QStringLiteral("completed_at"), end.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(end)}};
}

// Run `id`: "Linux" done, "Sanitizers" building.
inline QJsonObject jobsJson(qint64 id) {
    QJsonObject linux{{QStringLiteral("id"), double(id * 10 + 1)}, {QStringLiteral("run_id"), double(id)}, {QStringLiteral("name"), QStringLiteral("Linux")},
                      {QStringLiteral("status"), QStringLiteral("completed")}, {QStringLiteral("conclusion"), QStringLiteral("success")},
                      {QStringLiteral("started_at"), QStringLiteral("2026-12-09T10:00:10Z")},
                      {QStringLiteral("completed_at"), QStringLiteral("2026-12-09T10:12:15Z")},
                      {QStringLiteral("html_url"), QStringLiteral("https://github.com/o/r/actions/runs/%1/job/1").arg(id)},
                      {QStringLiteral("steps"), QJsonArray{stepJson(1, QStringLiteral("Set up job"), QStringLiteral("completed"), QStringLiteral("success"),
                                                                   QStringLiteral("2026-12-09T10:00:10Z"), QStringLiteral("2026-12-09T10:00:12Z")),
                                                          stepJson(2, QStringLiteral("Build"), QStringLiteral("completed"), QStringLiteral("success"),
                                                                   QStringLiteral("2026-12-09T10:00:12Z"), QStringLiteral("2026-12-09T10:12:15Z"))}}};
    QJsonObject sanitizers{{QStringLiteral("id"), double(id * 10 + 2)}, {QStringLiteral("run_id"), double(id)},
                           {QStringLiteral("name"), QStringLiteral("Sanitizers")}, {QStringLiteral("status"), QStringLiteral("in_progress")},
                           {QStringLiteral("conclusion"), QJsonValue(QJsonValue::Null)},
                           {QStringLiteral("started_at"), QStringLiteral("2026-12-09T10:00:10Z")},
                           {QStringLiteral("completed_at"), QJsonValue(QJsonValue::Null)},
                           {QStringLiteral("html_url"), QStringLiteral("https://github.com/o/r/actions/runs/%1/job/2").arg(id)},
                           {QStringLiteral("steps"), QJsonArray{stepJson(1, QStringLiteral("Set up job"), QStringLiteral("completed"), QStringLiteral("success"),
                                                                        QStringLiteral("2026-12-09T10:00:10Z"), QStringLiteral("2026-12-09T10:00:12Z")),
                                                               stepJson(2, QStringLiteral("Build"), QStringLiteral("in_progress"), {},
                                                                        QStringLiteral("2026-12-09T10:00:12Z"), {})}}};
    return {{QStringLiteral("total_count"), 2}, {QStringLiteral("jobs"), QJsonArray{linux, sanitizers}}};
}

// AW-01: the repository's workflows: CI and a disabled Nightly.
inline QJsonObject workflowsJson() {
    auto one = [](qint64 id, const QString& name, const QString& path, const QString& state) {
        return QJsonObject{{QStringLiteral("id"), double(id)}, {QStringLiteral("name"), name}, {QStringLiteral("path"), path},
                           {QStringLiteral("state"), state},
                           {QStringLiteral("html_url"), QStringLiteral("https://github.com/o/r/blob/main/") + path}};
    };
    return {{QStringLiteral("total_count"), 2},
            {QStringLiteral("workflows"), QJsonArray{one(8, QStringLiteral("Nightly"), QStringLiteral(".github/workflows/nightly.yml"),
                                                         QStringLiteral("disabled_manually")),
                                                     one(7, QStringLiteral("CI"), QStringLiteral(".github/workflows/ci.yml"), QStringLiteral("active"))}}};
}

// DP-02: deployment `id` of commit m3rg3 to `environment`, and a status of it.
inline QJsonObject deploymentJson(qint64 id, const QString& environment) {
    return {{QStringLiteral("id"), double(id)}, {QStringLiteral("environment"), environment}, {QStringLiteral("sha"), QStringLiteral("m3rg3")},
            {QStringLiteral("ref"), QStringLiteral("develop")}, {QStringLiteral("creator"), user(QStringLiteral("github-actions[bot]"))},
            {QStringLiteral("created_at"), QStringLiteral("2026-12-09T10:05:00Z")}};
}

inline QJsonObject deploymentStatusJson(const QString& state, const QString& url = {}) {
    return {{QStringLiteral("state"), state}, {QStringLiteral("environment_url"), url},
            {QStringLiteral("log_url"), QStringLiteral("https://github.com/o/r/actions/runs/5")},
            {QStringLiteral("created_at"), QStringLiteral("2026-12-09T10:06:00Z")}};
}

}  // namespace githubfixtures

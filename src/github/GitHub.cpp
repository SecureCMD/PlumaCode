// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "github/GitHub.h"

#include <QRegularExpression>
#include <QSet>
#include <QUrl>

#include <algorithm>

namespace plumacode::github {

namespace {

QDateTime date(const QJsonValue& v) {
    if (!v.isString()) return {};
    return QDateTime::fromString(v.toString(), Qt::ISODate);
}

QString login(const QJsonValue& user) { return user.toObject().value(u"login").toString(); }

}  // namespace

QString Repo::apiBase() const {
    return isDotCom() ? QStringLiteral("https://api.github.com") : QStringLiteral("https://%1/api/v3").arg(host);
}

QString Repo::graphqlUrl() const {
    return isDotCom() ? QStringLiteral("https://api.github.com/graphql") : QStringLiteral("https://%1/api/graphql").arg(host);
}

QString Repo::webUrl() const { return QStringLiteral("https://%1/%2/%3").arg(host, owner, name); }

std::optional<Repo> parseRemoteUrl(const QString& input) {
    const QString url = input.trimmed();
    QString host;
    QString path;
    // scp-like: [user@]host:owner/name(.git)
    static const QRegularExpression scp(QStringLiteral(R"(^(?:[^@/\s]+@)?([^:/\s]+):(?!//)(.+)$)"));
    if (const auto m = scp.match(url); m.hasMatch() && !url.contains(QStringLiteral("://"))) {
        host = m.captured(1);
        path = m.captured(2);
    } else {
        const QUrl u(url);
        if (!u.isValid() || u.host().isEmpty()) return std::nullopt;
        const QString scheme = u.scheme().toLower();
        if (scheme != QLatin1String("https") && scheme != QLatin1String("http") && scheme != QLatin1String("ssh") &&
            scheme != QLatin1String("git"))
            return std::nullopt;
        host = u.host();
        path = u.path();
    }
    host = host.toLower();
    if (host.startsWith(QLatin1String("github.com")) || host == QLatin1String("ssh.github.com")) host = QStringLiteral("github.com");
    else if (!host.contains(QLatin1String("github"))) return std::nullopt;
    while (path.startsWith(u'/')) path.remove(0, 1);
    while (path.endsWith(u'/')) path.chop(1);
    if (path.endsWith(QLatin1String(".git"))) path.chop(4);
    const QStringList parts = path.split(u'/');
    if (parts.size() != 2 || parts[0].isEmpty() || parts[1].isEmpty()) return std::nullopt;
    return Repo{host, parts[0], parts[1]};
}

std::optional<Repo> repoOfRemotes(const QString& remoteVerbose, QString* remote) {
    std::optional<Repo> first;
    QString firstName;
    for (const QString& line : remoteVerbose.split(u'\n', Qt::SkipEmptyParts)) {
        const QStringList cols = line.simplified().split(u' ');
        if (cols.size() < 2) continue;
        if (cols.size() >= 3 && cols[2] != QLatin1String("(fetch)")) continue;
        const auto repo = parseRemoteUrl(cols[1]);
        if (!repo) continue;
        if (cols[0] == QLatin1String("origin")) {
            if (remote) *remote = cols[0];
            return repo;
        }
        if (!first) {
            first = repo;
            firstName = cols[0];
        }
    }
    if (first && remote) *remote = firstName;
    return first;
}

std::optional<Repo> repoOfConfig(const QString& remoteUrls, QString* remote) {
    QString verbose;
    for (const QString& line : remoteUrls.split(u'\n', Qt::SkipEmptyParts)) {
        const QString key = line.section(u' ', 0, 0);
        if (!key.startsWith(QLatin1String("remote.")) || !key.endsWith(QLatin1String(".url"))) continue;
        verbose += key.mid(7, key.size() - 11) + u'\t' + line.section(u' ', 1).trimmed() + QStringLiteral(" (fetch)\n");
    }
    return repoOfRemotes(verbose, remote);
}

PullRequest parsePull(const QJsonObject& json) {
    PullRequest p;
    p.number = json.value(u"number").toInt();
    p.nodeId = json.value(u"node_id").toString();
    p.title = json.value(u"title").toString();
    p.body = json.value(u"body").toString();
    p.state = json.value(u"state").toString();
    p.draft = json.value(u"draft").toBool();
    p.merged = json.value(u"merged").toBool() || json.value(u"merged_at").isString();
    p.author = login(json.value(u"user"));
    const QJsonObject head = json.value(u"head").toObject();
    p.headRef = head.value(u"ref").toString();
    p.headSha = head.value(u"sha").toString();
    p.headRepo = head.value(u"repo").toObject().value(u"full_name").toString();
    p.headCloneUrl = head.value(u"repo").toObject().value(u"clone_url").toString();
    p.baseRef = json.value(u"base").toObject().value(u"ref").toString();
    p.created = date(json.value(u"created_at"));
    p.updated = date(json.value(u"updated_at"));
    p.closed = date(json.value(u"closed_at"));
    p.mergedAt = date(json.value(u"merged_at"));
    p.mergedBy = login(json.value(u"merged_by"));
    p.comments = json.value(u"comments").toInt();
    p.reviewComments = json.value(u"review_comments").toInt();
    p.commits = json.value(u"commits").toInt();
    p.additions = json.value(u"additions").toInt();
    p.deletions = json.value(u"deletions").toInt();
    p.changedFiles = json.value(u"changed_files").toInt();
    if (json.value(u"mergeable").isBool()) p.mergeable = json.value(u"mergeable").toBool();
    p.mergeableState = json.value(u"mergeable_state").toString();
    for (const QJsonValue& l : json.value(u"labels").toArray()) p.labels << l.toObject().value(u"name").toString();
    for (const QJsonValue& r : json.value(u"requested_reviewers").toArray()) p.requestedReviewers << login(r);
    p.url = json.value(u"html_url").toString();
    return p;
}

QList<PullRequest> parsePulls(const QJsonArray& json) {
    QList<PullRequest> out;
    for (const QJsonValue& v : json) out << parsePull(v.toObject());
    return out;
}

Comment parseComment(const QJsonObject& json, bool onCode) {
    Comment c;
    c.id = json.value(u"id").toInteger();
    c.nodeId = json.value(u"node_id").toString();
    c.author = login(json.value(u"user"));
    c.body = json.value(u"body").toString();
    c.created = date(json.value(u"created_at"));
    c.updated = date(json.value(u"updated_at"));
    c.url = json.value(u"html_url").toString();
    c.onCode = onCode;
    if (onCode) {
        c.path = json.value(u"path").toString();
        c.line = json.value(u"line").toInt();
        c.startLine = json.value(u"start_line").toInt();
        c.side = json.value(u"side").toString(QStringLiteral("RIGHT"));
        c.diffHunk = json.value(u"diff_hunk").toString();
        c.inReplyTo = json.value(u"in_reply_to_id").toInteger();
        c.reviewId = json.value(u"pull_request_review_id").toInteger();
        c.originalLine = json.value(u"original_line").toInt();
    }
    return c;
}

QList<Comment> parseComments(const QJsonArray& json, bool onCode) {
    QList<Comment> out;
    for (const QJsonValue& v : json) out << parseComment(v.toObject(), onCode);
    return out;
}

QList<Review> parseReviews(const QJsonArray& json) {
    QList<Review> out;
    for (const QJsonValue& v : json) {
        const QJsonObject o = v.toObject();
        Review r;
        r.id = o.value(u"id").toInteger();
        r.author = login(o.value(u"user"));
        r.state = o.value(u"state").toString();
        r.body = o.value(u"body").toString();
        r.submitted = date(o.value(u"submitted_at"));
        r.url = o.value(u"html_url").toString();
        out << r;
    }
    return out;
}

QList<Event> parseEvents(const QJsonArray& json) {
    static const QSet<QString> shown{QStringLiteral("closed"),          QStringLiteral("reopened"),
                                     QStringLiteral("merged"),          QStringLiteral("head_ref_force_pushed"),
                                     QStringLiteral("ready_for_review"), QStringLiteral("convert_to_draft"),
                                     QStringLiteral("review_requested"), QStringLiteral("head_ref_deleted"),
                                     QStringLiteral("head_ref_restored"), QStringLiteral("renamed")};
    QList<Event> out;
    for (const QJsonValue& v : json) {
        const QJsonObject o = v.toObject();
        Event e;
        e.kind = o.value(u"event").toString();
        if (!shown.contains(e.kind)) continue;
        e.actor = login(o.value(u"actor"));
        e.when = date(o.value(u"created_at"));
        if (e.kind == QLatin1String("review_requested")) {
            e.detail = login(o.value(u"requested_reviewer"));
            if (e.detail.isEmpty()) e.detail = o.value(u"requested_team").toObject().value(u"name").toString();
        } else if (e.kind == QLatin1String("merged") || e.kind == QLatin1String("closed")) {
            e.detail = o.value(u"commit_id").toString();
        } else if (e.kind == QLatin1String("renamed")) {
            e.detail = o.value(u"rename").toObject().value(u"to").toString();
        }
        out << e;
    }
    return out;
}

QList<Commit> parseCommits(const QJsonArray& json) {
    QList<Commit> out;
    for (const QJsonValue& v : json) {
        const QJsonObject o = v.toObject();
        const QJsonObject commit = o.value(u"commit").toObject();
        Commit c;
        c.sha = o.value(u"sha").toString();
        c.message = commit.value(u"message").toString();
        c.author = login(o.value(u"author"));
        if (c.author.isEmpty()) c.author = commit.value(u"author").toObject().value(u"name").toString();
        c.date = date(commit.value(u"committer").toObject().value(u"date"));
        if (!c.date.isValid()) c.date = date(commit.value(u"author").toObject().value(u"date"));
        out << c;
    }
    return out;
}

QList<File> parseFiles(const QJsonArray& json) {
    QList<File> out;
    for (const QJsonValue& v : json) {
        const QJsonObject o = v.toObject();
        File f;
        f.path = o.value(u"filename").toString();
        f.previousPath = o.value(u"previous_filename").toString();
        f.status = o.value(u"status").toString();
        f.additions = o.value(u"additions").toInt();
        f.deletions = o.value(u"deletions").toInt();
        f.patch = o.value(u"patch").toString().toUtf8();
        out << f;
    }
    return out;
}

QByteArray unifiedDiff(const File& file) {
    const QByteArray oldPath = (file.previousPath.isEmpty() ? file.path : file.previousPath).toUtf8();
    const QByteArray newPath = file.path.toUtf8();
    QByteArray out = "diff --git a/" + oldPath + " b/" + newPath + '\n';
    const bool added = file.status == QLatin1String("added");
    const bool removed = file.status == QLatin1String("removed");
    if (added) out += "new file mode 100644\n";
    if (removed) out += "deleted file mode 100644\n";
    if (!file.previousPath.isEmpty() && file.previousPath != file.path)
        out += "rename from " + oldPath + "\nrename to " + newPath + '\n';
    if (file.patch.isEmpty()) return out;
    out += "--- " + (added ? QByteArray("/dev/null") : "a/" + oldPath) + '\n';
    out += "+++ " + (removed ? QByteArray("/dev/null") : "b/" + newPath) + '\n';
    out += file.patch;
    if (!out.endsWith('\n')) out += '\n';
    return out;
}

QList<CheckRun> parseCheckRuns(const QJsonObject& json) {
    QList<CheckRun> out;
    for (const QJsonValue& v : json.value(u"check_runs").toArray()) {
        const QJsonObject o = v.toObject();
        out << CheckRun{o.value(u"name").toString(), o.value(u"status").toString(), o.value(u"conclusion").toString(),
                        o.value(u"html_url").toString()};
    }
    return out;
}

QList<CheckRun> parseStatuses(const QJsonObject& combined) {
    QList<CheckRun> out;
    for (const QJsonValue& v : combined.value(u"statuses").toArray()) {
        const QJsonObject o = v.toObject();
        const QString state = o.value(u"state").toString();
        CheckRun r;
        r.name = o.value(u"context").toString();
        r.url = o.value(u"target_url").toString();
        if (state == QLatin1String("pending")) {
            r.status = QStringLiteral("in_progress");
        } else {
            r.status = QStringLiteral("completed");
            r.conclusion = state == QLatin1String("error") ? QStringLiteral("failure") : state;
        }
        out << r;
    }
    return out;
}

QString overallChecks(const QList<CheckRun>& runs) {
    if (runs.isEmpty()) return {};
    bool pending = false;
    for (const CheckRun& r : runs) {
        if (r.status != QLatin1String("completed")) {
            pending = true;
            continue;
        }
        if (r.conclusion == QLatin1String("failure") || r.conclusion == QLatin1String("timed_out") ||
            r.conclusion == QLatin1String("action_required") || r.conclusion == QLatin1String("cancelled"))
            return QStringLiteral("failure");
    }
    return pending ? QStringLiteral("pending") : QStringLiteral("success");
}

QList<Thread> threadsOf(const QList<Comment>& reviewComments) {
    QList<Thread> threads;
    QHash<qint64, int> threadOf;  // comment id -> thread index
    QList<Comment> sorted = reviewComments;
    std::stable_sort(sorted.begin(), sorted.end(), [](const Comment& a, const Comment& b) { return a.created < b.created; });
    for (const Comment& c : sorted) {
        if (c.inReplyTo != 0 && threadOf.contains(c.inReplyTo)) {
            const int t = threadOf.value(c.inReplyTo);
            threads[t].comments << c;
            threadOf.insert(c.id, t);
            continue;
        }
        threadOf.insert(c.id, int(threads.size()));
        threads << Thread{{c}, {}, false};
    }
    return threads;
}

void applyThreadStates(QList<Thread>& threads, const QJsonArray& nodes) {
    QHash<qint64, std::pair<QString, bool>> byFirst;
    for (const QJsonValue& v : nodes) {
        const QJsonObject o = v.toObject();
        const QJsonArray first = o.value(u"comments").toObject().value(u"nodes").toArray();
        if (first.isEmpty()) continue;
        byFirst.insert(first.first().toObject().value(u"databaseId").toInteger(),
                       {o.value(u"id").toString(), o.value(u"isResolved").toBool()});
    }
    for (Thread& t : threads) {
        if (t.comments.isEmpty()) continue;
        const auto it = byFirst.constFind(t.comments.first().id);
        if (it == byFirst.cend()) continue;
        t.nodeId = it->first;
        t.resolved = it->second;
    }
}

QList<Entry> conversation(const QList<Comment>& comments, const QList<Review>& reviews, const QList<Thread>& threads,
                          const QList<Event>& events, const QList<Commit>& commits) {
    // Each item with a date, and an order among those of the same date (a review before its
    // threads).
    struct Item {
        QDateTime when;
        int order = 0;
        Entry entry;
    };
    QList<Item> items;
    int order = 0;
    for (const Comment& c : comments) {
        Entry e;
        e.kind = Entry::Kind::Comment;
        e.when = c.created;
        e.comment = c;
        items << Item{c.created, order++, e};
    }
    QHash<qint64, QList<const Thread*>> threadsOfReview;
    QList<const Thread*> loose;
    QSet<qint64> reviewIds;
    for (const Review& r : reviews) reviewIds.insert(r.id);
    for (const Thread& t : threads) {
        const qint64 review = t.comments.first().reviewId;
        if (review != 0 && reviewIds.contains(review)) threadsOfReview[review] << &t;
        else loose << &t;
    }
    for (const Review& r : reviews) {
        const QList<const Thread*> started = threadsOfReview.value(r.id);
        if (r.state == QLatin1String("PENDING")) continue;  // a draft of mine, not sent yet
        const bool says = !r.body.trimmed().isEmpty() || r.state != QLatin1String("COMMENTED");
        if (!says && started.isEmpty()) continue;  // only replies, shown in their threads
        Entry e;
        e.kind = Entry::Kind::Review;
        e.when = r.submitted;
        e.review = r;
        items << Item{r.submitted, order++, e};
        for (const Thread* t : started) {
            Entry te;
            te.kind = Entry::Kind::Thread;
            te.when = r.submitted;
            te.thread = *t;
            items << Item{r.submitted, order++, te};
        }
    }
    for (const Thread* t : loose) {
        Entry te;
        te.kind = Entry::Kind::Thread;
        te.when = t->comments.first().created;
        te.thread = *t;
        items << Item{te.when, order++, te};
    }
    for (const Event& ev : events) {
        Entry e;
        e.kind = Entry::Kind::Event;
        e.when = ev.when;
        e.event = ev;
        items << Item{ev.when, order++, e};
    }
    for (const Commit& c : commits) {
        Entry e;
        e.kind = Entry::Kind::Commits;
        e.when = c.date;
        e.commits = {c};
        items << Item{c.date, order++, e};
    }
    std::stable_sort(items.begin(), items.end(), [](const Item& a, const Item& b) {
        if (a.when != b.when) return a.when < b.when;
        return a.order < b.order;
    });
    QList<Entry> out;
    for (const Item& i : items) {
        if (i.entry.kind == Entry::Kind::Commits && !out.isEmpty() && out.last().kind == Entry::Kind::Commits) {
            out.last().commits << i.entry.commits;
            continue;
        }
        out << i.entry;
    }
    return out;
}

QString nextPage(const QByteArray& link) {
    // <https://api.github.com/...&page=2>; rel="next", <...>; rel="last"
    for (const QByteArray& part : link.split(',')) {
        const QByteArray p = part.trimmed();
        if (!p.contains("rel=\"next\"")) continue;
        const qsizetype open = p.indexOf('<');
        const qsizetype close = p.indexOf('>');
        if (open >= 0 && close > open) return QString::fromUtf8(p.mid(open + 1, close - open - 1));
    }
    return {};
}

QString proposedBase(const QString& branch, const QStringList& branches, const QString& develop, const QString& production,
                     const QString& featurePrefix, const QString& fallback) {
    const bool feature = !featurePrefix.isEmpty() && branch.startsWith(featurePrefix);
    const bool toProduction = branch.startsWith(QLatin1String("release/")) || branch.startsWith(QLatin1String("hotfix/"));
    if (feature && !develop.isEmpty() && branches.contains(develop)) return develop;
    if (toProduction && !production.isEmpty() && branches.contains(production)) return production;
    return fallback;
}

QString proposedTitle(const QString& branch, const QStringList& subjects) {
    if (subjects.size() == 1 && !subjects.first().trimmed().isEmpty()) return subjects.first().trimmed();
    QString name = branch.section(u'/', -1);
    name.replace(u'-', u' ').replace(u'_', u' ');
    name = name.simplified();
    if (!name.isEmpty()) name[0] = name[0].toUpper();
    return name;
}

}  // namespace plumacode::github

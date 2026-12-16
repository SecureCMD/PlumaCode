// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "github/GitHubSession.h"

#include <QJsonArray>
#include <QUrl>

#include <memory>

#include "github/GitHubAccount.h"

namespace plumacode::github {

namespace {

QString encoded(const QString& text) { return QString::fromLatin1(QUrl::toPercentEncoding(text, "/")); }

const char kThreadsQuery[] =
    "query($owner:String!,$name:String!,$number:Int!){repository(owner:$owner,name:$name){pullRequest(number:$number){"
    "reviewThreads(first:100){nodes{id isResolved comments(first:1){nodes{databaseId}}}}}}}";

}  // namespace

Session::Session(const Repo& repo, QObject* parent) : QObject(parent), repo_(repo) {}

void Session::ready(const QString& login) {
    login_ = login;
    state_ = State::Ready;
    emit stateChanged();
}

bool Session::handle(const Error& error) {
    if (!error.unauthorized()) return false;
    account::forget(repo_.host, source_ == QLatin1String("git"));
    signOut();
    return true;
}

void Session::connectAccount() {
    state_ = State::Looking;
    emit stateChanged();
    QPointer<Session> self(this);
    account::find(repo_.host, this, [self](std::optional<account::Token> token) {
        if (!self) return;
        if (!token) {
            self->state_ = State::SignedOut;
            emit self->stateChanged();
            return;
        }
        if (!self->client_) self->client_ = new Client(self->repo_, token->value, self);
        self->client_->setToken(token->value);
        self->source_ = token->source;
        self->client_->get(QStringLiteral("/user"), [self, token](const QJsonValue& json, const Error& error) {
            if (!self) return;
            if (!error.ok()) {
                // A token GitHub does not take (an old password in git's helper…): sign in.
                if (error.unauthorized() || error.status == 403) account::forget(self->repo_.host, false);
                self->state_ = State::SignedOut;
                emit self->stateChanged();
                return;
            }
            account::Token known = *token;
            known.login = json.toObject().value(u"login").toString();
            account::remember(self->repo_.host, known);
            self->ready(known.login);
        });
    });
}

void Session::useToken(const QString& token, bool keep, std::function<void(const Error& error, bool kept)> done) {
    if (!client_) client_ = new Client(repo_, token, this);
    client_->setToken(token);
    QPointer<Session> self(this);
    client_->get(QStringLiteral("/user"), [self, token, keep, done](const QJsonValue& json, const Error& error) {
        if (!self) return;
        if (!error.ok()) {
            done(error, false);
            return;
        }
        const QString login = json.toObject().value(u"login").toString();
        account::remember(self->repo_.host, account::Token{token, QStringLiteral("signin"), login});
        self->source_ = QStringLiteral("signin");
        self->ready(login);
        if (!keep) {
            done({}, false);
            return;
        }
        account::store(self->repo_.host, login, token, self, [done](bool kept) { done({}, kept); });
    });
}

void Session::signOut() {
    account::forget(repo_.host, false);
    login_.clear();
    state_ = State::SignedOut;
    emit stateChanged();
}

void Session::pulls(const QString& state, PullsDone done) {
    if (!client_) return done({}, Error{401, {}});
    QPointer<Session> self(this);
    client_->getAll(client_->repoPath(QStringLiteral("/pulls?state=%1&sort=updated&direction=desc").arg(state)),
                    [self, done](const QJsonValue& json, const Error& error) {
                        if (!self) return;
                        self->handle(error);
                        done(parsePulls(json.toArray()), error);
                    },
                    state == QLatin1String("open") ? 10 : 2);
}

void Session::checksOf(const QString& sha, std::function<void(const QList<CheckRun>& runs)> done) {
    if (!client_ || sha.isEmpty()) return;
    auto runs = std::make_shared<QList<CheckRun>>();
    auto left = std::make_shared<int>(2);
    auto one = [runs, left, done](const QList<CheckRun>& more) {
        *runs << more;
        if (--*left == 0) done(*runs);
    };
    client_->get(client_->repoPath(QStringLiteral("/commits/%1/check-runs?per_page=100").arg(sha)),
                 [one](const QJsonValue& json, const Error&) { one(parseCheckRuns(json.toObject())); });
    client_->get(client_->repoPath(QStringLiteral("/commits/%1/status").arg(sha)),
                 [one](const QJsonValue& json, const Error&) { one(parseStatuses(json.toObject())); });
}

void Session::detail(int number, DetailDone done) {
    if (!client_) return done({}, Error{401, {}});
    struct Gather {
        Detail detail;
        Error error;
        int left = 0;
        QJsonArray threadNodes;
    };
    auto g = std::make_shared<Gather>();
    QPointer<Session> self(this);
    auto finishOne = [self, g, done] {
        if (--g->left > 0) return;
        if (!self) return;
        Detail& d = g->detail;
        d.threads = threadsOf(d.reviewComments);
        applyThreadStates(d.threads, g->threadNodes);
        d.conversation = conversation(d.comments, d.reviews, d.threads, d.events, d.commits);
        self->handle(g->error);
        done(d, g->error);
    };
    auto keep = [g](const Error& error) {
        if (!error.ok() && g->error.ok()) g->error = error;
    };
    const QString pull = client_->repoPath(QStringLiteral("/pulls/%1").arg(number));
    const QString issue = client_->repoPath(QStringLiteral("/issues/%1").arg(number));
    g->left = 8;
    client_->get(pull, [self, g, keep, finishOne](const QJsonValue& json, const Error& error) {
        keep(error);
        g->detail.pull = parsePull(json.toObject());
        if (!self || !error.ok() || g->detail.pull.headSha.isEmpty()) {
            finishOne();  // the checks' turn too
            finishOne();
            return;
        }
        self->checksOf(g->detail.pull.headSha, [g, finishOne](const QList<CheckRun>& runs) {
            g->detail.checks = runs;
            finishOne();
        });
        finishOne();
    });
    client_->getAll(issue + QStringLiteral("/comments"), [g, keep, finishOne](const QJsonValue& json, const Error& error) {
        keep(error);
        g->detail.comments = parseComments(json.toArray(), false);
        finishOne();
    });
    client_->getAll(pull + QStringLiteral("/reviews"), [g, keep, finishOne](const QJsonValue& json, const Error& error) {
        keep(error);
        g->detail.reviews = parseReviews(json.toArray());
        finishOne();
    });
    client_->getAll(pull + QStringLiteral("/comments"), [g, keep, finishOne](const QJsonValue& json, const Error& error) {
        keep(error);
        g->detail.reviewComments = parseComments(json.toArray(), true);
        finishOne();
    });
    client_->getAll(issue + QStringLiteral("/events"), [g, finishOne](const QJsonValue& json, const Error&) {
        g->detail.events = parseEvents(json.toArray());  // only adds to the story: no error for it
        finishOne();
    });
    client_->getAll(pull + QStringLiteral("/commits"), [g, keep, finishOne](const QJsonValue& json, const Error& error) {
        keep(error);
        g->detail.commits = parseCommits(json.toArray());
        finishOne();
    }, 3);
    client_->getAll(pull + QStringLiteral("/files"), [g, keep, finishOne](const QJsonValue& json, const Error& error) {
        keep(error);
        g->detail.files = parseFiles(json.toArray());
        finishOne();
    }, 30);
    const QJsonObject vars{{QStringLiteral("owner"), repo_.owner}, {QStringLiteral("name"), repo_.name}, {QStringLiteral("number"), number}};
    ++g->left;
    client_->graphql(QString::fromLatin1(kThreadsQuery), vars, [g, finishOne](const QJsonValue& json, const Error&) {
        g->threadNodes = json.toObject()
                             .value(u"repository").toObject()
                             .value(u"pullRequest").toObject()
                             .value(u"reviewThreads").toObject()
                             .value(u"nodes").toArray();
        finishOne();
    });
}

void Session::threads(int number, ThreadsDone done) {
    if (!client_) return done({}, Error{401, {}});
    struct Gather {
        QList<Comment> comments;
        QJsonArray nodes;
        Error error;
        int left = 2;
    };
    auto g = std::make_shared<Gather>();
    QPointer<Session> self(this);
    auto finishOne = [self, g, done] {
        if (--g->left > 0 || !self) return;
        QList<Thread> threads = threadsOf(g->comments);
        applyThreadStates(threads, g->nodes);
        self->handle(g->error);
        done(threads, g->error);
    };
    client_->getAll(client_->repoPath(QStringLiteral("/pulls/%1/comments").arg(number)), [g, finishOne](const QJsonValue& json, const Error& error) {
        g->error = error;
        g->comments = parseComments(json.toArray(), true);
        finishOne();
    });
    const QJsonObject vars{{QStringLiteral("owner"), repo_.owner}, {QStringLiteral("name"), repo_.name}, {QStringLiteral("number"), number}};
    client_->graphql(QString::fromLatin1(kThreadsQuery), vars, [g, finishOne](const QJsonValue& json, const Error&) {
        g->nodes = json.toObject()
                       .value(u"repository").toObject()
                       .value(u"pullRequest").toObject()
                       .value(u"reviewThreads").toObject()
                       .value(u"nodes").toArray();
        finishOne();
    });
}

void Session::comment(int number, const QString& body, CommentDone done) {
    QPointer<Session> self(this);
    client_->send("POST", client_->repoPath(QStringLiteral("/issues/%1/comments").arg(number)), {{QStringLiteral("body"), body}},
                  [self, done](const QJsonValue& json, const Error& error) {
                      if (self) self->handle(error);
                      done(parseComment(json.toObject(), false), error);
                  });
}

void Session::reply(int number, qint64 commentId, const QString& body, CommentDone done) {
    QPointer<Session> self(this);
    client_->send("POST", client_->repoPath(QStringLiteral("/pulls/%1/comments/%2/replies").arg(number).arg(commentId)),
                  {{QStringLiteral("body"), body}}, [self, done](const QJsonValue& json, const Error& error) {
                      if (self) self->handle(error);
                      done(parseComment(json.toObject(), true), error);
                  });
}

void Session::editComment(const Comment& comment, const QString& body, CommentDone done) {
    const QString path = comment.onCode ? QStringLiteral("/pulls/comments/%1") : QStringLiteral("/issues/comments/%1");
    const bool onCode = comment.onCode;
    QPointer<Session> self(this);
    client_->send("PATCH", client_->repoPath(path.arg(comment.id)), {{QStringLiteral("body"), body}},
                  [self, done, onCode](const QJsonValue& json, const Error& error) {
                      if (self) self->handle(error);
                      done(parseComment(json.toObject(), onCode), error);
                  });
}

void Session::deleteComment(const Comment& comment, ErrorDone done) {
    const QString path = comment.onCode ? QStringLiteral("/pulls/comments/%1") : QStringLiteral("/issues/comments/%1");
    QPointer<Session> self(this);
    client_->send("DELETE", client_->repoPath(path.arg(comment.id)), {}, [self, done](const QJsonValue&, const Error& error) {
        if (self) self->handle(error);
        done(error);
    });
}

void Session::setOpen(int number, bool open, PullDone done) {
    QPointer<Session> self(this);
    client_->send("PATCH", client_->repoPath(QStringLiteral("/pulls/%1").arg(number)),
                  {{QStringLiteral("state"), open ? QStringLiteral("open") : QStringLiteral("closed")}},
                  [self, done](const QJsonValue& json, const Error& error) {
                      if (self) self->handle(error);
                      done(parsePull(json.toObject()), error);
                  });
}

void Session::create(const NewPull& pull, PullDone done) {
    QJsonObject body{{QStringLiteral("title"), pull.title},
                     {QStringLiteral("head"), pull.head},
                     {QStringLiteral("base"), pull.base},
                     {QStringLiteral("body"), pull.body},
                     {QStringLiteral("draft"), pull.draft}};
    QPointer<Session> self(this);
    client_->send("POST", client_->repoPath(QStringLiteral("/pulls")), body, [self, pull, done](const QJsonValue& json, const Error& error) {
        if (!self) return;
        if (!error.ok()) {
            self->handle(error);
            done({}, error);
            return;
        }
        const PullRequest made = parsePull(json.toObject());
        // Reviewers and labels after it is made; what fails there is said, the pull request stays.
        auto left = std::make_shared<int>(1);
        auto firstError = std::make_shared<Error>();
        auto end = [made, done, left, firstError] {
            if (--*left == 0) done(made, *firstError);
        };
        auto note = [firstError](const Error& e) {
            if (!e.ok() && firstError->ok()) *firstError = e;
        };
        if (!pull.reviewers.isEmpty()) {
            ++*left;
            self->client_->send("POST", self->client_->repoPath(QStringLiteral("/pulls/%1/requested_reviewers").arg(made.number)),
                                {{QStringLiteral("reviewers"), QJsonArray::fromStringList(pull.reviewers)}},
                                [end, note](const QJsonValue&, const Error& e) {
                                    note(e);
                                    end();
                                });
        }
        if (!pull.labels.isEmpty()) {
            ++*left;
            self->client_->send("POST", self->client_->repoPath(QStringLiteral("/issues/%1/labels").arg(made.number)),
                                {{QStringLiteral("labels"), QJsonArray::fromStringList(pull.labels)}},
                                [end, note](const QJsonValue&, const Error& e) {
                                    note(e);
                                    end();
                                });
        }
        end();
    });
}

void Session::repoInfo(std::function<void(const RepoInfo& info, const Error& error)> done) {
    auto info = std::make_shared<RepoInfo>();
    auto error = std::make_shared<Error>();
    auto left = std::make_shared<int>(2);
    auto end = [info, error, left, done] {
        if (--*left == 0) done(*info, *error);
    };
    QPointer<Session> self(this);
    client_->get(client_->repoPath(), [self, info, error, end](const QJsonValue& json, const Error& e) {
        if (self) self->handle(e);
        if (!e.ok()) *error = e;
        const QJsonObject o = json.toObject();
        info->defaultBranch = o.value(u"default_branch").toString();
        info->allowMerge = o.value(u"allow_merge_commit").toBool(true);
        info->allowSquash = o.value(u"allow_squash_merge").toBool(true);
        info->allowRebase = o.value(u"allow_rebase_merge").toBool(true);
        info->deleteBranchOnMerge = o.value(u"delete_branch_on_merge").toBool();
        info->canPush = o.value(u"permissions").toObject().value(u"push").toBool();
        end();
    });
    client_->getAll(client_->repoPath(QStringLiteral("/branches")), [info, error, end](const QJsonValue& json, const Error& e) {
        if (!e.ok() && error->ok()) *error = e;
        for (const QJsonValue& b : json.toArray()) info->branches << b.toObject().value(u"name").toString();
        end();
    }, 10);
}

void Session::pullOfBranch(const QString& branch, PullDone done) {
    QPointer<Session> self(this);
    client_->get(client_->repoPath(QStringLiteral("/pulls?state=open&head=%1:%2").arg(repo_.owner, encoded(branch))),
                 [self, done](const QJsonValue& json, const Error& error) {
                     if (self) self->handle(error);
                     const QJsonArray list = json.toArray();
                     done(list.isEmpty() ? PullRequest{} : parsePull(list.first().toObject()), error);
                 });
}

void Session::submitReview(int number, const QString& commitId, const QString& event, const QString& body,
                           const QList<DraftComment>& comments, ErrorDone done) {
    QJsonArray list;
    for (const DraftComment& c : comments) {
        QJsonObject o{{QStringLiteral("path"), c.path}, {QStringLiteral("line"), c.line}, {QStringLiteral("side"), c.side},
                      {QStringLiteral("body"), c.body}};
        if (c.startLine > 0 && c.startLine < c.line) {
            o.insert(QStringLiteral("start_line"), c.startLine);
            o.insert(QStringLiteral("start_side"), c.side);
        }
        list << o;
    }
    QJsonObject review{{QStringLiteral("event"), event}, {QStringLiteral("comments"), list}};
    if (!commitId.isEmpty()) review.insert(QStringLiteral("commit_id"), commitId);
    if (!body.isEmpty()) review.insert(QStringLiteral("body"), body);
    QPointer<Session> self(this);
    client_->send("POST", client_->repoPath(QStringLiteral("/pulls/%1/reviews").arg(number)), review,
                  [self, done](const QJsonValue&, const Error& error) {
                      if (self) self->handle(error);
                      done(error);
                  });
}

void Session::resolveThread(const QString& threadId, bool resolve, ErrorDone done) {
    const QString query = resolve ? QStringLiteral("mutation($id:ID!){resolveReviewThread(input:{threadId:$id}){thread{id isResolved}}}")
                                  : QStringLiteral("mutation($id:ID!){unresolveReviewThread(input:{threadId:$id}){thread{id isResolved}}}");
    QPointer<Session> self(this);
    client_->graphql(query, {{QStringLiteral("id"), threadId}}, [self, done](const QJsonValue&, const Error& error) {
        if (self) self->handle(error);
        done(error);
    });
}

void Session::merge(int number, const QString& method, const QString& title, const QString& message, const QString& sha, MergeDone done) {
    QJsonObject body{{QStringLiteral("merge_method"), method}};
    if (!title.isEmpty()) body.insert(QStringLiteral("commit_title"), title);
    if (!message.isEmpty()) body.insert(QStringLiteral("commit_message"), message);
    if (!sha.isEmpty()) body.insert(QStringLiteral("sha"), sha);
    QPointer<Session> self(this);
    client_->send("PUT", client_->repoPath(QStringLiteral("/pulls/%1/merge").arg(number)), body,
                  [self, done](const QJsonValue& json, const Error& error) {
                      if (self) self->handle(error);
                      done(json.toObject().value(u"sha").toString(), error);
                  });
}

void Session::runs(const QString& sha, const QString& branch, RunsDone done, qint64 workflowId) {
    if (!client_) return done({}, Error{401, {}});
    QString query = QStringLiteral("?per_page=30");
    if (!sha.isEmpty()) query += QStringLiteral("&head_sha=") + sha;
    else if (!branch.isEmpty()) query += QStringLiteral("&branch=") + QString::fromUtf8(QUrl::toPercentEncoding(branch));
    QPointer<Session> self(this);
    const QString where = workflowId ? QStringLiteral("/actions/workflows/%1/runs").arg(workflowId) : QStringLiteral("/actions/runs");
    client_->get(client_->repoPath(where + query), [self, done](const QJsonValue& json, const Error& error) {
        if (!self) return;
        self->handle(error);
        done(parseRuns(json.toObject()), error);
    });
}

void Session::run(qint64 id, RunDone done, int attempt) {
    if (!client_) return done({}, Error{401, {}});
    QPointer<Session> self(this);
    QString path = QStringLiteral("/actions/runs/%1").arg(id);
    if (attempt > 0) path += QStringLiteral("/attempts/%1").arg(attempt);
    client_->get(client_->repoPath(path), [self, done](const QJsonValue& json, const Error& error) {
        if (!self) return;
        self->handle(error);
        done(error.ok() ? parseRun(json.toObject()) : WorkflowRun{}, error);
    });
}

void Session::deployments(const QString& sha, DeploymentsDone done) {
    if (!client_ || sha.isEmpty()) return done({}, Error{401, {}});
    QPointer<Session> self(this);
    client_->get(client_->repoPath(QStringLiteral("/deployments?sha=%1&per_page=30").arg(sha)), [self, done](const QJsonValue& json, const Error& error) {
        if (!self) return;
        self->handle(error);
        QList<Deployment> found = parseDeployments(json.toArray());
        if (!error.ok() || found.isEmpty()) return done(found, error);
        // Each one's latest status.
        auto all = std::make_shared<QList<Deployment>>(std::move(found));
        auto left = std::make_shared<qsizetype>(all->size());
        for (qsizetype i = 0; i < all->size(); ++i) {
            self->client_->get(self->client_->repoPath(QStringLiteral("/deployments/%1/statuses?per_page=1").arg((*all)[i].id)),
                               [all, left, i, done](const QJsonValue& statuses, const Error&) {
                                   applyDeploymentStatus((*all)[i], statuses.toArray());
                                   if (--*left == 0) done(*all, {});
                               });
        }
    });
}

void Session::workflows(WorkflowsDone done) {
    if (!client_) return done({}, Error{401, {}});
    QPointer<Session> self(this);
    client_->get(client_->repoPath(QStringLiteral("/actions/workflows?per_page=100")), [self, done](const QJsonValue& json, const Error& error) {
        if (!self) return;
        self->handle(error);
        done(parseWorkflows(json.toObject()), error);
    });
}

void Session::jobs(qint64 runId, JobsDone done, int attempt) {
    if (!client_) return done({}, Error{401, {}});
    QPointer<Session> self(this);
    const QString path = attempt > 0 ? QStringLiteral("/actions/runs/%1/attempts/%2/jobs?per_page=100").arg(runId).arg(attempt)
                                     : QStringLiteral("/actions/runs/%1/jobs?per_page=100").arg(runId);
    client_->get(client_->repoPath(path),
                 [self, done](const QJsonValue& json, const Error& error) {
                     if (!self) return;
                     self->handle(error);
                     done(parseJobs(json.toObject()), error);
                 });
}

void Session::jobLog(qint64 jobId, LogDone done) {
    if (!client_) return done({}, Error{401, {}});
    QPointer<Session> self(this);
    client_->getText(client_->repoPath(QStringLiteral("/actions/jobs/%1/logs").arg(jobId)), [self, done](const QByteArray& log, const Error& error) {
        // No handle(): a 401 may come from the storage the log is in, not from GitHub.
        if (self) done(log, error);
    });
}

void Session::rerunFailed(qint64 runId, ErrorDone done, bool debug) {
    post(QStringLiteral("/actions/runs/%1/rerun-failed-jobs").arg(runId), debug, std::move(done));
}

void Session::rerunAll(qint64 runId, ErrorDone done, bool debug) {
    post(QStringLiteral("/actions/runs/%1/rerun").arg(runId), debug, std::move(done));
}

void Session::rerunJob(qint64 jobId, ErrorDone done, bool debug) {
    post(QStringLiteral("/actions/jobs/%1/rerun").arg(jobId), debug, std::move(done));
}

void Session::post(const QString& path, bool debug, ErrorDone done) {
    if (!client_) return done(Error{401, {}});
    QJsonObject body;
    if (debug) body.insert(QStringLiteral("enable_debug_logging"), true);
    QPointer<Session> self(this);
    client_->send("POST", client_->repoPath(path), body, [self, done](const QJsonValue&, const Error& error) {
        if (!self) return;
        self->handle(error);
        done(error);
    });
}

void Session::cancelRun(qint64 runId, ErrorDone done) {
    post(QStringLiteral("/actions/runs/%1/cancel").arg(runId), false, std::move(done));
}

void Session::fileAt(const QString& path, const QString& ref, TextDone done) {
    if (!client_) return done({}, Error{401, {}});
    QPointer<Session> self(this);
    QString encodedPath;
    for (const QString& part : path.split(u'/')) encodedPath += u'/' + encoded(part);
    client_->get(client_->repoPath(QStringLiteral("/contents%1?ref=%2").arg(encodedPath, encoded(ref))),
                 [self, done](const QJsonValue& json, const Error& error) {
                     if (!self) return;
                     self->handle(error);
                     if (!error.ok()) return done({}, error);
                     const QByteArray content = json.toObject().value(u"content").toString().toLatin1();
                     done(QString::fromUtf8(QByteArray::fromBase64(content.simplified().replace(' ', ""))), {});
                 });
}

void Session::branches(BranchesDone done) {
    if (!client_) return done({}, Error{401, {}});
    QPointer<Session> self(this);
    client_->getAll(client_->repoPath(QStringLiteral("/branches")), [self, done](const QJsonValue& json, const Error& error) {
        if (!self) return;
        self->handle(error);
        QStringList names;
        for (const QJsonValue& v : json.toArray()) names << v.toObject().value(u"name").toString();
        done(names, error);
    }, 10);
}

void Session::branchHead(const QString& branch, TextDone done) {
    if (!client_) return done({}, Error{401, {}});
    QPointer<Session> self(this);
    client_->get(client_->repoPath(QStringLiteral("/branches/%1").arg(encoded(branch))), [self, done](const QJsonValue& json, const Error& error) {
        if (!self) return;
        self->handle(error);
        done(json.toObject().value(u"commit").toObject().value(u"sha").toString(), error);
    });
}

void Session::dispatch(qint64 workflowId, const QString& ref, const QJsonObject& inputs, ErrorDone done) {
    if (!client_) return done(Error{401, {}});
    QJsonObject body{{QStringLiteral("ref"), ref}};
    if (!inputs.isEmpty()) body.insert(QStringLiteral("inputs"), inputs);
    QPointer<Session> self(this);
    client_->send("POST", client_->repoPath(QStringLiteral("/actions/workflows/%1/dispatches").arg(workflowId)), body,
                  [self, done](const QJsonValue&, const Error& error) {
                      if (!self) return;
                      self->handle(error);
                      done(error);
                  });
}

void Session::deleteBranch(const QString& branch, ErrorDone done) {
    QPointer<Session> self(this);
    client_->send("DELETE", client_->repoPath(QStringLiteral("/git/refs/heads/%1").arg(encoded(branch))), {},
                  [self, done](const QJsonValue&, const Error& error) {
                      if (self) self->handle(error);
                      done(error);
                  });
}

void Session::markReady(const QString& nodeId, ErrorDone done) {
    QPointer<Session> self(this);
    client_->graphql(QStringLiteral("mutation($id:ID!){markPullRequestReadyForReview(input:{pullRequestId:$id}){pullRequest{id}}}"),
                     {{QStringLiteral("id"), nodeId}}, [self, done](const QJsonValue&, const Error& error) {
                         if (self) self->handle(error);
                         done(error);
                     });
}

}  // namespace plumacode::github

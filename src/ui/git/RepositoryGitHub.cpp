// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// GH-01..GH-08: the repository window's pull requests: the remote on GitHub, signing in, the
// list and the one chosen, opening one of a branch (pushing it first) and checking one out.

#include <QCheckBox>
#include <QMessageBox>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTreeWidget>

#include "core/GitFlow.h"
#include "git/GitRepository.h"
#include "git/GitRunner.h"
#include "github/GitHubSession.h"
#include "ui/git/GitHubDialogs.h"
#include "ui/git/RunWorkflowDialog.h"
#include "ui/git/GitSideBar.h"
#include "ui/git/PullRequestsView.h"
#include "ui/git/ActionsView.h"
#include "ui/git/RepositoryWindow.h"

using namespace plumacode;
using namespace plumacode::github;

void RepositoryWindow::findGitHub() {
    if (!repository_) return;
    const QString key = repository_->remotes().join(u'\n');
    if (key == remotesSeen_) return;
    remotesSeen_ = key;
    const QPointer<RepositoryWindow> self(this);
    // The URLs as configured ("remote.origin.url URL"), not as url.*.insteadOf rewrites them:
    // the repository named is the one on GitHub.
    repository_->runner()->read({QStringLiteral("config"), QStringLiteral("--get-regexp"), QStringLiteral("^remote\\..*\\.url$")},
                                [self](const GitRunner::Result& result) {
        if (!self) return;
        QString verbose;
        for (const QString& line : QString::fromUtf8(result.out).split(u'\n', Qt::SkipEmptyParts)) {
            const QString key = line.section(u' ', 0, 0);
            verbose += key.mid(7, key.size() - 11) + u'\t' + line.section(u' ', 1).trimmed() + QStringLiteral(" (fetch)\n");
        }
        QString remote;
        const auto repo = repoOfRemotes(verbose, &remote);
        if (repo && self->github_ && self->github_->repo() == *repo) {
            self->githubRemote_ = remote;
            return;
        }
        if (self->github_) {
            self->pullList_->setSession(nullptr);
            self->pullView_->setSession(nullptr);
            self->runList_->setSession(nullptr);
            self->runView_->setSession(nullptr);
            self->follower_->setSession(nullptr);
            self->github_->deleteLater();
            self->github_ = nullptr;
        }
        self->githubRemote_ = repo ? remote : QString();
        self->sideBar_->setPullRequests(repo.has_value(), -1);
        self->sideBar_->setActions(repo.has_value(), 0);
        if (self->repository_) self->sideBar_->update(*self->repository_);
        if (!repo) {
            if (self->showingPullRequests() || self->showingActions()) self->showWorkingCopy();
            return;
        }
        self->github_ = new Session(*repo, self);
        self->pullList_->setSession(self->github_);
        self->pullView_->setSession(self->github_);
        self->runList_->setSession(self->github_);
        self->runView_->setSession(self->github_);
        self->follower_->setSession(self->github_);
        self->github_->connectAccount();
    });
}

bool RepositoryWindow::showingPullRequests() const { return middleStack_->currentWidget() == pullList_; }

void RepositoryWindow::showPullRequests() {
    if (!github_) return;
    middleStack_->setCurrentWidget(pullList_);
    rightStack_->setCurrentWidget(pullView_);
    if (QTreeWidgetItem* item = sideBar_->itemFor(GitSideBar::Kind::PullRequests, {}); item && sideBar_->tree()->currentItem() != item) {
        const QSignalBlocker block(sideBar_->tree());
        sideBar_->tree()->setCurrentItem(item);
    }
}

bool RepositoryWindow::showingActions() const { return middleStack_->currentWidget() == runList_; }

void RepositoryWindow::showActions() {
    if (!github_) return;
    middleStack_->setCurrentWidget(runList_);
    rightStack_->setCurrentWidget(runView_);
    if (QTreeWidgetItem* item = sideBar_->itemFor(GitSideBar::Kind::Actions, {}); item && sideBar_->tree()->currentItem() != item) {
        const QSignalBlocker block(sideBar_->tree());
        sideBar_->tree()->setCurrentItem(item);
    }
}

void RepositoryWindow::followRuns(const QString& sha, const QString& branch) {
    if (!github_ || github_->state() != Session::State::Ready || sha.isEmpty()) return;
    follower_->follow(sha, branch);
}

void RepositoryWindow::runWorkflow(const Workflow& workflow) {
    if (!github_ || github_->state() != Session::State::Ready) return;
    QString branch = runList_->currentBranch();
    if (branch.isEmpty() && repository_) branch = repository_->status().branch;
    RunWorkflowDialog dialog(github_, workflow, branch, this);
    // github_ may go while the dialog waits (the remote changed under it).
    if (dialog.exec() != QDialog::Accepted || !github_) return;
    const QString ref = dialog.branch();
    statusBar()->showMessage(tr("GitHub will run %1 on %2 in a few seconds.").arg(workflow.name, ref), 8000);
    // The run is of the branch's latest commit: followed as after a push.
    QPointer<RepositoryWindow> self(this);
    github_->branchHead(ref, [self, ref](const QString& sha, const Error& error) {
        if (!self || !error.ok() || sha.isEmpty()) return;
        self->followRuns(sha, ref);
    });
}

void RepositoryWindow::signInToGitHub() {
    if (!github_) return;
    GitHubSignInDialog dialog(github_, this);
    if (dialog.exec() != QDialog::Accepted || !github_) return;
    if (dialog.property("kept").toBool() || !dialog.keepBox()->isChecked())
        statusBar()->showMessage(tr("Signed in to GitHub as %1.").arg(github_->login()), 6000);
    else
        statusBar()->showMessage(tr("Signed in to GitHub as %1. git has no credential helper to keep the token: it lasts until "
                                    "PlumaCode is closed.")
                                     .arg(github_->login()),
                                 10000);
}

void RepositoryWindow::newPullRequest(const QString& wanted) {
    if (!repository_ || !github_) return;
    if (github_->state() != Session::State::Ready) {
        signInToGitHub();
        if (!github_ || github_->state() != Session::State::Ready) return;
    }
    const QString branch = wanted.isEmpty() ? repository_->branch() : wanted;
    if (branch.isEmpty()) {
        failed(tr("Could not open a pull request."), tr("No branch is checked out (HEAD is detached)."));
        return;
    }
    // Whether GitHub has all of the branch: it follows the branch on that remote, with nothing
    // more here.
    bool push = true;
    for (const gitparse::Ref& r : repository_->refs())
        if (r.kind == gitparse::Ref::Kind::Local && r.name == branch)
            push = r.upstream != githubRemote_ + u'/' + branch || r.upstreamGone || r.ahead > 0;
    statusBar()->showMessage(tr("Asking GitHub…"));
    const QPointer<RepositoryWindow> self(this);
    github_->pullOfBranch(branch, [self, branch, push](const PullRequest& existing, const Error& error) {
        if (!self || !self->github_) return;
        if (error.ok() && existing.number > 0) {
            self->statusBar()->showMessage(tr("%1 already has an open pull request: #%2.").arg(branch).arg(existing.number), 8000);
            self->showPullRequests();
            self->pullList_->select(existing.number);
            self->pullView_->showPull(existing.number);
            return;
        }
        self->github_->repoInfo([self, branch, push](const Session::RepoInfo& info, const Error& error) {
            if (!self || !self->repository_) return;
            self->statusBar()->clearMessage();
            if (!error.ok()) {
                self->failed(tr("Could not open a pull request."), error.message);
                return;
            }
            const gitflow::Config& flow = self->repository_->flowConfig();
            const QString base = proposedBase(branch, info.branches, flow.initialized ? flow.development : QString(),
                                              flow.initialized ? flow.production : QString(),
                                              flow.initialized ? flow.feature : QStringLiteral("feature/"), info.defaultBranch);
            // The commits it brings: their subjects make the title and the description.
            const QStringList log{QStringLiteral("log"), QStringLiteral("--no-merges"), QStringLiteral("--format=%s"), QStringLiteral("-n"),
                                  QStringLiteral("50"), self->githubRemote_ + u'/' + base + QStringLiteral(".."), QStringLiteral("refs/heads/") + branch,
                                  QStringLiteral("--")};
            self->repository_->runner()->read(log, [self, branch, push, base, info](const GitRunner::Result& result) {
                if (!self || !self->github_) return;
                QStringList subjects;
                if (result.ok()) subjects = QString::fromUtf8(result.out).split(u'\n', Qt::SkipEmptyParts);
                QString body;
                if (subjects.size() > 1)
                    for (auto it = subjects.crbegin(); it != subjects.crend(); ++it) body += QStringLiteral("- ") + *it + u'\n';
                QStringList bases = info.branches;
                bases.removeAll(branch);
                const QString note = push ? tr("%1 will be pushed to %2 first.").arg(branch, self->githubRemote_) : QString();
                NewPullRequestDialog dialog(branch, bases, base, proposedTitle(branch, subjects.size() == 1 ? subjects : QStringList()), body,
                                            note, self);
                if (dialog.exec() != QDialog::Accepted || !self) return;
                const Session::NewPull pull = dialog.pull();
                auto create = [self, pull] {
                    if (!self || !self->github_) return;
                    self->statusBar()->showMessage(tr("Opening the pull request…"));
                    self->github_->create(pull, [self](const PullRequest& made, const Error& error) {
                        if (!self) return;
                        self->statusBar()->clearMessage();
                        if (made.number == 0) {
                            self->failed(tr("Could not open the pull request."), error.message);
                            return;
                        }
                        if (!error.ok()) self->failed(tr("Pull request #%1 is open, but not all of it went through.").arg(made.number), error.message);
                        else self->statusBar()->showMessage(tr("Pull request #%1 opened.").arg(made.number), 8000);
                        self->showPullRequests();
                        self->pullList_->reload();
                        self->pullView_->showPull(made.number);
                    });
                };
                if (!push) return create();
                self->remoteStarted(tr("Pushing %1…").arg(branch));
                self->repository_->runRemote({QStringLiteral("push"), QStringLiteral("--set-upstream"), self->githubRemote_,
                                              QStringLiteral("refs/heads/%1:refs/heads/%1").arg(branch)},
                                             [self, create, branch](const GitRepository::Outcome& o) {
                                                 if (!self) return;
                                                 self->remoteEnded(tr("Push"), o);
                                                 if (o.ok) create();
                                             });
            });
        });
    });
}

void RepositoryWindow::checkoutPullRequest(const PullRequest& pull) {
    if (!repository_ || !github_ || pull.headRef.isEmpty()) return;
    const bool here = pull.headRepo.isEmpty() || pull.headRepo.compare(github_->repo().fullName(), Qt::CaseInsensitive) == 0;
    const QString remote = githubRemote_;
    const QPointer<RepositoryWindow> self(this);
    if (here) {
        // Its branch from the remote, then the local branch that follows it (made if needed).
        remoteStarted(tr("Fetching %1…").arg(pull.headRef));
        repository_->runRemote({QStringLiteral("fetch"), remote, QStringLiteral("+refs/heads/%1:refs/remotes/%2/%1").arg(pull.headRef, remote)},
                               [self, pull, remote](const GitRepository::Outcome& o) {
                                   if (!self) return;
                                   self->remoteEnded(tr("Fetch"), o);
                                   if (!o.ok || !self->repository_) return;
                                   const QString local = self->repository_->localFor(remote + u'/' + pull.headRef);
                                   if (!local.isEmpty()) checkout(self, self->repository_, local, false);
                                   else checkout(self, self->repository_, remote + u'/' + pull.headRef, true);
                               });
        return;
    }
    // From a fork: GitHub keeps its head in refs/pull/N/head.
    const QString local = QStringLiteral("pr/%1").arg(pull.number);
    if (repository_->branch() == local) {
        remoteStarted(tr("Fetching #%1…").arg(pull.number));
        repository_->runRemote({QStringLiteral("pull"), QStringLiteral("--ff-only"), remote, QStringLiteral("refs/pull/%1/head").arg(pull.number)},
                               [self](const GitRepository::Outcome& o) {
                                   if (self) self->remoteEnded(tr("Pull"), o);
                               });
        return;
    }
    remoteStarted(tr("Fetching #%1…").arg(pull.number));
    repository_->runRemote({QStringLiteral("fetch"), remote, QStringLiteral("+refs/pull/%1/head:refs/heads/%2").arg(pull.number).arg(local)},
                           [self, local](const GitRepository::Outcome& o) {
                               if (!self) return;
                               self->remoteEnded(tr("Fetch"), o);
                               if (o.ok && self->repository_) checkout(self, self->repository_, local, false);
                           });
}

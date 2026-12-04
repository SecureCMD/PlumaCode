// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// GT-32..GT-34: the repository window's commands on branches, remote branches, tags, stashes
// and commits, from the context menus of the side bar and the history.

#include <QCheckBox>
#include <QDir>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QStatusBar>

#include "core/GitFlow.h"
#include "git/GitRepository.h"
#include "ui/git/GitInputDialog.h"
#include "ui/git/GitSideBar.h"
#include "ui/git/HistoryView.h"
#include "ui/git/RepositoryWindow.h"

using namespace plumacode;

namespace {

bool hasLocal(const GitRepository* repo, const QString& name) {
    for (const gitparse::Ref& r : repo->refs())
        if (r.kind == gitparse::Ref::Kind::Local && r.name == name) return true;
    return false;
}

bool hasRef(const GitRepository* repo, gitparse::Ref::Kind kind, const QString& name) {
    for (const gitparse::Ref& r : repo->refs())
        if (r.kind == kind && r.name == name) return true;
    return false;
}

const gitparse::Ref* localRef(const GitRepository* repo, const QString& name) {
    for (const gitparse::Ref& r : repo->refs())
        if (r.kind == gitparse::Ref::Kind::Local && r.name == name) return &r;
    return nullptr;
}

QMessageBox* question(QWidget* parent, const QString& name, const QString& title, const QString& text, const QString& info,
                      const QString& yes, bool destructive) {
    auto* box = new QMessageBox(destructive ? QMessageBox::Warning : QMessageBox::Question, title, text, QMessageBox::NoButton, parent);
    box->setObjectName(name);
    box->setInformativeText(info);
    QPushButton* ok = box->addButton(yes, destructive ? QMessageBox::DestructiveRole : QMessageBox::AcceptRole);
    QPushButton* cancel = box->addButton(QMessageBox::Cancel);
    box->setDefaultButton(destructive ? cancel : ok);
    box->setAttribute(Qt::WA_DeleteOnClose);
    ok->setObjectName(QStringLiteral("yes"));
    return box;
}

// Runs `then` when the box's "yes" button is clicked.
void onYes(QMessageBox* box, std::function<void()> then) {
    QObject::connect(box, &QMessageBox::finished, box, [box, then] {
        if (box->clickedButton() && box->clickedButton()->objectName() == u"yes") then();
    });
    box->open();
}

}  // namespace

QString RepositoryWindow::remoteName() const {
    if (!repository_) return {};
    return repository_->remotes().contains(QStringLiteral("origin")) ? QStringLiteral("origin") : repository_->remotes().value(0);
}

void RepositoryWindow::report(const QString& what, const GitRepository::Outcome& outcome) {
    if (outcome.ok) {
        statusBar()->showMessage(outcome.message.isEmpty() ? tr("%1: done.").arg(what) : outcome.message, 6000);
        return;
    }
    if (outcome.conflicts) {
        auto* box = new QMessageBox(QMessageBox::Warning, what, tr("%1 stopped: some files are in conflict.").arg(what), QMessageBox::Ok, this);
        box->setObjectName(QStringLiteral("gitConflicts"));
        box->setInformativeText(tr("They are marked C in the working copy. Resolve them and stage them, then continue or abort "
                                   "from the bar above the files."));
        box->setToolTip(outcome.message);
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->open();
        return;
    }
    failed(tr("%1 did not go through.").arg(what), outcome.message);
}

void RepositoryWindow::act(const QString& what, const QStringList& arguments) {
    if (!repository_) return;
    const QPointer<RepositoryWindow> self(this);
    repository_->run(arguments, [self, what](const GitRepository::Outcome& o) {
        if (self) self->report(what, o);
    });
}

void RepositoryWindow::actRemote(const QString& what, const QStringList& arguments) {
    if (!repository_ || remoteBusy_) return;
    const QPointer<RepositoryWindow> self(this);
    remoteStarted(tr("%1…").arg(what));
    repository_->runRemote(arguments, [self, what](const GitRepository::Outcome& o) {
        if (!self) return;
        self->remoteBusy_ = false;
        self->progress_->hide();
        self->updateRemoteActions();
        self->report(what, o);
    }, [self](const QString& line) {
        if (self) self->progressText_->setText(line);
    });
}

void RepositoryWindow::fillRefMenu(QMenu* menu, int k, const QString& name) {
    if (!repository_) return;
    const auto kind = GitSideBar::Kind(k);
    const QString current = repository_->branch();
    const bool remotes = !repository_->remotes().isEmpty();
    if (kind == GitSideBar::Kind::Submodule || kind == GitSideBar::Kind::Worktree) {
        const QString full = kind == GitSideBar::Kind::Submodule ? repository_->filePath(name) : repository_->fullPath(name);
        menu->addAction(tr("Open in &Editor"), this, [this, full] { emit openRequested(full, 0); });
        return;
    }
    if (kind == GitSideBar::Kind::WorkingCopy) {
        menu->addAction(tr("&Stash Changes…"), this, &RepositoryWindow::stashChanges);
        return;
    }
    if (kind == GitSideBar::Kind::Stash) {
        menu->addAction(tr("&Apply"), this, [this, name] { applyStash(name, false); });
        menu->addAction(tr("Apply and &Drop (Pop)"), this, [this, name] { applyStash(name, true); });
        menu->addAction(tr("De&lete…"), this, [this, name] { dropStash(name); });
        return;
    }
    if (kind == GitSideBar::Kind::Local && github_) {
        menu->addAction(tr("Create Pull Re&quest…"), this, [this, name] { newPullRequest(name); });
        menu->addSeparator();
    }
    if (kind == GitSideBar::Kind::Local || kind == GitSideBar::Kind::Remote) {
        if (!current.isEmpty() && name != current) {
            menu->addAction(tr("&Merge into %1").arg(current), this, [this, name] { mergeIntoCurrent(name); });
            menu->addAction(tr("&Rebase %1 onto %2").arg(current, name), this, [this, name] { rebaseCurrentOnto(name); });
            menu->addAction(tr("Com&pare with %1").arg(current), this, [this, name] { compareWithCurrent(name); });
        }
        menu->addSeparator();
        menu->addAction(tr("New &Branch from %1…").arg(name), this, [this, name] { newBranch(name); });
        menu->addAction(tr("Create &Tag Here…"), this, [this, name] { createTag(name); });
    }
    if (kind == GitSideBar::Kind::Local) {
        menu->addAction(tr("Re&name…"), this, [this, name] { renameBranch(name); });
        QAction* del = menu->addAction(tr("&Delete…"), this, [this, name] { deleteBranch(name); });
        del->setEnabled(name != current);
        menu->addSeparator();
        const gitparse::Ref* ref = localRef(repository_, name);
        if (ref && !ref->upstream.isEmpty()) {
            menu->addAction(tr("Stop &Following %1").arg(ref->upstream), this,
                            [this, name] { act(tr("Stop following"), {QStringLiteral("branch"), QStringLiteral("--unset-upstream"), name}); });
        } else if (remotes) {
            menu->addAction(tr("&Publish on %1").arg(remoteName()), this, [this, name] { publishBranch(name); });
            QMenu* follow = menu->addMenu(tr("&Follow"));
            for (const gitparse::Ref& r : repository_->refs())
                if (r.kind == gitparse::Ref::Kind::Remote)
                    follow->addAction(r.name, this, [this, name, remote = r.name] { setUpstream(name, remote); });
            follow->setEnabled(!follow->isEmpty());
        }
    } else if (kind == GitSideBar::Kind::Remote) {
        menu->addAction(tr("&Delete from %1…").arg(name.section(u'/', 0, 0)), this, [this, name] { deleteRemoteBranch(name); });
    } else if (kind == GitSideBar::Kind::Tag) {
        if (remotes) menu->addAction(tr("&Push to %1").arg(remoteName()), this, [this, name] { pushTag(name); });
        menu->addAction(tr("&Delete…"), this, [this, name] { deleteTag(name); });
        menu->addAction(tr("New &Branch from %1…").arg(name), this, [this, name] { newBranch(name); });
    }
}

void RepositoryWindow::fillCommitMenu(QMenu* menu, const QString& oid) {
    if (!repository_) return;
    const QString current = repository_->branch();
    menu->addAction(tr("New &Branch Here…"), this, [this, oid] { newBranch(oid); });
    menu->addAction(tr("Create &Tag Here…"), this, [this, oid] { createTag(oid); });
    menu->addSeparator();
    menu->addAction(tr("&Cherry-pick into %1").arg(current.isEmpty() ? QStringLiteral("HEAD") : current), this, [this, oid] { cherryPick(oid); });
    menu->addAction(tr("&Revert…"), this, [this, oid] { revertCommit(oid); });
    menu->addAction(tr("Re&set %1 to Here…").arg(current.isEmpty() ? QStringLiteral("HEAD") : current), this, [this, oid] { resetTo(oid); });
}

void RepositoryWindow::newBranch(const QString& from) {
    if (!repository_) return;
    const QString shown = from.size() == 40 ? from.left(7) : from;
    auto* dialog = new GitInputDialog(tr("New Branch"), tr("A new branch at %1.").arg(shown), tr("&Create"), QStringLiteral("gitNewBranch"), this);
    QLineEdit* name = dialog->addField(tr("&Name:"), {}, QStringLiteral("name"));
    QCheckBox* checkout = dialog->addCheck(tr("&Check it out"), true, QStringLiteral("checkout"));
    const QPointer<GitRepository> repo(repository_);
    dialog->setCheck([name, repo] {
        const QString n = name->text().trimmed();
        if (!gitflow::validName(n)) return tr("git does not take that name for a branch.");
        if (repo && hasLocal(repo, n)) return tr("That branch exists already.");
        return QString();
    });
    connect(dialog, &QDialog::accepted, this, [this, name, checkout, from] {
        const QString n = name->text().trimmed();
        if (checkout->isChecked()) act(tr("New branch %1").arg(n), {QStringLiteral("switch"), QStringLiteral("-c"), n, from});
        else act(tr("New branch %1").arg(n), {QStringLiteral("branch"), n, from});
    });
    dialog->open();
}

void RepositoryWindow::renameBranch(const QString& old) {
    if (!repository_) return;
    auto* dialog = new GitInputDialog(tr("Rename Branch"), {}, tr("&Rename"), QStringLiteral("gitRenameBranch"), this);
    QLineEdit* name = dialog->addField(tr("&Name:"), old, QStringLiteral("name"));
    const QPointer<GitRepository> repo(repository_);
    dialog->setCheck([name, repo, old] {
        const QString n = name->text().trimmed();
        if (n == old) return tr("The name is the same.");
        if (!gitflow::validName(n)) return tr("git does not take that name for a branch.");
        if (repo && hasLocal(repo, n)) return tr("That branch exists already.");
        return QString();
    });
    connect(dialog, &QDialog::accepted, this, [this, name, old] {
        act(tr("Rename %1").arg(old), {QStringLiteral("branch"), QStringLiteral("-m"), old, name->text().trimmed()});
    });
    dialog->open();
}

void RepositoryWindow::deleteBranch(const QString& name) {
    if (!repository_) return;
    const gitparse::Ref* ref = localRef(repository_, name);
    const QString upstream = ref ? ref->upstream : QString();
    const bool remote = !upstream.isEmpty() && hasRef(repository_, gitparse::Ref::Kind::Remote, upstream);
    auto* dialog = new GitInputDialog(tr("Delete Branch"), tr("Delete the branch %1?").arg(name), tr("&Delete"), QStringLiteral("gitDeleteBranch"), this);
    QCheckBox* alsoRemote = remote ? dialog->addCheck(tr("Also delete %1 on the remote").arg(upstream), false, QStringLiteral("remote")) : nullptr;
    const QString oid = ref ? ref->oid : QString();
    connect(dialog, &QDialog::accepted, this, [this, name, upstream, alsoRemote, oid] {
        if (!repository_) return;
        const bool remoteToo = alsoRemote && alsoRemote->isChecked();
        const QPointer<RepositoryWindow> self(this);
        auto afterLocal = [self, upstream, remoteToo, name, oid] {
            if (!self) return;
            // GT-41: made again where it was.
            if (!oid.isEmpty())
                self->pushUndo(tr("Delete Branch"), [name, oid](GitRepository* repo, GitRepository::OutcomeDone d) {
                    repo->run({QStringLiteral("branch"), name, oid}, d);
                });
            if (remoteToo) self->deleteRemoteBranchNow(upstream);
        };
        repository_->run({QStringLiteral("branch"), QStringLiteral("-d"), name}, [self, name, afterLocal](const GitRepository::Outcome& o) {
            if (!self) return;
            if (o.ok) {
                self->report(tr("Delete %1").arg(name), o);
                afterLocal();
                return;
            }
            if (!o.message.contains(QStringLiteral("not fully merged"))) {
                self->report(tr("Delete %1").arg(name), o);
                return;
            }
            // Its commits are in no other branch: they would be lost from sight.
            auto* box = question(self, QStringLiteral("gitDeleteUnmerged"), tr("Delete Branch"),
                                 tr("%1 has commits that are in no other branch.").arg(name),
                                 tr("Deleting it leaves them out of every branch (the reflog keeps them for a while)."), tr("Delete &Anyway"), true);
            onYes(box, [self, name, afterLocal] {
                if (!self || !self->repository_) return;
                self->repository_->run({QStringLiteral("branch"), QStringLiteral("-D"), name}, [self, name, afterLocal](const GitRepository::Outcome& o2) {
                    if (!self) return;
                    self->report(tr("Delete %1").arg(name), o2);
                    if (o2.ok) afterLocal();
                });
            });
        });
    });
    dialog->open();
}

void RepositoryWindow::deleteRemoteBranch(const QString& remoteName) {
    auto* box = question(this, QStringLiteral("gitDeleteRemoteBranch"), tr("Delete Remote Branch"),
                         tr("Delete %1 on the remote?").arg(remoteName), tr("Everyone who uses the remote loses it."), tr("&Delete"), true);
    onYes(box, [self = QPointer<RepositoryWindow>(this), remoteName] {
        if (self) self->deleteRemoteBranchNow(remoteName);
    });
}

void RepositoryWindow::deleteRemoteBranchNow(const QString& remoteName) {
    const QString remote = remoteName.section(u'/', 0, 0);
    const QString branch = remoteName.section(u'/', 1);
    actRemote(tr("Delete %1").arg(remoteName), {QStringLiteral("push"), QStringLiteral("--progress"), remote, QStringLiteral("--delete"), branch});
}

void RepositoryWindow::mergeIntoCurrent(const QString& ref) {
    if (!repository_) return;
    const QString before = repository_->status().oid;
    const QPointer<RepositoryWindow> self(this);
    repository_->run({QStringLiteral("merge"), QStringLiteral("--no-edit"), ref}, [self, ref, before](const GitRepository::Outcome& o) {
        if (!self) return;
        self->report(tr("Merge %1").arg(ref), o);
        // GT-41: the branch back before the merge (changes in the working copy are kept).
        if (o.ok && !before.isEmpty())
            self->pushUndo(tr("Merge"), [before](GitRepository* repo, GitRepository::OutcomeDone d) {
                repo->run({QStringLiteral("reset"), QStringLiteral("--merge"), before}, d);
            });
    });
}

void RepositoryWindow::rebaseCurrentOnto(const QString& ref) {
    if (!repository_) return;
    const QString current = repository_->branch();
    auto* box = question(this, QStringLiteral("gitRebaseQuestion"), tr("Rebase"), tr("Rebase %1 onto %2?").arg(current, ref),
                         tr("Its commits are made again on top of %1. If %2 was pushed, others who have it will need to bring "
                            "it in again.")
                             .arg(ref, current),
                         tr("&Rebase"), false);
    onYes(box, [self = QPointer<RepositoryWindow>(this), ref] {
        if (self) self->act(tr("Rebase onto %1").arg(ref), {QStringLiteral("rebase"), ref});
    });
}

void RepositoryWindow::setUpstream(const QString& branch, const QString& remoteName) {
    act(tr("Follow %1").arg(remoteName), {QStringLiteral("branch"), QStringLiteral("--set-upstream-to=") + remoteName, branch});
}

void RepositoryWindow::publishBranch(const QString& branch) {
    const QString remote = remoteName();
    if (remote.isEmpty()) return;
    actRemote(tr("Publish %1").arg(branch), {QStringLiteral("push"), QStringLiteral("--progress"), QStringLiteral("--set-upstream"), remote, branch});
}

void RepositoryWindow::compareWithCurrent(const QString& ref) {
    if (!repository_) return;
    const QString current = repository_->branch().isEmpty() ? QStringLiteral("HEAD") : repository_->branch();
    // The commits in one and not the other, both ways (Tower's comparison).
    showHistory(QStringLiteral("%1...%2").arg(current, ref));
    history_->setTitle(tr("%1 compared with %2").arg(ref, current));
}

void RepositoryWindow::createTag(const QString& at) {
    if (!repository_) return;
    const QString shown = at.size() == 40 ? at.left(7) : at;
    auto* dialog = new GitInputDialog(tr("Create Tag"), tr("A tag at %1. With a message it is an annotated tag.").arg(shown), tr("&Create"),
                                      QStringLiteral("gitTagDialog"), this);
    QLineEdit* name = dialog->addField(tr("&Name:"), {}, QStringLiteral("name"));
    QLineEdit* message = dialog->addField(tr("&Message:"), {}, QStringLiteral("message"));
    QCheckBox* push = !repository_->remotes().isEmpty() ? dialog->addCheck(tr("&Push to %1").arg(remoteName()), false, QStringLiteral("push")) : nullptr;
    const QPointer<GitRepository> repo(repository_);
    dialog->setCheck([name, repo] {
        const QString n = name->text().trimmed();
        if (!gitflow::validName(n)) return tr("git does not take that name for a tag.");
        if (repo && hasRef(repo, gitparse::Ref::Kind::Tag, n)) return tr("That tag exists already.");
        return QString();
    });
    connect(dialog, &QDialog::accepted, this, [this, name, message, push, at] {
        if (!repository_) return;
        const QString n = name->text().trimmed();
        QStringList args{QStringLiteral("tag")};
        if (!message->text().trimmed().isEmpty()) args << QStringLiteral("-a") << QStringLiteral("-m") << message->text().trimmed();
        args << n << at;
        const bool pushIt = push && push->isChecked();
        const QPointer<RepositoryWindow> self(this);
        repository_->run(args, [self, n, pushIt](const GitRepository::Outcome& o) {
            if (!self) return;
            self->report(tr("Tag %1").arg(n), o);
            if (o.ok && pushIt) self->pushTag(n);
        });
    });
    dialog->open();
}

void RepositoryWindow::deleteTag(const QString& name) {
    if (!repository_) return;
    auto* dialog = new GitInputDialog(tr("Delete Tag"), tr("Delete the tag %1?").arg(name), tr("&Delete"), QStringLiteral("gitDeleteTag"), this);
    QCheckBox* remote = !repository_->remotes().isEmpty() ? dialog->addCheck(tr("Also delete it on %1").arg(remoteName()), false, QStringLiteral("remote")) : nullptr;
    connect(dialog, &QDialog::accepted, this, [this, name, remote] {
        if (!repository_) return;
        const bool remoteToo = remote && remote->isChecked();
        const QPointer<RepositoryWindow> self(this);
        repository_->run({QStringLiteral("tag"), QStringLiteral("-d"), name}, [self, name, remoteToo](const GitRepository::Outcome& o) {
            if (!self) return;
            self->report(tr("Delete tag %1").arg(name), o);
            if (o.ok && remoteToo)
                self->actRemote(tr("Delete tag %1").arg(name),
                                {QStringLiteral("push"), self->remoteName(), QStringLiteral("--delete"), QStringLiteral("refs/tags/") + name});
        });
    });
    dialog->open();
}

void RepositoryWindow::pushTag(const QString& name) {
    const QString remote = remoteName();
    if (remote.isEmpty()) return;
    actRemote(tr("Push tag %1").arg(name), {QStringLiteral("push"), QStringLiteral("--progress"), remote, QStringLiteral("refs/tags/") + name});
}

void RepositoryWindow::stashChanges() {
    if (!repository_) return;
    auto* dialog = new GitInputDialog(tr("Stash Changes"), tr("The changes in the working copy are put away, and the files go back to the last commit."),
                                      tr("&Stash"), QStringLiteral("gitStashDialog"), this);
    QLineEdit* message = dialog->addField(tr("&Message:"), {}, QStringLiteral("message"));
    QCheckBox* untracked = dialog->addCheck(tr("&Include new files"), true, QStringLiteral("untracked"));
    connect(dialog, &QDialog::accepted, this, [this, message, untracked] {
        QStringList args{QStringLiteral("stash"), QStringLiteral("push")};
        if (untracked->isChecked()) args << QStringLiteral("--include-untracked");
        if (!message->text().trimmed().isEmpty()) args << QStringLiteral("-m") << message->text().trimmed();
        act(tr("Stash"), args);
    });
    dialog->open();
}

void RepositoryWindow::applyStash(const QString& name, bool pop) {
    act(pop ? tr("Pop %1").arg(name) : tr("Apply %1").arg(name), {QStringLiteral("stash"), pop ? QStringLiteral("pop") : QStringLiteral("apply"), name});
}

void RepositoryWindow::dropStash(const QString& name) {
    auto* box = question(this, QStringLiteral("gitDropStash"), tr("Delete Stash"), tr("Delete %1?").arg(name),
                         tr("Its changes are lost (the commit stays in git for a while, but no branch leads to it)."), tr("&Delete"), true);
    onYes(box, [self = QPointer<RepositoryWindow>(this), name] {
        if (self) self->act(tr("Delete %1").arg(name), {QStringLiteral("stash"), QStringLiteral("drop"), name});
    });
}

void RepositoryWindow::cherryPick(const QString& oid) {
    act(tr("Cherry-pick %1").arg(oid.left(7)), {QStringLiteral("cherry-pick"), oid});
}

void RepositoryWindow::revertCommit(const QString& oid) {
    auto* box = question(this, QStringLiteral("gitRevertQuestion"), tr("Revert"), tr("Revert %1?").arg(oid.left(7)),
                         tr("A new commit undoes its changes; the commit itself stays in the history."), tr("&Revert"), false);
    onYes(box, [self = QPointer<RepositoryWindow>(this), oid] {
        if (self) self->act(tr("Revert %1").arg(oid.left(7)), {QStringLiteral("revert"), QStringLiteral("--no-edit"), oid});
    });
}

void RepositoryWindow::resetTo(const QString& oid) {
    if (!repository_) return;
    const QString current = repository_->branch().isEmpty() ? QStringLiteral("HEAD") : repository_->branch();
    auto* box = new QMessageBox(QMessageBox::Question, tr("Reset"), tr("Move %1 to %2?").arg(current, oid.left(7)), QMessageBox::NoButton, this);
    box->setObjectName(QStringLiteral("gitResetQuestion"));
    box->setInformativeText(tr("Soft: the commits after it are undone, their changes stay staged.\n"
                               "Mixed: the same, with their changes not staged.\n"
                               "Hard: their changes and those in the working copy are thrown away."));
    QPushButton* soft = box->addButton(tr("&Soft"), QMessageBox::AcceptRole);
    QPushButton* mixed = box->addButton(tr("&Mixed"), QMessageBox::AcceptRole);
    QPushButton* hard = box->addButton(tr("&Hard…"), QMessageBox::DestructiveRole);
    soft->setObjectName(QStringLiteral("soft"));
    mixed->setObjectName(QStringLiteral("mixed"));
    hard->setObjectName(QStringLiteral("hard"));
    box->addButton(QMessageBox::Cancel);
    box->setDefaultButton(mixed);
    box->setAttribute(Qt::WA_DeleteOnClose);
    const QPointer<RepositoryWindow> self(this);
    connect(box, &QMessageBox::finished, this, [self, box, soft, mixed, hard, oid] {
        if (!self) return;
        QAbstractButton* clicked = box->clickedButton();
        if (clicked == soft) self->act(tr("Reset"), {QStringLiteral("reset"), QStringLiteral("--soft"), oid});
        else if (clicked == mixed) self->act(tr("Reset"), {QStringLiteral("reset"), QStringLiteral("--mixed"), oid});
        else if (clicked == hard) {
            // Hard throws away work that is nowhere else: asked again.
            auto* sure = question(self, QStringLiteral("gitResetHard"), tr("Reset"), tr("Throw away every change after %1?").arg(oid.left(7)),
                                  tr("The changes in the working copy are lost and cannot be got back."), tr("&Reset Hard"), true);
            onYes(sure, [self, oid] {
                if (self) self->act(tr("Reset"), {QStringLiteral("reset"), QStringLiteral("--hard"), oid});
            });
        }
    });
    box->open();
}

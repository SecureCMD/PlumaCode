// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/git/RepositoriesPanel.h"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "git/GitRepository.h"
#include "git/RepositorySet.h"

namespace {

// How many fetch or pull at once.
constexpr int kAtOnce = 4;
constexpr int kRepositoryRole = Qt::UserRole + 1;

}  // namespace

RepositoriesPanel::RepositoriesPanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("repositoriesPanel"));
    setAttribute(Qt::WA_StyledBackground);  // a theme's "ui" colours (ui/Chrome.h)
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);
    auto* buttons = new QHBoxLayout;
    buttons->setContentsMargins(6, 6, 6, 0);
    fetch_ = new QPushButton(tr("&Fetch All"), this);
    fetch_->setToolTip(tr("Fetch every repository's remotes (Pull and Push then say how far each one is)"));
    pull_ = new QPushButton(tr("P&ull All"), this);
    pull_->setToolTip(tr("Bring the remote branch's commits into each repository's current branch"));
    buttons->addWidget(fetch_);
    buttons->addWidget(pull_);
    buttons->addStretch();
    layout->addLayout(buttons);

    list_ = new QTreeWidget(this);
    list_->setObjectName(QStringLiteral("repositoryList"));
    list_->setAccessibleName(tr("Repositories"));
    list_->setHeaderLabels({tr("Repository"), tr("Branch"), tr("State")});
    list_->setRootIsDecorated(false);
    list_->setUniformRowHeights(true);
    list_->setFrameShape(QFrame::NoFrame);
    list_->setSelectionMode(QAbstractItemView::SingleSelection);
    list_->header()->setStretchLastSection(true);
    list_->setContextMenuPolicy(Qt::CustomContextMenu);
    list_->installEventFilter(this);
    layout->addWidget(list_, 1);

    summary_ = new QLabel(this);
    summary_->setWordWrap(true);
    summary_->setContentsMargins(6, 0, 6, 6);
    summary_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(summary_);

    connect(fetch_, &QPushButton::clicked, this, &RepositoriesPanel::fetchAll);
    connect(pull_, &QPushButton::clicked, this, &RepositoriesPanel::pullAll);
    connect(list_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item) {
        if (auto* r = item->data(Name, kRepositoryRole).value<GitRepository*>()) emit openRequested(r);
    });
    connect(list_, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        QTreeWidgetItem* item = list_->itemAt(pos);
        const QPointer<GitRepository> r = item ? item->data(Name, kRepositoryRole).value<GitRepository*>() : nullptr;
        if (!r) return;
        QMenu menu(list_);
        menu.addAction(tr("Open in &Git"), this, [this, r] { if (r) emit openRequested(r); });
        menu.addAction(tr("Show in &Explorer"), this, [this, r] {
            if (r && repositories_) emit revealRequested(repositories_->pathOf(r));
        });
        menu.addSeparator();
        menu.addAction(tr("&Fetch"), this, [this, r] { if (r) fetch(r); });
        menu.addAction(tr("&Pull"), this, [this, r] { if (r) pull(r); });
        menu.exec(list_->viewport()->mapToGlobal(pos));
    });
}

void RepositoriesPanel::setRepositories(RepositorySet* repositories) {
    if (repositories_) disconnect(repositories_, nullptr, this, nullptr);
    repositories_ = repositories;
    if (repositories) {
        connect(repositories, &RepositorySet::changed, this, &RepositoriesPanel::fill);
        connect(repositories, &RepositorySet::repositoryChanged, this, [this](GitRepository* r) {
            if (QTreeWidgetItem* item = itemOf(r)) update(item, r);
        });
    }
    fill();
}

void RepositoriesPanel::fill() {
    const GitRepository* current = repositoryAt(list_->currentIndex().row());
    list_->clear();
    if (!repositories_) return;
    for (const RepositorySet::Entry& e : repositories_->entries()) {
        if (!e.repository) continue;
        auto* item = new QTreeWidgetItem(list_);
        const QString folder = repositories_->folder();
        const QString name = e.path == folder ? e.repository->name() : e.path.mid(folder.size() + 1);
        item->setText(Name, name);
        item->setData(Name, kRepositoryRole, QVariant::fromValue<GitRepository*>(e.repository));
        update(item, e.repository);
        if (e.repository == current) list_->setCurrentItem(item);
    }
    for (int c = Name; c < State; ++c) list_->resizeColumnToContents(c);
    if (list_->topLevelItemCount() == 0)
        summary_->setText(repositories_->searching() ? tr("Looking for repositories…") : tr("No repositories in this folder."));
    else if (summary_->text() == tr("Looking for repositories…") || summary_->text() == tr("No repositories in this folder."))
        summary_->clear();
    fetch_->setEnabled(list_->topLevelItemCount() > 0 && !busy());
    pull_->setEnabled(list_->topLevelItemCount() > 0 && !busy());
}

void RepositoriesPanel::update(QTreeWidgetItem* item, GitRepository* r) {
    const plumacode::gitparse::Status& status = r->status();
    item->setText(Branch, !r->loaded() ? QString() : status.branch.isEmpty() ? status.oid.left(7) : status.branch);
    QStringList state;
    QStringList tip{r->root()};
    if (r->loaded()) {
        if (!status.files.isEmpty()) {
            state << QStringLiteral("● %1").arg(status.files.size());
            tip << (status.files.size() == 1 ? tr("1 file changed") : tr("%1 files changed").arg(status.files.size()));
        }
        if (status.ahead > 0) state << QStringLiteral("↑%1").arg(status.ahead);
        if (status.behind > 0) state << QStringLiteral("↓%1").arg(status.behind);
        if (status.ahead > 0 || status.behind > 0)
            tip << tr("%1 to push, %2 to pull (from %3)").arg(status.ahead).arg(status.behind).arg(status.upstream);
        else if (!status.upstream.isEmpty())
            tip << tr("Even with %1").arg(status.upstream);
        else if (!status.branch.isEmpty())
            tip << tr("Follows no remote branch");
    }
    QString text = state.join(QStringLiteral("  "));
    QFont font = item->font(State);
    font.setItalic(false);
    if (const QString note = notes_.value(r); !note.isEmpty()) {
        // While it runs, or what went wrong.
        text = failed_.value(r) ? QStringLiteral("⚠ ") + note : note;
        font.setItalic(!failed_.value(r));
        tip << note;
    }
    item->setText(State, text);
    item->setFont(State, font);
    for (int c = Name; c <= State; ++c) item->setToolTip(c, tip.join(u'\n'));
}

QTreeWidgetItem* RepositoriesPanel::itemOf(const GitRepository* repository) const {
    for (int i = 0; i < list_->topLevelItemCount(); ++i)
        if (list_->topLevelItem(i)->data(Name, kRepositoryRole).value<GitRepository*>() == repository) return list_->topLevelItem(i);
    return nullptr;
}

GitRepository* RepositoriesPanel::repositoryAt(int row) const {
    QTreeWidgetItem* item = row >= 0 ? list_->topLevelItem(row) : nullptr;
    return item ? item->data(Name, kRepositoryRole).value<GitRepository*>() : nullptr;
}

void RepositoriesPanel::refresh() {
    if (!repositories_) return;
    for (GitRepository* r : repositories_->repositories()) r->refresh();
}

void RepositoriesPanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    refresh();
}

bool RepositoriesPanel::eventFilter(QObject* watched, QEvent* event) {
    // Enter opens the one chosen, as a double click.
    if (watched == list_ && event->type() == QEvent::KeyPress) {
        const auto* key = static_cast<QKeyEvent*>(event);
        if ((key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) && list_->currentItem()) {
            emit list_->itemActivated(list_->currentItem(), Name);
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void RepositoriesPanel::fetchAll() {
    if (!repositories_ || busy()) return;
    batchAction_ = Action::Fetch;
    batchDone_ = 0;
    batchSize_ = 0;
    batchFailed_.clear();
    for (GitRepository* r : repositories_->repositories())
        if (!r->remotes().isEmpty()) enqueue(r, Action::Fetch);
    if (batchSize_ == 0) summary_->setText(tr("None of them has a remote."));
}

void RepositoriesPanel::pullAll() {
    if (!repositories_ || busy()) return;
    batchAction_ = Action::Pull;
    batchDone_ = 0;
    batchSize_ = 0;
    batchFailed_.clear();
    // Those that follow no remote branch (or are on none) have nothing to pull.
    for (GitRepository* r : repositories_->repositories())
        if (!r->status().branch.isEmpty() && !r->status().upstream.isEmpty()) enqueue(r, Action::Pull);
    if (batchSize_ == 0) summary_->setText(tr("None of them follows a remote branch."));
}

void RepositoriesPanel::fetch(GitRepository* repository) {
    if (busy()) return;
    batchAction_ = Action::Fetch;
    batchDone_ = 0;
    batchSize_ = 0;
    batchFailed_.clear();
    enqueue(repository, Action::Fetch);
}

void RepositoriesPanel::pull(GitRepository* repository) {
    if (busy()) return;
    batchAction_ = Action::Pull;
    batchDone_ = 0;
    batchSize_ = 0;
    batchFailed_.clear();
    enqueue(repository, Action::Pull);
}

void RepositoriesPanel::enqueue(GitRepository* repository, Action action) {
    queue_.append({repository, action});
    ++batchSize_;
    notes_.insert(repository, action == Action::Fetch ? tr("Waiting to fetch…") : tr("Waiting to pull…"));
    failed_.remove(repository);
    if (QTreeWidgetItem* item = itemOf(repository)) update(item, repository);
    fetch_->setEnabled(false);
    pull_->setEnabled(false);
    runNext();
}

void RepositoriesPanel::runNext() {
    while (running_ < kAtOnce && !queue_.isEmpty()) {
        const Job job = queue_.takeFirst();
        GitRepository* r = job.repository;
        if (!r) {
            ++batchDone_;
            continue;
        }
        ++running_;
        notes_.insert(r, job.action == Action::Fetch ? tr("Fetching…") : tr("Pulling…"));
        if (QTreeWidgetItem* item = itemOf(r)) update(item, r);
        const QPointer<GitRepository> guard(r);
        const QPointer<RepositoriesPanel> self(this);
        auto done = [self, guard, action = job.action](const GitRepository::Outcome& o) {
            if (!self) return;
            QString message = o.message;
            if (o.blockedByChanges) message = tr("Changes in the way: open it to pull");
            else if (o.conflicts) message = tr("Stopped with conflicts: open it to resolve them");
            else if (o.cancelled) message = tr("Cancelled");
            self->finished(guard, action, o.ok, message.trimmed().section(u'\n', 0, 0));
        };
        if (job.action == Action::Fetch) r->fetch(false, done);
        else r->pull(rebase_, false, done);
    }
    if (running_ == 0 && queue_.isEmpty()) {
        fetch_->setEnabled(list_->topLevelItemCount() > 0);
        pull_->setEnabled(list_->topLevelItemCount() > 0);
    }
}

void RepositoriesPanel::finished(GitRepository* repository, Action action, bool ok, const QString& message) {
    --running_;
    ++batchDone_;
    if (repository) {
        if (ok) {
            notes_.remove(repository);
            failed_.remove(repository);
        } else {
            notes_.insert(repository, message.isEmpty() ? tr("Failed") : message);
            failed_.insert(repository, true);
            const QString name = itemOf(repository) ? itemOf(repository)->text(Name) : repository->name();
            batchFailed_ << name;
        }
        repository->refresh();
        if (QTreeWidgetItem* item = itemOf(repository)) update(item, repository);
    }
    Q_UNUSED(action)
    if (batchDone_ < batchSize_) {
        summary_->setText(batchAction_ == Action::Fetch ? tr("Fetching… %1 of %2").arg(batchDone_).arg(batchSize_)
                                                        : tr("Pulling… %1 of %2").arg(batchDone_).arg(batchSize_));
    } else {
        const int good = batchSize_ - int(batchFailed_.size());
        QString text = batchAction_ == Action::Fetch
                           ? (good == 1 ? tr("1 repository fetched.") : tr("%1 repositories fetched.").arg(good))
                           : (good == 1 ? tr("1 repository pulled.") : tr("%1 repositories pulled.").arg(good));
        if (!batchFailed_.isEmpty())
            text += u' ' + (batchFailed_.size() == 1 ? tr("This one could not be: %1.").arg(batchFailed_.first())
                                                     : tr("These could not be: %1.").arg(batchFailed_.join(QStringLiteral(", "))));
        summary_->setText(text);
        batchSize_ = 0;
    }
    runNext();
}

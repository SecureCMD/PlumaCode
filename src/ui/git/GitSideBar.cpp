// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/git/GitSideBar.h"

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QClipboard>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QScrollBar>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

#include "git/GitRepository.h"

using namespace plumacode;

GitSideBar::GitSideBar(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    tree_ = new QTreeWidget(this);
    tree_->setObjectName(QStringLiteral("gitSideBar"));
    tree_->setColumnCount(2);
    tree_->setHeaderHidden(true);
    tree_->header()->setStretchLastSection(false);
    tree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    tree_->setIndentation(12);
    tree_->setUniformRowHeights(true);
    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    tree_->setAccessibleName(tr("Branches"));
    layout->addWidget(tree_, 1);
    filter_ = new QLineEdit(this);
    filter_->setPlaceholderText(tr("Filter"));
    filter_->setClearButtonEnabled(true);
    filter_->setAccessibleName(tr("Filter the branches"));
    layout->addWidget(filter_);

    connect(filter_, &QLineEdit::textChanged, this, &GitSideBar::applyFilter);
    connect(tree_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item) { activate(item); });
    connect(tree_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item) {
        if (!item) return;
        switch (Kind(item->data(0, kKindRole).toInt())) {
        case Kind::WorkingCopy: emit workingCopyChosen(); break;
        case Kind::History: emit historyChosen({}); break;
        case Kind::Local:
        case Kind::Remote:
        case Kind::Tag: emit historyChosen(item->data(0, kNameRole).toString()); break;
        case Kind::Stash: emit stashChosen(item->data(0, kNameRole).toString()); break;
        case Kind::Reflog: emit reflogChosen(); break;
        case Kind::PullRequests: emit pullRequestsChosen(); break;
        case Kind::Actions: emit actionsChosen(); break;
        default: break;
        }
    });
    connect(tree_, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        QTreeWidgetItem* item = tree_->itemAt(pos);
        if (!item) return;
        QMenu menu(this);
        fillMenu(&menu, item);
        if (!menu.isEmpty()) menu.exec(tree_->viewport()->mapToGlobal(pos));
    });
}

void GitSideBar::fillMenu(QMenu* menu, QTreeWidgetItem* item) {
    const Kind kind = Kind(item->data(0, kKindRole).toInt());
    const QString name = item->data(0, kNameRole).toString();
    if (kind == Kind::Submodule || kind == Kind::Worktree) {
        menu->addAction(tr("&Open"), this, [this, item] { activate(item); });
        if (menuHook) menuHook(menu, kind, name);
        return;
    }
    if (kind != Kind::Local && kind != Kind::Remote && kind != Kind::Tag && kind != Kind::Stash && kind != Kind::WorkingCopy) return;
    if (kind == Kind::Local || kind == Kind::Remote) menu->addAction(tr("&Check Out"), this, [this, item] { activate(item); });
    if (menuHook) menuHook(menu, kind, name);
    if (kind != Kind::WorkingCopy) {
        menu->addSeparator();
        menu->addAction(tr("Copy &Name"), this, [name] { QApplication::clipboard()->setText(name); });
    }
}

void GitSideBar::setPullRequests(bool shown, int open) {
    pullRequests_ = shown;
    openPulls_ = open;
    if (QTreeWidgetItem* item = itemFor(Kind::PullRequests, {})) item->setText(1, open > 0 ? QString::number(open) : QString());
}

void GitSideBar::setActions(bool shown, int active) {
    actions_ = shown;
    activeRuns_ = active;
    if (QTreeWidgetItem* item = itemFor(Kind::Actions, {})) item->setText(1, active > 0 ? QString::number(active) : QString());
}

void GitSideBar::activate(QTreeWidgetItem* item) {
    if (!item) return;
    const QString name = item->data(0, kNameRole).toString();
    switch (Kind(item->data(0, kKindRole).toInt())) {
    case Kind::Local: emit checkoutRequested(name); break;
    case Kind::Remote: emit checkoutRemoteRequested(name); break;
    case Kind::WorkingCopy: emit workingCopyChosen(); break;
    case Kind::History: emit historyChosen({}); break;
    case Kind::Reflog: emit reflogChosen(); break;
    case Kind::PullRequests: emit pullRequestsChosen(); break;
    case Kind::Actions: emit actionsChosen(); break;
    case Kind::Submodule: emit submoduleOpenRequested(name); break;
    case Kind::Worktree: emit worktreeOpenRequested(name); break;
    default: item->setExpanded(!item->isExpanded()); break;
    }
}

QString GitSideBar::keyOf(const QTreeWidgetItem* item) const {
    QStringList parts;
    for (; item; item = item->parent()) parts.prepend(QString::number(item->data(0, kKindRole).toInt()) + u':' + item->data(0, kNameRole).toString());
    return parts.join(u'|');
}

QTreeWidgetItem* GitSideBar::itemFor(Kind kind, const QString& name) const {
    for (QTreeWidgetItemIterator it(tree_); *it; ++it)
        if (Kind((*it)->data(0, kKindRole).toInt()) == kind && (*it)->data(0, kNameRole).toString() == name) return *it;
    return nullptr;
}

void GitSideBar::update(const GitRepository& repository) {
    // What was open and chosen, to keep it.
    QSet<QString> expanded;
    QSet<QString> collapsed;
    for (QTreeWidgetItemIterator it(tree_); *it; ++it) {
        if ((*it)->childCount() == 0) continue;
        ((*it)->isExpanded() ? expanded : collapsed).insert(keyOf(*it));
    }
    const QString current = tree_->currentItem() ? keyOf(tree_->currentItem()) : QString();
    const int scroll = tree_->verticalScrollBar() ? tree_->verticalScrollBar()->value() : 0;

    const QSignalBlocker block(tree_);
    tree_->clear();
    QFont bold = tree_->font();
    bold.setBold(true);
    auto section = [&](const QString& title, const QString& id) {
        auto* item = new QTreeWidgetItem(tree_, {title.toUpper()});
        item->setData(0, kKindRole, int(Kind::Section));
        item->setData(0, kNameRole, id);
        item->setFlags(Qt::ItemIsEnabled);
        QFont f = tree_->font();
        f.setBold(true);
        if (f.pointSizeF() > 0) f.setPointSizeF(f.pointSizeF() * 0.85);
        else if (f.pixelSize() > 0) f.setPixelSize(std::max(8, int(f.pixelSize() * 0.85)));
        item->setFont(0, f);
        return item;
    };
    auto leaf = [&](QTreeWidgetItem* parent, Kind kind, const QString& text, const QString& name, const QString& badge = {}) {
        auto* item = new QTreeWidgetItem(parent, {text, badge});
        item->setData(0, kKindRole, int(kind));
        item->setData(0, kNameRole, name);
        item->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
        return item;
    };
    // "feature/tabs/more" under folders "feature" and "tabs".
    auto inFolders = [&](QTreeWidgetItem* root, const QString& path, const QString& prefix) {
        QTreeWidgetItem* parent = root;
        const QStringList parts = path.split(u'/');
        QString folder = prefix;
        for (qsizetype i = 0; i + 1 < parts.size(); ++i) {
            folder += parts[i] + u'/';
            QTreeWidgetItem* found = nullptr;
            for (int c = 0; c < parent->childCount(); ++c)
                if (Kind(parent->child(c)->data(0, kKindRole).toInt()) == Kind::Folder && parent->child(c)->text(0) == parts[i])
                    found = parent->child(c);
            if (!found) found = leaf(parent, Kind::Folder, parts[i], folder);
            parent = found;
        }
        return std::pair{parent, parts.last()};
    };

    const gitparse::Status& status = repository.status();
    QTreeWidgetItem* workspace = section(tr("Workspace"), QStringLiteral("workspace"));
    QTreeWidgetItem* workingCopy = leaf(workspace, Kind::WorkingCopy, tr("Working Copy"), {},
                                        status.files.isEmpty() ? QString() : QString::number(status.files.size()));
    workingCopy->setToolTip(0, tr("The changes not yet in a commit"));
    leaf(workspace, Kind::History, tr("History"), {})->setToolTip(0, tr("The commits of the current branch"));
    leaf(workspace, Kind::Reflog, tr("Reflog"), {})->setToolTip(0, tr("Where HEAD has been: commits, checkouts, resets… (to find lost work)"));
    if (pullRequests_)
        leaf(workspace, Kind::PullRequests, tr("Pull Requests"), {}, openPulls_ > 0 ? QString::number(openPulls_) : QString())
            ->setToolTip(0, tr("The repository's pull requests on GitHub"));
    if (actions_)
        leaf(workspace, Kind::Actions, tr("Actions"), {}, activeRuns_ > 0 ? QString::number(activeRuns_) : QString())
            ->setToolTip(0, tr("The repository's GitHub Actions: its workflow runs, their jobs and steps"));
    if (!repository.stashes().isEmpty()) {
        QTreeWidgetItem* stashes = leaf(workspace, Kind::Stashes, tr("Stashes"), {}, QString::number(repository.stashes().size()));
        for (const gitparse::Stash& s : repository.stashes()) {
            QTreeWidgetItem* item = leaf(stashes, Kind::Stash, s.message, QStringLiteral("stash@{%1}").arg(s.index));
            item->setToolTip(0, s.message);
        }
    }

    QTreeWidgetItem* branches = section(tr("Branches"), QStringLiteral("branches"));
    QTreeWidgetItem* remotes = nullptr;
    QTreeWidgetItem* tags = nullptr;
    QList<gitparse::Ref> tagList;
    for (const gitparse::Ref& ref : repository.refs()) {
        if (ref.kind == gitparse::Ref::Kind::Local) {
            auto [parent, last] = inFolders(branches, ref.name, QStringLiteral("heads/"));
            QStringList badge;
            if (ref.ahead > 0) badge << QStringLiteral("↑%1").arg(ref.ahead);
            if (ref.behind > 0) badge << QStringLiteral("↓%1").arg(ref.behind);
            QTreeWidgetItem* item = leaf(parent, Kind::Local, (ref.head ? QStringLiteral("✓ ") : QString()) + last, ref.name, badge.join(u' '));
            if (ref.head) item->setFont(0, bold);
            QString tip = ref.name;
            if (!ref.upstream.isEmpty())
                tip += u'\n' + (ref.upstreamGone ? tr("Followed %1, which is gone").arg(ref.upstream) : tr("Follows %1").arg(ref.upstream));
            if (!ref.subject.isEmpty()) tip += u'\n' + ref.subject;
            item->setToolTip(0, tip);
        } else if (ref.kind == gitparse::Ref::Kind::Remote) {
            if (!remotes) remotes = section(tr("Remotes"), QStringLiteral("remotes"));
            QTreeWidgetItem* remote = nullptr;
            for (int c = 0; c < remotes->childCount(); ++c)
                if (remotes->child(c)->data(0, kNameRole).toString() == ref.remote) remote = remotes->child(c);
            if (!remote) remote = leaf(remotes, Kind::RemoteName, ref.remote, ref.remote);
            auto [parent, last] = inFolders(remote, ref.name.sliced(ref.remote.size() + 1), QStringLiteral("remotes/%1/").arg(ref.remote));
            QTreeWidgetItem* item = leaf(parent, Kind::Remote, last, ref.name);
            item->setToolTip(0, ref.subject.isEmpty() ? ref.name : ref.name + u'\n' + ref.subject);
        } else {
            tagList.append(ref);
        }
    }
    // GT-43: submodules, and the other worktrees of the repository.
    if (!repository.submodules().isEmpty()) {
        QTreeWidgetItem* subs = section(tr("Submodules"), QStringLiteral("submodules"));
        for (const gitparse::Submodule& m : repository.submodules()) {
            QString badge;
            if (m.state == '+') badge = tr("moved");
            else if (m.state == '-') badge = tr("not here");
            else if (m.state == 'U') badge = tr("conflict");
            QTreeWidgetItem* item = leaf(subs, Kind::Submodule, m.path, m.path, badge);
            item->setToolTip(0, tr("%1 at %2 %3\nDouble-click to open it").arg(m.path, m.oid.left(7), m.describe));
        }
    }
    if (repository.worktrees().size() > 1) {
        QTreeWidgetItem* trees = section(tr("Worktrees"), QStringLiteral("worktrees"));
        for (const gitparse::Worktree& w : repository.worktrees()) {
            if (repository.fullPath(QDir::cleanPath(w.path)) == repository.root() || QDir::cleanPath(w.path) == QDir::cleanPath(repository.root()) || w.bare) continue;
            QTreeWidgetItem* item = leaf(trees, Kind::Worktree, QFileInfo(w.path).fileName(), w.path,
                                         w.branch.isEmpty() ? w.oid.left(7) : w.branch);
            item->setToolTip(0, tr("%1\nDouble-click to open it").arg(w.path));
        }
    }
    if (!tagList.isEmpty()) {
        tags = section(tr("Tags"), QStringLiteral("tags"));
        // The newest first, as Tower.
        std::stable_sort(tagList.begin(), tagList.end(), [](const gitparse::Ref& a, const gitparse::Ref& b) { return a.date > b.date; });
        for (const gitparse::Ref& t : tagList) leaf(tags, Kind::Tag, t.name, t.name)->setToolTip(0, t.subject);
    }

    // Open by default: the sections, the folder of the current branch. Then as they were.
    for (QTreeWidgetItemIterator it(tree_); *it; ++it) {
        QTreeWidgetItem* item = *it;
        if (item->childCount() == 0) continue;
        const QString key = keyOf(item);
        const Kind kind = Kind(item->data(0, kKindRole).toInt());
        bool open = kind == Kind::Section && item->data(0, kNameRole).toString() != u"tags";
        if (kind == Kind::Folder && !repository.branch().isEmpty() && item->data(0, kNameRole).toString().startsWith(u"heads/"))
            open = (QStringLiteral("heads/") + repository.branch()).startsWith(item->data(0, kNameRole).toString());
        if (expanded.contains(key)) open = true;
        if (collapsed.contains(key)) open = false;
        item->setExpanded(open);
    }
    QTreeWidgetItem* chosen = nullptr;
    for (QTreeWidgetItemIterator it(tree_); *it && !current.isEmpty(); ++it)
        if (keyOf(*it) == current) chosen = *it;
    tree_->setCurrentItem(chosen ? chosen : workingCopy);
    if (tree_->verticalScrollBar()) tree_->verticalScrollBar()->setValue(scroll);
    built_ = true;
    applyFilter();
}

void GitSideBar::applyFilter() {
    const QString text = filter_->text().trimmed();
    // Shown: what matches, and the folders and sections that hold it.
    std::function<bool(QTreeWidgetItem*)> show = [&](QTreeWidgetItem* item) {
        bool any = false;
        for (int i = 0; i < item->childCount(); ++i) any = show(item->child(i)) || any;
        const Kind kind = Kind(item->data(0, kKindRole).toInt());
        const bool leafMatch = item->childCount() == 0 && (text.isEmpty() || item->data(0, kNameRole).toString().contains(text, Qt::CaseInsensitive)
                                                           || item->text(0).contains(text, Qt::CaseInsensitive));
        const bool visible = text.isEmpty() || any || (leafMatch && kind != Kind::Section);
        item->setHidden(!visible);
        if (!text.isEmpty() && any) item->setExpanded(true);
        return visible;
    };
    for (int i = 0; i < tree_->topLevelItemCount(); ++i) show(tree_->topLevelItem(i));
}

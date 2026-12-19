// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/git/RepositoryWindow.h"

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QDir>
#include <QDockWidget>
#include <QEvent>
#include <QFile>
#include <QFrame>
#include <QFileInfo>
#include <QFontDatabase>
#include <QHash>
#include <QHBoxLayout>
#include <QImageReader>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QSaveFile>
#include <QShortcut>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

#include "editor/EditorView.h"
#include "git/GitRepository.h"
#include "git/GitRunner.h"
#include "ui/Chrome.h"
#include "ui/QuickPanel.h"
#include "ui/git/BlameView.h"
#include "ui/git/ChangesView.h"
#include "ui/git/CommitComposer.h"
#include "ui/git/CommitView.h"
#include "ui/git/DiffView.h"
#include "ui/git/GitFlowDialogs.h"
#include "ui/git/GitSideBar.h"
#include "ui/git/HistoryView.h"
#include "ui/git/PullRequestsView.h"
#include "ui/SystemNotice.h"
#include "ui/git/ActionsView.h"

using namespace plumacode;

namespace {

QHash<const GitRepository*, QPointer<RepositoryWindow>>& windows() {
    static QHash<const GitRepository*, QPointer<RepositoryWindow>> open;
    return open;
}

bool confirmDiscard = true;

bool isImage(const QString& path) {
    static const QStringList kinds{QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("jpeg"), QStringLiteral("gif"),
                                   QStringLiteral("bmp"), QStringLiteral("webp"), QStringLiteral("ico")};
    return kinds.contains(QFileInfo(path).suffix().toLower());
}

}  // namespace

RepositoryWindow::RepositoryWindow(GitRepository* repository, QWidget* parent) : QMainWindow(parent), repository_(repository) {
    setAttribute(Qt::WA_DeleteOnClose);
    setObjectName(QStringLiteral("repositoryWindow"));
    windows().insert(repository, this);
    if (repository) repository->hold(this);  // QA-02: while the window is open

    QToolBar* tools = addToolBar(tr("Repository"));
    tools->setObjectName(QStringLiteral("gitToolBar"));
    tools->setMovable(false);
    tools->setToolButtonStyle(Qt::ToolButtonTextOnly);
    // GT-14: what Tower has first.
    fetch_ = tools->addAction(tr("&Fetch"), this, &RepositoryWindow::fetch);
    fetch_->setToolTip(tr("Get what is new on the remotes, without changing your branches"));
    fetch_->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F));
    pull_ = tools->addAction(tr("&Pull"), this, &RepositoryWindow::pull);
    pull_->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_P));
    push_ = tools->addAction(tr("P&ush"), this, &RepositoryWindow::push);
    push_->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_U));
    tools->addSeparator();
    // GT-23: one button, its menu as the branch checked out asks (finish the feature it is on…).
    flowButton_ = new QToolButton(tools);
    flowButton_->setObjectName(QStringLiteral("gitFlowButton"));
    flowButton_->setText(tr("Git-&flow"));
    flowButton_->setToolTip(tr("Start and finish features, releases and hotfixes"));
    flowButton_->setPopupMode(QToolButton::InstantPopup);
    flowMenu_ = new QMenu(flowButton_);
    flowButton_->setMenu(flowMenu_);
    connect(flowMenu_, &QMenu::aboutToShow, this, &RepositoryWindow::fillFlowMenu);
    tools->addWidget(flowButton_);
    QAction* stash = tools->addAction(tr("S&tash…"), this, &RepositoryWindow::stashChanges);
    stash->setToolTip(tr("Put the changes in the working copy away in a stash"));
    tools->addSeparator();
    QAction* refresh = tools->addAction(tr("&Refresh"), this, [this] {
        if (repository_) repository_->refreshNow();
    });
    refresh->setShortcuts({QKeySequence::Refresh, QKeySequence(Qt::CTRL | Qt::Key_R)});
    refresh->setToolTip(tr("Read the repository again"));
    // GT-41.
    undoAction_ = tools->addAction(tr("&Undo"), this, &RepositoryWindow::undo);
    undoAction_->setObjectName(QStringLiteral("gitUndo"));
    undoAction_->setShortcut(QKeySequence::Undo);
    undoAction_->setEnabled(false);
    QAction* switchBranch = tools->addAction(tr("&Switch Branch…"), this, [this] { pickBranch(this, picker_, repository_); });
    switchBranch->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_B));
    switchBranch->setToolTip(tr("Check out another branch"));
    // GT-15: the activity, in a panel at the bottom.
    activity_ = new QDockWidget(tr("Activity"), this);
    activity_->setObjectName(QStringLiteral("gitActivity"));
    activity_->setFeatures(QDockWidget::DockWidgetClosable);
    activityText_ = new QPlainTextEdit(activity_);
    activityText_->setReadOnly(true);
    activityText_->setLineWrapMode(QPlainTextEdit::NoWrap);
    activityText_->setMaximumBlockCount(5000);
    activityText_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    activityText_->setAccessibleName(tr("git activity"));
    activity_->setWidget(activityText_);
    addDockWidget(Qt::BottomDockWidgetArea, activity_);
    activity_->hide();
    QAction* activity = activity_->toggleViewAction();
    activity->setText(tr("&Activity"));
    activity->setToolTip(tr("What git was asked to do, and what it answered"));
    tools->addAction(activity);
    QAction* openFolder = tools->addAction(tr("Open in &Editor"), this, [this] {
        if (repository_) emit openRequested(repository_->root(), 0);
    });
    openFolder->setToolTip(tr("Open the repository's folder in an editor window"));
    auto* spacer = new QWidget(tools);
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    tools->addWidget(spacer);
    branchLabel_ = new QLabel(tools);
    branchLabel_->setObjectName(QStringLiteral("gitBranch"));
    branchLabel_->setContentsMargins(8, 0, 8, 0);
    tools->addWidget(branchLabel_);

    splitter_ = new QSplitter(Qt::Horizontal, this);
    sideBar_ = new GitSideBar(splitter_);
    // GT-30: the working copy or the history in the middle; a file's changes or a commit at
    // the right.
    middleStack_ = new QStackedWidget(splitter_);
    middle_ = new QSplitter(Qt::Vertical, middleStack_);
    // GT-40: over the files, what is half done.
    auto* workingCopy = new QWidget(middle_);
    auto* workingLayout = new QVBoxLayout(workingCopy);
    workingLayout->setContentsMargins(0, 0, 0, 0);
    workingLayout->setSpacing(0);
    operationBar_ = new QFrame(workingCopy);
    operationBar_->setObjectName(QStringLiteral("gitOperationBar"));
    auto* barLayout = new QHBoxLayout(operationBar_);
    barLayout->setContentsMargins(8, 6, 6, 6);
    operationText_ = new QLabel(operationBar_);
    operationText_->setWordWrap(true);
    barLayout->addWidget(operationText_, 1);
    auto* continueButton = new QPushButton(tr("&Continue"), operationBar_);
    continueButton->setObjectName(QStringLiteral("gitContinue"));
    auto* abortButton = new QPushButton(tr("A&bort"), operationBar_);
    abortButton->setObjectName(QStringLiteral("gitAbort"));
    barLayout->addWidget(continueButton);
    barLayout->addWidget(abortButton);
    operationBar_->setAutoFillBackground(true);
    operationBar_->hide();
    connect(continueButton, &QPushButton::clicked, this, &RepositoryWindow::continueOperation);
    connect(abortButton, &QPushButton::clicked, this, &RepositoryWindow::abortOperation);
    workingLayout->addWidget(operationBar_);
    changes_ = new ChangesView(workingCopy);
    changes_->setRevealable(!repository->isRemote());
    workingLayout->addWidget(changes_, 1);
    composer_ = new CommitComposer(middle_);
    middle_->addWidget(workingCopy);
    middle_->addWidget(composer_);
    middle_->setStretchFactor(0, 1);
    middle_->setStretchFactor(1, 0);
    middle_->setChildrenCollapsible(false);
    middle_->setSizes({520, 170});
    history_ = new HistoryView(middleStack_);
    history_->setRepository(repository);
    middleStack_->addWidget(middle_);
    middleStack_->addWidget(history_);
    rightStack_ = new QStackedWidget(splitter_);
    diff_ = new DiffView(rightStack_);
    commitView_ = new CommitView(rightStack_);
    commitView_->setRepository(repository);
    rightStack_->addWidget(diff_);
    rightStack_->addWidget(commitView_);
    // GH-02, GH-03: the pull requests, when a remote is on GitHub.
    pullList_ = new PullRequestList(middleStack_);
    middleStack_->addWidget(pullList_);
    pullView_ = new PullRequestView(rightStack_);
    rightStack_->addWidget(pullView_);
    runList_ = new RunList(middleStack_);
    middleStack_->addWidget(runList_);
    runView_ = new RunView(rightStack_);
    rightStack_->addWidget(runView_);
    follower_ = new RunFollower(this);
    splitter_->addWidget(sideBar_);
    splitter_->addWidget(middleStack_);
    splitter_->addWidget(rightStack_);
    splitter_->setStretchFactor(0, 0);
    splitter_->setStretchFactor(1, 1);
    splitter_->setStretchFactor(2, 3);
    splitter_->setSizes({220, 320, 660});
    splitter_->setChildrenCollapsible(false);
    setCentralWidget(splitter_);
    statusBar();
    // GT-14: while a fetch, pull or push runs: what git says it is doing, and Cancel.
    progress_ = new QWidget(this);
    progress_->setObjectName(QStringLiteral("gitProgress"));
    auto* progressLayout = new QHBoxLayout(progress_);
    progressLayout->setContentsMargins(0, 0, 0, 0);
    progressText_ = new QLabel(progress_);
    progressText_->setMinimumWidth(260);
    progressLayout->addWidget(progressText_);
    auto* cancel = new QToolButton(progress_);
    cancel->setObjectName(QStringLiteral("gitCancel"));
    cancel->setText(tr("Cancel"));
    connect(cancel, &QToolButton::clicked, this, [this] {
        if (repository_) repository_->cancel();
    });
    progressLayout->addWidget(cancel);
    statusBar()->addPermanentWidget(progress_);
    progress_->hide();
    // DP-01: the runs of what was just merged or pushed, until they are done.
    actionsStatus_ = new QToolButton(this);
    actionsStatus_->setObjectName(QStringLiteral("actionsStatus"));
    actionsStatus_->setAutoRaise(true);
    actionsStatus_->setToolTip(tr("Show the runs in Actions"));
    statusBar()->addPermanentWidget(actionsStatus_);
    actionsStatus_->hide();
    actionsStatusHide_ = new QTimer(this);
    actionsStatusHide_->setSingleShot(true);
    connect(actionsStatusHide_, &QTimer::timeout, actionsStatus_, &QWidget::hide);
    autoFetch_ = new QTimer(this);
    connect(autoFetch_, &QTimer::timeout, this, [this] {
        // In the background: no questions, no boxes; what failed is in the activity.
        if (!repository_ || remoteBusy_ || repository_->runner()->writing() || repository_->remotes().isEmpty()) return;
        repository_->fetch(false, {});
    });
    resize(1200, 760);

    // GT-41: switching back is the undo; the branch it was on is known once it switched.
    auto switchUndo = [this](const QString& previous) {
        return [this, previous] {
            if (!previous.isEmpty())
                pushUndo(tr("Switch Branch"), [previous](GitRepository* repo, GitRepository::OutcomeDone done) { repo->switchBranch(previous, false, done); });
        };
    };
    connect(sideBar_, &GitSideBar::checkoutRequested, this, [this, switchUndo](const QString& b) {
        checkout(this, repository_, b, false, switchUndo(repository_ ? repository_->branch() : QString()));
    });
    connect(sideBar_, &GitSideBar::checkoutRemoteRequested, this, [this, switchUndo](const QString& b) {
        checkout(this, repository_, b, true, switchUndo(repository_ ? repository_->branch() : QString()));
    });
    connect(changes_, &ChangesView::fileChosen, this, &RepositoryWindow::showFile);
    connect(sideBar_, &GitSideBar::workingCopyChosen, this, &RepositoryWindow::showWorkingCopy);
    connect(sideBar_, &GitSideBar::historyChosen, this, &RepositoryWindow::showHistory);
    connect(sideBar_, &GitSideBar::stashChosen, this, [this](const QString& name) {
        showHistory(name);
        history_->setTitle(tr("Stash %1").arg(name));
    });
    sideBar_->menuHook = [this](QMenu* menu, GitSideBar::Kind kind, const QString& name) { fillRefMenu(menu, int(kind), name); };
    connect(sideBar_, &GitSideBar::reflogChosen, this, &RepositoryWindow::showReflog);
    connect(sideBar_, &GitSideBar::pullRequestsChosen, this, &RepositoryWindow::showPullRequests);
    connect(pullList_, &PullRequestList::pullChosen, pullView_, &PullRequestView::showPull);
    connect(pullList_, &PullRequestList::newPullRequested, this, [this] { newPullRequest(); });
    connect(pullList_, &PullRequestList::signInRequested, this, &RepositoryWindow::signInToGitHub);
    connect(pullList_, &PullRequestList::openCountChanged, this, [this](int count) { sideBar_->setPullRequests(github_ != nullptr, count); });
    connect(pullView_, &PullRequestView::changed, pullList_, [this] { pullList_->reload(); });
    connect(pullView_, &PullRequestView::message, this, [this](const QString& text) { statusBar()->showMessage(text, 8000); });
    connect(pullView_, &PullRequestView::failed, this, [this](const QString& what, const QString& error) { failed(what, error); });
    connect(pullView_, &PullRequestView::checkoutRequested, this, &RepositoryWindow::checkoutPullRequest);
    connect(pullView_, &PullRequestView::commitRequested, this, &RepositoryWindow::showCommit);
    connect(pullView_, &PullRequestView::merged, this, &RepositoryWindow::followRuns);
    connect(sideBar_, &GitSideBar::actionsChosen, this, &RepositoryWindow::showActions);
    connect(runList_, &RunList::runChosen, runView_, &RunView::showRun);
    connect(runList_, &RunList::signInRequested, this, &RepositoryWindow::signInToGitHub);
    connect(runList_, &RunList::activeCountChanged, this, [this](int count) { sideBar_->setActions(github_ != nullptr, count); });
    connect(runView_, &RunView::failed, this, [this](const QString& what, const QString& error) { statusBar()->showMessage(what + u' ' + error, 8000); });
    connect(runList_, &RunList::runWorkflowRequested, this, &RepositoryWindow::runWorkflow);
    // DP-04: run again: the status bar follows it as after a push.
    connect(runView_, &RunView::restarted, this, [this](const QString& sha, const QString& branch) {
        followRuns(sha, branch);
        runList_->reload();
    });
    connect(actionsStatus_, &QToolButton::clicked, this, [this] {
        showActions();
        runList_->reload();
        if (!follower_->runs().isEmpty()) runView_->showRun(follower_->runs().first().id);
    });
    // DP-03: done while the window is not in front: the system says so.
    connect(follower_, &RunFollower::finished, this, [this] {
        if (isActiveWindow() || follower_->summary().isEmpty()) return;
        notice::show(this, repository_ ? tr("%1 — GitHub Actions").arg(repository_->name()) : tr("GitHub Actions"), follower_->summary());
    });
    connect(follower_, &RunFollower::changed, this, [this] {
        const QString text = follower_->summary();
        actionsStatus_->setText(text);
        actionsStatus_->setVisible(!text.isEmpty());
        runList_->setFollowed(follower_->sha());
        // The list and the run shown follow too, when a run or deployment changed (not on every
        // question, which only moves the time on).
        const QString key = follower_->stateKey();
        if (showingActions() && key != followedKey_) {
            followedKey_ = key;
            runList_->reload();
            if (runView_->runId() != 0) runView_->reload();
        }
        // Done: it stays a minute, then goes.
        if (!follower_->following() && !text.isEmpty()) actionsStatusHide_->start(60 * 1000);
        else actionsStatusHide_->stop();
    });
    connect(sideBar_, &GitSideBar::submoduleOpenRequested, this, [this](const QString& path) {
        if (repository_) emit openRepositoryRequested(repository_->filePath(path));
    });
    connect(sideBar_, &GitSideBar::worktreeOpenRequested, this, [this](const QString& path) {
        if (repository_) emit openRepositoryRequested(repository_->fullPath(path));
    });
    connect(changes_, &ChangesView::fileHistoryRequested, this, &RepositoryWindow::showFileHistory);
    connect(changes_, &ChangesView::blameRequested, this, [this](const QString& path) { blame(path, 0); });
    history_->menuHook = [this](QMenu* menu, const QString& oid) { fillCommitMenu(menu, oid); };
    connect(history_, &HistoryView::commitChosen, commitView_, &CommitView::showCommit);
    connect(commitView_, &CommitView::commitLinkActivated, this, [this](const QString& oid) {
        if (!history_->choose(oid)) commitView_->showCommit(oid);
    });
    connect(commitView_, &CommitView::openRequested, this, [this](const QString& path, int line) {
        if (repository_ && !path.isEmpty()) emit openRequested(repository_->filePath(path), line);
    });
    connect(changes_, &ChangesView::nothingChosen, diff_, &DiffView::clear);
    connect(changes_, &ChangesView::openRequested, this, [this](const QString& path) {
        if (repository_) emit openRequested(repository_->filePath(path), 0);
    });
    connect(changes_, &ChangesView::revealRequested, this, [this](const QString& path) {
        if (repository_ && !repository_->isRemote()) reveal(repository_->filePath(path));
    });
    connect(diff_, &DiffView::openRequested, this, [this](const QString& path, int line) {
        if (repository_ && !path.isEmpty()) emit openRequested(repository_->filePath(path), line);
    });
    connect(diff_, &DiffView::optionsChanged, this, &RepositoryWindow::reloadDiff);
    connect(changes_, &ChangesView::stageRequested, this, &RepositoryWindow::stage);
    connect(changes_, &ChangesView::discardRequested, this, &RepositoryWindow::discard);
    connect(changes_, &ChangesView::resolveRequested, this, &RepositoryWindow::resolveFiles);
    connect(diff_, &DiffView::actionRequested, this,
            [this](DiffView::Action action, const gitparse::FileDiff& d, const QList<gitparse::PatchPart>& parts) {
                diffAction(int(action), d, parts);
            });
    connect(composer_, &CommitComposer::commitRequested, this, &RepositoryWindow::commit);
    connect(composer_, &CommitComposer::amendToggled, this, &RepositoryWindow::amendToggled);
    for (const GitRepository::Activity& a : repository->activity())
        addActivity(a.when, a.arguments, a.result.ok(), QString::fromUtf8(a.result.out + a.result.err));
    connect(repository, &GitRepository::activityAdded, this, [this](const GitRepository::Activity& a) {
        addActivity(a.when, a.arguments, a.result.ok(), a.result.started ? QString::fromUtf8(a.result.out + a.result.err) : a.result.message());
    });
    connect(repository, &GitRepository::changed, this, &RepositoryWindow::repositoryChanged);
    connect(repository->runner(), &GitRunner::writingChanged, this, [this](bool writing) {
        if (writing) statusBar()->showMessage(tr("Working…"));
        else if (statusBar()->currentMessage() == tr("Working…")) statusBar()->clearMessage();
    });
    // K-03: F6 goes from zone to zone (branches, files, the commit, changes).
    auto* next = new QShortcut(QKeySequence(Qt::Key_F6), this);
    connect(next, &QShortcut::activated, this, [this] { cycleFocus(1); });
    auto* previous = new QShortcut(QKeySequence(Qt::SHIFT | Qt::Key_F6), this);
    connect(previous, &QShortcut::activated, this, [this] { cycleFocus(-1); });

    if (repository->loaded()) repositoryChanged();
    changes_->list()->setFocus();
}

RepositoryWindow::~RepositoryWindow() {
    for (auto it = windows().begin(); it != windows().end();) {
        if (!it.value() || it.value() == this) it = windows().erase(it);
        else ++it;
    }
}

RepositoryWindow* RepositoryWindow::of(const GitRepository* repository) { return windows().value(repository); }

void RepositoryWindow::setAppearance(const Theme& theme, const QString& fontFamily, double fontSize) {
    const QString sheet = chrome::styleSheet(theme.ui);
    if (sheet != styleSheet()) setStyleSheet(sheet);
    diff_->setAppearance(theme, fontFamily, fontSize);
    changes_->setColours(theme);
    commitView_->setAppearance(theme, fontFamily, fontSize);
    history_->setColours(theme);
    pullView_->setAppearance(theme, fontFamily, fontSize);
}

bool RepositoryWindow::event(QEvent* event) {
    // Back from another program (a terminal, the editor): what changed there is shown.
    if (event->type() == QEvent::WindowActivate && repository_) repository_->refresh();
    return QMainWindow::event(event);
}

void RepositoryWindow::cycleFocus(int step) {
    const QList<QWidget*> zones = showingHistory()
        ? QList<QWidget*>{sideBar_->tree(), history_->list(), commitView_->files(), commitView_->diff()->editor()}
        : QList<QWidget*>{sideBar_->tree(), changes_->list(), static_cast<QWidget*>(composer_->subject()), diff_->editor()};
    qsizetype at = -1;
    for (qsizetype i = 0; i < zones.size(); ++i)
        if (zones[i]->isAncestorOf(QApplication::focusWidget()) || zones[i] == QApplication::focusWidget()) at = i;
    zones[(at + step + zones.size()) % zones.size()]->setFocus(Qt::TabFocusReason);
}

void RepositoryWindow::repositoryChanged() {
    if (!repository_) return;
    const gitparse::Status& status = repository_->status();
    const QString branch = status.branch.isEmpty() ? tr("detached at %1").arg(status.oid.left(7)) : status.branch;
    setWindowTitle(tr("%1 — %2").arg(repository_->name(), branch));
    QString label = QStringLiteral("⎇ ") + branch;
    if (status.ahead > 0) label += QStringLiteral("  ↑%1").arg(status.ahead);
    if (status.behind > 0) label += QStringLiteral("  ↓%1").arg(status.behind);
    branchLabel_->setText(label);
    branchLabel_->setToolTip(status.upstream.isEmpty() ? tr("The branch follows no remote branch")
                                                       : tr("Follows %1").arg(status.upstream));
    runList_->setCurrentBranch(status.branch);
    sideBar_->update(*repository_);
    findGitHub();
    updateRemoteActions();
    if (showingHistory()) history_->refreshIfMoved();
    updateOperationBar();
    // GT-22: a finish stopped half way says so on its button.
    const QString stopped = repository_->flowStopped();
    flowButton_->setText(stopped.isEmpty() ? tr("Git-&flow") : tr("Git-&flow (stopped)"));
    flowButton_->setToolTip(stopped.isEmpty() ? tr("Start and finish features, releases and hotfixes")
                                              : tr("%1 stopped: continue it or abort it here").arg(stopped));
    const auto before = changes_->currentFile();
    changes_->setFiles(status.files);
    int staged = 0;
    for (const gitparse::FileChange& f : status.files) staged += f.hasStaged() ? 1 : 0;
    composer_->setStagedCount(staged);
    if (!repository_->lastError().isEmpty()) statusBar()->showMessage(repository_->lastError());
    // The file shown may have changed again.
    if (const auto now = changes_->currentFile()) showFile(*now);
    else if (!before) changes_->chooseFirst();  // nothing chosen yet: the first file, as Tower
}

void RepositoryWindow::showFile(const gitparse::FileChange& file) {
    if (!repository_) return;
    const int request = ++diffRequest_;
    const QPointer<RepositoryWindow> self(this);
    if (isImage(file.path)) {
        // The working copy's image (on a server too, GT-44), then the last commit's.
        auto compare = [self, request, file](const QImage& after) {
            if (!self || request != self->diffRequest_ || !self->repository_) return;
            if (file.untracked || file.letter() == 'A') {
                self->diff_->showImages(file.path, {}, after);
                return;
            }
            self->repository_->headVersion(file.originalPath.isEmpty() ? file.path : file.originalPath,
                                           [self, request, file, after](const QByteArray& bytes, bool) {
                if (!self || request != self->diffRequest_) return;
                self->diff_->showImages(file.path, QImage::fromData(bytes), after);
            });
        };
        if (file.letter() == 'D') {
            compare({});
            return;
        }
        repository_->workingFile(file.path, [compare](const QByteArray& bytes, bool) { compare(QImage::fromData(bytes)); });
        return;
    }
    GitRepository::DiffOptions options;
    options.context = diff_->context();
    options.ignoreWhitespace = diff_->ignoreWhitespace();
    DiffView::Actions actions;
    // A file in conflict is resolved first (GT-40); a submodule has its own commits.
    actions.stage = !file.conflicted && !file.submodule;
    // Lines of a file git does not follow are not thrown away one by one: the whole file goes
    // to the trash from the list.
    actions.discard = actions.stage && !file.untracked;
    repository_->changes(file, options, [self, request, file, actions](const GitRepository::FileChanges& c) {
        if (!self || request != self->diffRequest_) return;
        if (!c.error.isEmpty()) self->diff_->showMessage(file.path, c.error);
        else if (file.submodule) self->diff_->showMessage(file.path, tr("A submodule: its own commits changed."));
        else self->diff_->showChanges(file.path, c.staged, c.unstaged, c.truncated, actions);
    });
}

void RepositoryWindow::reloadDiff() {
    if (const auto file = changes_->currentFile()) showFile(*file);
}

void RepositoryWindow::checkout(QWidget* parent, GitRepository* repository, const QString& branch, bool remote, std::function<void()> switched) {
    if (!repository) return;
    if (!remote && branch == repository->branch()) return;
    const QPointer<QWidget> window(parent);
    const QPointer<GitRepository> repo(repository);
    // `run` holds itself only weakly: what is pending (the git command, the question) keeps it
    // alive, and nothing once that is done.
    auto run = std::make_shared<std::function<void(bool)>>();
    *run = [window, repo, branch, remote, self = std::weak_ptr(run), switched](bool stash) {
        const auto run = self.lock();
        if (!repo || !run) return;
        auto done = [window, repo, branch, remote, run, switched](const GitRepository::Outcome& outcome) {
            if (outcome.ok && switched) switched();
            if (outcome.blockedByChanges) {
                auto* box = new QMessageBox(QMessageBox::Question, tr("Switch Branch"),
                                            tr("Your changes in the working copy would be overwritten by %1.").arg(branch), QMessageBox::NoButton,
                                            window);
                box->setObjectName(QStringLiteral("gitStashQuestion"));
                box->setInformativeText(tr("PlumaCode can keep them in a stash, switch, and put them back on %1.").arg(branch));
                box->setToolTip(outcome.message);
                QPushButton* stash = box->addButton(tr("&Stash and Switch"), QMessageBox::AcceptRole);
                box->addButton(QMessageBox::Cancel);
                box->setDefaultButton(stash);
                box->setAttribute(Qt::WA_DeleteOnClose);
                QObject::connect(box, &QMessageBox::finished, box, [box, stash, run] {
                    if (box->clickedButton() == stash) (*run)(true);
                });
                box->open();
                return;
            }
            auto* status = window ? window->findChild<QStatusBar*>() : nullptr;
            if (!outcome.ok) {
                auto* box = new QMessageBox(QMessageBox::Warning, tr("Switch Branch"), tr("Could not switch to %1.").arg(branch),
                                            QMessageBox::Ok, window);
                box->setObjectName(QStringLiteral("gitError"));
                box->setInformativeText(outcome.message);
                box->setAttribute(Qt::WA_DeleteOnClose);
                box->open();
            } else if (!outcome.message.isEmpty()) {
                auto* box = new QMessageBox(QMessageBox::Information, tr("Switch Branch"), outcome.message, QMessageBox::Ok, window);
                box->setObjectName(QStringLiteral("gitNote"));
                box->setAttribute(Qt::WA_DeleteOnClose);
                box->open();
            } else if (status) {
                status->showMessage(tr("Switched to %1").arg(remote && repo ? repo->localFor(branch) : branch), 5000);
            }
        };
        if (remote) repo->checkoutRemote(branch, stash, done);
        else repo->switchBranch(branch, stash, done);
    };
    (*run)(false);
}

void RepositoryWindow::pickBranch(QWidget* window, QPointer<QuickPanel>& panel, GitRepository* repository) {
    if (!repository || !window) return;
    if (!panel) panel = new QuickPanel(window);
    // The names, in the order shown: local branches, then remote ones with no local one.
    auto names = std::make_shared<QList<std::pair<QString, bool>>>();
    QList<QuickPanel::Item> items;
    for (const gitparse::Ref& ref : repository->refs()) {
        if (ref.kind != gitparse::Ref::Kind::Local) continue;
        QStringList detail;
        if (ref.head) detail << tr("current");
        if (ref.ahead > 0) detail << QStringLiteral("↑%1").arg(ref.ahead);
        if (ref.behind > 0) detail << QStringLiteral("↓%1").arg(ref.behind);
        items.append({ref.name, detail.join(u' '), int(names->size()), ref.head ? 1 : 0, int(ref.name.lastIndexOf(u'/') + 1)});
        names->append({ref.name, false});
    }
    for (const gitparse::Ref& ref : repository->refs()) {
        if (ref.kind != gitparse::Ref::Kind::Remote || !repository->localFor(ref.name).isEmpty()) continue;
        items.append({ref.name, tr("remote"), int(names->size()), 0, int(ref.name.lastIndexOf(u'/') + 1)});
        names->append({ref.name, true});
    }
    QObject::disconnect(panel, &QuickPanel::accepted, nullptr, nullptr);
    const QPointer<GitRepository> repo(repository);
    QObject::connect(panel, &QuickPanel::accepted, window, [window, repo, names](int id) {
        if (id < 0 || id >= names->size()) return;
        checkout(window, repo, names->at(id).first, names->at(id).second);
    });
    panel->open(items, tr("Branch"));
}

void RepositoryWindow::reveal(const QString& path) {
#if defined(Q_OS_MACOS)
    QProcess::startDetached(QStringLiteral("/usr/bin/open"), {QStringLiteral("-R"), path});
#elif defined(Q_OS_WIN)
    QProcess::startDetached(QStringLiteral("explorer.exe"), {QStringLiteral("/select,") + QDir::toNativeSeparators(path)});
#else
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
#endif
}

void RepositoryWindow::setConfirmDiscardForTesting(bool confirm) { confirmDiscard = confirm; }

void RepositoryWindow::failed(const QString& what, const QString& error) {
    auto* box = new QMessageBox(QMessageBox::Warning, what, what, QMessageBox::Ok, this);
    box->setObjectName(QStringLiteral("gitError"));
    box->setInformativeText(error.isEmpty() ? tr("git did not say why. See the activity.") : error);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->open();
}

void RepositoryWindow::stage(const QStringList& chosen, bool stage) {
    if (!repository_ || chosen.isEmpty()) return;
    // A staged rename comes out of the index whole: its old name too.
    QStringList paths = chosen;
    for (const gitparse::FileChange& f : repository_->status().files)
        if (chosen.contains(f.path) && !f.originalPath.isEmpty() && !paths.contains(f.originalPath)) paths << f.originalPath;
    const QPointer<RepositoryWindow> self(this);
    // GT-41: the index as it was, to put back.
    repository_->snapshotIndex([self, paths, stage](const QString& tree) {
        if (!self || !self->repository_) return;
        auto done = [self, stage, tree](bool ok, const QString& error) {
            if (!self) return;
            if (!ok) {
                self->failed(stage ? tr("Could not stage the changes.") : tr("Could not unstage the changes."), error);
                return;
            }
            if (!tree.isEmpty())
                self->pushUndo(stage ? tr("Stage") : tr("Unstage"),
                               [tree](GitRepository* repo, GitRepository::OutcomeDone d) { repo->restoreIndex(tree, d); });
        };
        if (stage) self->repository_->stage(paths, done);
        else self->repository_->unstage(paths, done);
    });
}

void RepositoryWindow::discard(const QList<gitparse::FileChange>& files) {
    if (!repository_ || files.isEmpty()) return;
    const QPointer<RepositoryWindow> self(this);
    auto run = [self, files] {
        if (!self || !self->repository_) return;
        // GT-41: the files and the index kept first, as git objects.
        QStringList paths;
        for (const gitparse::FileChange& f : files) {
            paths << f.path;
            if (!f.originalPath.isEmpty()) paths << f.originalPath;
        }
        self->repository_->snapshotIndex([self, files, paths](const QString& tree) {
            if (!self || !self->repository_) return;
            self->repository_->saveFiles(paths, [self, files, tree](const QList<GitRepository::SavedFile>& saved) {
                if (!self || !self->repository_) return;
                self->repository_->discard(files, [self, tree, saved](bool ok, const QString& error) {
                    if (!self) return;
                    if (!ok) {
                        self->failed(tr("Could not discard the changes."), error);
                        return;
                    }
                    self->pushUndo(tr("Discard"), [tree, saved](GitRepository* repo, GitRepository::OutcomeDone d) {
                        repo->restoreFiles(saved, [repo, tree, d](bool ok2, const QString& e2) {
                            if (!ok2 || tree.isEmpty()) {
                                GitRepository::Outcome o;
                                o.ok = ok2;
                                o.message = e2;
                                d(o);
                                return;
                            }
                            repo->restoreIndex(tree, d);
                        });
                    });
                });
            });
        });
    };
    if (!confirmDiscard) {
        run();
        return;
    }
    bool untracked = false;
    for (const gitparse::FileChange& f : files) untracked = untracked || f.untracked || f.staged == 'A';
    auto* box = new QMessageBox(QMessageBox::Warning, tr("Discard Changes"),
                                files.size() == 1 ? tr("Discard the changes in %1?").arg(files.first().path)
                                                  : tr("Discard the changes in %1 files?").arg(files.size()),
                                QMessageBox::NoButton, this);
    box->setObjectName(QStringLiteral("gitDiscardQuestion"));
    // GT-44: a server has no trash.
    const bool remote = repository_ && repository_->isRemote();
    box->setInformativeText(!untracked ? tr("The files go back to how they are in the last commit. Undo brings them back.")
                            : remote   ? tr("The files go back to how they are in the last commit. New files are deleted on the "
                                            "server. Undo brings them back.")
                                       : tr("The files go back to how they are in the last commit. New files go to the trash. Undo "
                                            "brings them back."));
    QPushButton* yes = box->addButton(tr("&Discard"), QMessageBox::DestructiveRole);
    box->addButton(QMessageBox::Cancel);
    box->setDefaultButton(QMessageBox::Cancel);
    box->setAttribute(Qt::WA_DeleteOnClose);
    connect(box, &QMessageBox::finished, this, [box, yes, run] {
        if (box->clickedButton() == yes) run();
    });
    box->open();
}

void RepositoryWindow::diffAction(int action, const gitparse::FileDiff& diff, const QList<gitparse::PatchPart>& parts) {
    if (!repository_) return;
    const auto what = DiffView::Action(action);
    // Staging works forward on what is not staged; unstaging and discarding take changes back.
    const QByteArray patch = gitparse::buildPatch(diff, parts, what != DiffView::Action::Stage);
    if (patch.isEmpty()) return;
    const QPointer<RepositoryWindow> self(this);
    const QString path = diff.path();
    auto apply = [self, what, patch, path] {
        if (!self || !self->repository_) return;
        auto go = [self, what, patch](GitRepository::UndoRunFactory undoFor) {
            self->repository_->applyPatch(patch, what != DiffView::Action::Discard, what != DiffView::Action::Stage,
                                          [self, what, undoFor](bool ok, const QString& error) {
                if (!self) return;
                if (!ok) {
                    self->failed(what == DiffView::Action::Stage     ? tr("Could not stage the changes.")
                                 : what == DiffView::Action::Unstage ? tr("Could not unstage the changes.")
                                                                     : tr("Could not discard the changes."),
                                 error);
                    return;
                }
                if (undoFor) self->pushUndo(what == DiffView::Action::Stage     ? tr("Stage")
                                            : what == DiffView::Action::Unstage ? tr("Unstage")
                                                                                : tr("Discard"),
                                            undoFor);
            });
        };
        // GT-41: the index, or the file, as it was.
        if (what == DiffView::Action::Discard) {
            self->repository_->saveFiles({path}, [self, go](const QList<GitRepository::SavedFile>& saved) {
                if (!self) return;
                go([saved](GitRepository* repo, GitRepository::OutcomeDone d) {
                    repo->restoreFiles(saved, [d](bool ok, const QString& e) {
                        GitRepository::Outcome o;
                        o.ok = ok;
                        o.message = e;
                        d(o);
                    });
                });
            });
        } else {
            self->repository_->snapshotIndex([self, go](const QString& tree) {
                if (!self) return;
                go(tree.isEmpty() ? GitRepository::UndoRunFactory()
                                  : GitRepository::UndoRunFactory([tree](GitRepository* repo, GitRepository::OutcomeDone d) { repo->restoreIndex(tree, d); }));
            });
        }
    };
    if (what != DiffView::Action::Discard || !confirmDiscard) {
        apply();
        return;
    }
    auto* box = new QMessageBox(QMessageBox::Warning, tr("Discard Changes"), tr("Discard these changes in %1?").arg(diff.path()),
                                QMessageBox::NoButton, this);
    box->setObjectName(QStringLiteral("gitDiscardQuestion"));
    box->setInformativeText(tr("They are taken out of the file in the working copy. Undo brings them back."));
    QPushButton* yes = box->addButton(tr("&Discard"), QMessageBox::DestructiveRole);
    box->addButton(QMessageBox::Cancel);
    box->setDefaultButton(QMessageBox::Cancel);
    box->setAttribute(Qt::WA_DeleteOnClose);
    connect(box, &QMessageBox::finished, this, [box, yes, apply] {
        if (box->clickedButton() == yes) apply();
    });
    box->open();
}

void RepositoryWindow::commit() {
    if (!repository_ || !composer_->canCommit()) return;
    composer_->setBusy(true);
    statusBar()->showMessage(tr("Committing…"));
    const QPointer<RepositoryWindow> self(this);
    const bool amend = composer_->amend();
    const QString before = repository_->status().oid;
    const QString branch = repository_->branch();
    repository_->commit(composer_->message(), amend, [self, amend, before, branch](bool ok, const QString& error) {
        if (!self) return;
        self->composer_->setBusy(false);
        if (!ok) {
            self->statusBar()->clearMessage();
            // A hook's words as it wrote them (GT-13).
            self->failed(tr("The commit was not made."), error);
            return;
        }
        self->composer_->clear();
        self->lastMessage_.clear();
        // GT-41: the branch back where it was, the commit's changes staged again.
        self->pushUndo(amend ? tr("Amend") : tr("Commit"), [before, branch](GitRepository* repo, GitRepository::OutcomeDone d) {
            if (before.isEmpty() && !branch.isEmpty())
                repo->run({QStringLiteral("update-ref"), QStringLiteral("-d"), QStringLiteral("refs/heads/") + branch}, d);
            else
                repo->run({QStringLiteral("reset"), QStringLiteral("--soft"), before}, d);
        });
        self->statusBar()->showMessage(amend ? tr("The last commit was amended.") : tr("Committed."), 5000);
        self->changes_->list()->setFocus();
    });
}

void RepositoryWindow::amendToggled(bool amend) {
    if (!repository_) return;
    if (!amend) {
        // The last commit's message, put there by "Amend" and not changed: taken away again.
        if (!lastMessage_.isEmpty() && composer_->message() == lastMessage_) composer_->setMessage({});
        lastMessage_.clear();
        return;
    }
    if (!composer_->message().isEmpty()) return;
    const QPointer<RepositoryWindow> self(this);
    repository_->lastCommitMessage([self](const QString& message) {
        if (!self || !self->composer_->amend() || !self->composer_->message().isEmpty()) return;
        self->lastMessage_ = message;
        self->composer_->setMessage(message);
    });
}

void RepositoryWindow::addActivity(const QDateTime& when, const QStringList& arguments, bool ok, const QString& output) {
    QString text = when.toString(QStringLiteral("HH:mm:ss")) + QStringLiteral("  ") + (ok ? QStringLiteral("✓") : QStringLiteral("✗"))
                 + QStringLiteral(" git ");
    QStringList shown;
    for (const QString& a : arguments) shown << (a.contains(u' ') || a.isEmpty() ? u'"' + a + u'"' : a);
    text += shown.join(u' ');
    const QString body = output.trimmed();
    if (!body.isEmpty()) {
        QStringList lines = body.split(u'\n');
        // A long answer (a diff applied, a push's progress): its end says what happened.
        if (lines.size() > 40) lines = QStringList{QStringLiteral("…")} + lines.mid(lines.size() - 40);
        for (const QString& l : std::as_const(lines)) text += QStringLiteral("\n      ") + l;
    }
    activityText_->appendPlainText(text);
    if (!ok) statusBar()->showMessage(tr("git %1 failed: see the activity").arg(arguments.value(0)), 8000);
}

void RepositoryWindow::setStateFile(const QString& path) {
    stateFile_ = path;
    QFile f(path);
    if (path.isEmpty() || !f.open(QIODevice::ReadOnly)) return;
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    restoredGeometry_ = restoreGeometry(QByteArray::fromBase64(o.value(QStringLiteral("geometry")).toString().toLatin1()));
    splitter_->restoreState(QByteArray::fromBase64(o.value(QStringLiteral("columns")).toString().toLatin1()));
    middle_->restoreState(QByteArray::fromBase64(o.value(QStringLiteral("middle")).toString().toLatin1()));
    changes_->setTree(o.value(QStringLiteral("tree")).toBool());
    diff_->setOptions(o.value(QStringLiteral("context")).toInt(3), o.value(QStringLiteral("ignoreWhitespace")).toBool());
    activity_->setVisible(o.value(QStringLiteral("activity")).toBool());
    diff_->setSideBySide(o.value(QStringLiteral("twoColumns")).toBool());
}

void RepositoryWindow::saveState() const {
    if (stateFile_.isEmpty()) return;
    QJsonObject o;
    o.insert(QStringLiteral("root"), repository_ ? repository_->root() : QString());
    o.insert(QStringLiteral("geometry"), QString::fromLatin1(saveGeometry().toBase64()));
    o.insert(QStringLiteral("columns"), QString::fromLatin1(splitter_->saveState().toBase64()));
    o.insert(QStringLiteral("middle"), QString::fromLatin1(middle_->saveState().toBase64()));
    o.insert(QStringLiteral("tree"), changes_->isTree());
    o.insert(QStringLiteral("context"), diff_->context());
    o.insert(QStringLiteral("ignoreWhitespace"), diff_->ignoreWhitespace());
    o.insert(QStringLiteral("activity"), activity_->isVisible());
    o.insert(QStringLiteral("twoColumns"), diff_->sideBySide());
    QDir().mkpath(QFileInfo(stateFile_).absolutePath());
    QSaveFile f(stateFile_);
    if (!f.open(QIODevice::WriteOnly)) return;
    f.write(QJsonDocument(o).toJson());
    f.commit();
}

void RepositoryWindow::closeEvent(QCloseEvent* event) {
    saveState();
    QMainWindow::closeEvent(event);
}

void RepositoryWindow::setRemoteOptions(bool pullRebase, int autoFetchMinutes) {
    pullRebase_ = pullRebase;
    updateRemoteActions();
    if (autoFetchMinutes <= 0) {
        autoFetch_->stop();
    } else if (autoFetch_->interval() != autoFetchMinutes * 60000 || !autoFetch_->isActive()) {
        autoFetch_->start(autoFetchMinutes * 60000);
    }
}

void RepositoryWindow::updateRemoteActions() {
    if (!repository_) return;
    const gitparse::Status& status = repository_->status();
    const bool remotes = !repository_->remotes().isEmpty();
    fetch_->setEnabled(remotes && !remoteBusy_);
    pull_->setEnabled(remotes && !remoteBusy_ && !status.branch.isEmpty());
    push_->setEnabled(remotes && !remoteBusy_ && !status.branch.isEmpty());
    // As Tower: how many commits each would bring or send.
    pull_->setText(status.behind > 0 ? tr("&Pull ↓%1").arg(status.behind) : tr("&Pull"));
    push_->setText(status.ahead > 0 ? tr("P&ush ↑%1").arg(status.ahead) : tr("P&ush"));
    const QString follows = status.upstream.isEmpty() ? QString() : status.upstream;
    pull_->setToolTip(follows.isEmpty() ? tr("The branch follows no remote branch: push it first")
                      : pullRebase_     ? tr("Bring the commits of %1 into this branch, putting yours on top (rebase)").arg(follows)
                                        : tr("Bring the commits of %1 into this branch (merge)").arg(follows));
    push_->setToolTip(follows.isEmpty() ? tr("Publish this branch on the remote, and follow it")
                                        : tr("Send this branch's commits to %1").arg(follows));
}

void RepositoryWindow::remoteStarted(const QString& what) {
    remoteBusy_ = true;
    progressText_->setText(what);
    progress_->show();
    updateRemoteActions();
}

void RepositoryWindow::remoteEnded(const QString& what, const GitRepository::Outcome& outcome, const std::function<void()>& again) {
    remoteBusy_ = false;
    progress_->hide();
    updateRemoteActions();
    if (outcome.cancelled) {
        statusBar()->showMessage(tr("%1: cancelled.").arg(what), 5000);
        return;
    }
    if (outcome.ok) {
        if (!outcome.message.isEmpty()) {
            auto* box = new QMessageBox(QMessageBox::Information, what, outcome.message, QMessageBox::Ok, this);
            box->setObjectName(QStringLiteral("gitNote"));
            box->setAttribute(Qt::WA_DeleteOnClose);
            box->open();
        } else {
            statusBar()->showMessage(tr("%1: done.").arg(what), 5000);
        }
        return;
    }
    if (outcome.blockedByChanges && again) {
        auto* box = new QMessageBox(QMessageBox::Question, what, tr("Your changes in the working copy are in the way."),
                                    QMessageBox::NoButton, this);
        box->setObjectName(QStringLiteral("gitStashQuestion"));
        box->setInformativeText(tr("PlumaCode can keep them in a stash, pull, and put them back."));
        box->setToolTip(outcome.message);
        QPushButton* stash = box->addButton(tr("&Stash and Pull"), QMessageBox::AcceptRole);
        box->addButton(QMessageBox::Cancel);
        box->setDefaultButton(stash);
        box->setAttribute(Qt::WA_DeleteOnClose);
        connect(box, &QMessageBox::finished, this, [box, stash, again] {
            if (box->clickedButton() == stash) again();
        });
        box->open();
        return;
    }
    QString message = outcome.message;
    if (outcome.rejected)
        message = tr("The remote has commits that this branch does not have yet. Pull first, then push again.") + QStringLiteral("\n\n") + message;
    else if (outcome.conflicts)
        message = tr("Some files are in conflict: they are marked C in the list. Resolve them and commit, or abort the merge in "
                     "a terminal.") + QStringLiteral("\n\n") + message;
    failed(tr("%1 did not go through.").arg(what), message);
}

void RepositoryWindow::fetch() {
    if (!repository_ || remoteBusy_) return;
    const QString what = tr("Fetch");
    remoteStarted(tr("Fetching…"));
    const QPointer<RepositoryWindow> self(this);
    repository_->fetch(true, [self, what](const GitRepository::Outcome& o) {
        if (self) self->remoteEnded(what, o);
    }, [self](const QString& line) {
        if (self) self->progressText_->setText(line);
    });
}

void RepositoryWindow::pull() { runPull(false); }

void RepositoryWindow::runPull(bool stash) {
    if (!repository_ || remoteBusy_) return;
    const QString what = tr("Pull");
    remoteStarted(tr("Pulling…"));
    const QPointer<RepositoryWindow> self(this);
    repository_->pull(pullRebase_, stash, [self, what](const GitRepository::Outcome& o) {
        if (self) self->remoteEnded(what, o, [self] {
            if (self) self->runPull(true);
        });
    }, [self](const QString& line) {
        if (self) self->progressText_->setText(line);
    });
}

void RepositoryWindow::push() {
    if (!repository_ || remoteBusy_) return;
    const QString what = tr("Push");
    remoteStarted(tr("Pushing…"));
    const QPointer<RepositoryWindow> self(this);
    repository_->push([self, what](const GitRepository::Outcome& o) {
        if (!self) return;
        self->remoteEnded(what, o);
        // DP-01: what was pushed starts its runs.
        if (o.ok && self->repository_ && !self->repository_->status().oid.isEmpty())
            self->followRuns(self->repository_->status().oid, self->repository_->status().branch);
    }, [self](const QString& line) {
        if (self) self->progressText_->setText(line);
    });
}

// GT-20..GT-23 ------------------------------------------------------------------------------

namespace {

QString kindWord(gitflow::Kind kind) {
    switch (kind) {
    case gitflow::Kind::Feature: return RepositoryWindow::tr("Feature");
    case gitflow::Kind::Release: return RepositoryWindow::tr("Release");
    case gitflow::Kind::Hotfix: return RepositoryWindow::tr("Hotfix");
    }
    return {};
}

QStringList localBranches(const GitRepository* repo) {
    QStringList names;
    for (const gitparse::Ref& r : repo->refs())
        if (r.kind == gitparse::Ref::Kind::Local) names << r.name;
    return names;
}

}  // namespace

void RepositoryWindow::fillFlowMenu() {
    flowMenu_->clear();
    if (!repository_) return;
    const gitflow::Config& config = repository_->flowConfig();
    if (!config.initialized) {
        flowMenu_->addAction(tr("&Initialize Git-flow…"), this, &RepositoryWindow::flowInit);
        return;
    }
    const QString stopped = repository_->flowStopped();
    if (!stopped.isEmpty()) {
        flowMenu_->addAction(tr("&Continue: %1").arg(stopped), this, &RepositoryWindow::flowContinue);
        flowMenu_->addAction(tr("&Abort: %1").arg(stopped), this, &RepositoryWindow::flowAbort);
        return;
    }
    flowMenu_->addAction(tr("Start &Feature…"), this, [this] { flowStart(gitflow::Kind::Feature); });
    flowMenu_->addAction(tr("Start &Release…"), this, [this] { flowStart(gitflow::Kind::Release); });
    flowMenu_->addAction(tr("Start &Hotfix…"), this, [this] { flowStart(gitflow::Kind::Hotfix); });
    const gitparse::Status& status = repository_->status();
    if (const auto current = gitflow::classify(config, status.branch)) {
        flowMenu_->addSeparator();
        flowMenu_->addAction(tr("Fi&nish %1 %2…").arg(kindWord(current->kind), current->name), this, &RepositoryWindow::flowFinish);
        if (current->kind == gitflow::Kind::Feature && status.upstream.isEmpty() && !repository_->remotes().isEmpty())
            flowMenu_->addAction(tr("&Publish Feature %1").arg(current->name), this, &RepositoryWindow::push);
        // GH-06: on GitHub, a feature may go through a pull request instead of a local merge.
        if (github_ && current->kind == gitflow::Kind::Feature)
            flowMenu_->addAction(tr("Open a Pull Re&quest for %1…").arg(current->name), this, [this] { newPullRequest(); });
    }
    // Someone else's features: their remote branches with no local one, to check out.
    QMenu* others = nullptr;
    for (const gitparse::Ref& r : repository_->refs()) {
        if (r.kind != gitparse::Ref::Kind::Remote) continue;
        const QString name = r.name.section(u'/', 1);
        if (!name.startsWith(config.feature) || !repository_->localFor(r.name).isEmpty()) continue;
        if (!others) {
            flowMenu_->addSeparator();
            others = flowMenu_->addMenu(tr("&Get Feature from Remote"));
        }
        const QString remoteName = r.name;
        others->addAction(name.sliced(config.feature.size()) + QStringLiteral("  (") + r.remote + u')', this,
                          [this, remoteName] { checkout(this, repository_, remoteName, true); });
    }
}

void RepositoryWindow::flowEnded(const QString& what, const GitRepository::Outcome& outcome) {
    remoteBusy_ = false;
    progress_->hide();
    updateRemoteActions();
    if (outcome.ok) {
        statusBar()->showMessage(tr("%1: done.").arg(what), 5000);
        return;
    }
    if (outcome.conflicts) {
        auto* box = new QMessageBox(QMessageBox::Warning, what, tr("%1 stopped: some files are in conflict.").arg(what), QMessageBox::Ok, this);
        box->setObjectName(QStringLiteral("gitFlowStopped"));
        box->setInformativeText(tr("They are marked C in the list. Resolve them, stage them, and choose Git-flow → Continue. Or "
                                   "Git-flow → Abort to leave it as it was before the merge."));
        box->setToolTip(outcome.message);
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->open();
        return;
    }
    QString message = outcome.message;
    if (!repository_->flowStopped().isEmpty())
        message += QStringLiteral("\n\n") + tr("What is left can be done with Git-flow → Continue once this is put right.");
    failed(tr("%1 did not go through.").arg(what), message);
}

void RepositoryWindow::flowInit() {
    if (!repository_) return;
    const QStringList branches = localBranches(repository_);
    gitflow::Config proposal = repository_->flowConfig();
    // Production: the one there is of main and master, as Tower proposes.
    if (!branches.contains(proposal.production))
        proposal.production = branches.contains(QStringLiteral("master")) ? QStringLiteral("master") : repository_->branch();
    auto* dialog = new FlowInitDialog(proposal, branches, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(dialog, &QDialog::accepted, this, [this, dialog] {
        if (!repository_) return;
        const QPointer<RepositoryWindow> self(this);
        const QString what = tr("Initialize Git-flow");
        repository_->flowInit(dialog->config(), [self, what](const GitRepository::Outcome& o) {
            if (self) self->flowEnded(what, o);
        });
    });
    dialog->open();
}

void RepositoryWindow::flowStart(gitflow::Kind kind) {
    if (!repository_) return;
    const gitflow::Config& config = repository_->flowConfig();
    QString proposal;
    if (kind != gitflow::Kind::Feature) {
        QStringList tags;
        for (const gitparse::Ref& r : repository_->refs())
            if (r.kind == gitparse::Ref::Kind::Tag) tags << r.name;
        proposal = gitflow::nextVersion(tags, config.versionTag, kind);
    }
    auto* dialog = new FlowStartDialog(config, kind, proposal, localBranches(repository_), this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(dialog, &QDialog::accepted, this, [this, dialog, kind] {
        if (!repository_) return;
        const QPointer<RepositoryWindow> self(this);
        const QString what = tr("Start %1 %2").arg(kindWord(kind).toLower(), dialog->name());
        // Changes in the working copy go with it, as with git switch -c.
        repository_->flowStart(kind, dialog->name(), [self, what](const GitRepository::Outcome& o) {
            if (self) self->flowEnded(what, o);
        });
    });
    dialog->open();
}

void RepositoryWindow::flowFinish() {
    if (!repository_) return;
    const gitflow::Config& config = repository_->flowConfig();
    const auto current = gitflow::classify(config, repository_->branch());
    if (!current) return;
    const QString remote = repository_->remotes().contains(QStringLiteral("origin")) ? QStringLiteral("origin") : repository_->remotes().value(0);
    bool remoteBranch = false;
    for (const gitparse::Ref& r : repository_->refs())
        if (r.kind == gitparse::Ref::Kind::Remote && r.name == remote + u'/' + repository_->branch()) remoteBranch = true;
    auto* dialog = new FlowFinishDialog(config, current->kind, current->name, remote, remoteBranch, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    const gitflow::FlowBranch branch = *current;
    connect(dialog, &QDialog::accepted, this, [this, dialog, branch] {
        if (!repository_) return;
        const QPointer<RepositoryWindow> self(this);
        const QString what = tr("Finish %1 %2").arg(kindWord(branch.kind).toLower(), branch.name);
        remoteStarted(tr("%1…").arg(what));
        repository_->flowFinish(branch.kind, branch.name, dialog->options(), [self, what](const GitRepository::Outcome& o) {
            if (self) self->flowEnded(what, o);
        }, [self](const QString& line) {
            if (self) self->progressText_->setText(line);
        });
    });
    dialog->open();
}

void RepositoryWindow::flowContinue() {
    if (!repository_) return;
    const QString what = repository_->flowStopped();
    const QPointer<RepositoryWindow> self(this);
    remoteStarted(tr("%1…").arg(what));
    repository_->flowContinue([self, what](const GitRepository::Outcome& o) {
        if (self) self->flowEnded(what, o);
    }, [self](const QString& line) {
        if (self) self->progressText_->setText(line);
    });
}

void RepositoryWindow::flowAbort() {
    if (!repository_) return;
    const QString what = repository_->flowStopped();
    const QPointer<RepositoryWindow> self(this);
    repository_->flowAbort([self, what](const GitRepository::Outcome& o) {
        if (!self) return;
        if (o.ok) self->statusBar()->showMessage(tr("%1: given up.").arg(what), 5000);
        else self->failed(tr("Could not abort."), o.message);
    });
}

// GT-30 --------------------------------------------------------------------------------------

bool RepositoryWindow::showingHistory() const { return middleStack_->currentWidget() == history_; }

void RepositoryWindow::showWorkingCopy() {
    middleStack_->setCurrentWidget(middle_);
    rightStack_->setCurrentWidget(diff_);
}

void RepositoryWindow::showReflog() {
    middleStack_->setCurrentWidget(history_);
    rightStack_->setCurrentWidget(commitView_);
    history_->showReflog();
}

void RepositoryWindow::showFileHistory(const QString& path) {
    middleStack_->setCurrentWidget(history_);
    rightStack_->setCurrentWidget(commitView_);
    history_->showFileHistory(path);
}

void RepositoryWindow::showLineHistory(const QString& path, int first, int last) {
    middleStack_->setCurrentWidget(history_);
    rightStack_->setCurrentWidget(commitView_);
    history_->showLineHistory(path, first, std::max(first, last));
}

void RepositoryWindow::showCommit(const QString& oid) {
    GitRepository::LogQuery q;
    q.ref = oid;
    middleStack_->setCurrentWidget(history_);
    rightStack_->setCurrentWidget(commitView_);
    history_->showQuery(q, tr("History from %1").arg(oid.left(7)));
    raise();
    activateWindow();
}

BlameView* RepositoryWindow::blame(const QString& path, int line) {
    if (!repository_) return nullptr;
    auto* view = new BlameView(repository_, path, line, this);
    connect(view, &BlameView::commitRequested, this, &RepositoryWindow::showCommit);
    view->show();
    return view;
}

void RepositoryWindow::showHistory(const QString& ref) {
    middleStack_->setCurrentWidget(history_);
    rightStack_->setCurrentWidget(commitView_);
    history_->showRef(ref);
}

// GT-40 --------------------------------------------------------------------------------------

void RepositoryWindow::updateOperationBar() {
    if (!repository_) return;
    int conflicts = 0;
    for (const gitparse::FileChange& f : repository_->status().files) conflicts += f.conflicted ? 1 : 0;
    const QString flow = repository_->flowStopped();
    QString what;
    switch (repository_->operation()) {
    case GitRepository::Operation::Merge: what = tr("A merge is half done."); break;
    case GitRepository::Operation::Rebase: what = tr("A rebase is half done."); break;
    case GitRepository::Operation::CherryPick: what = tr("A cherry-pick is half done."); break;
    case GitRepository::Operation::Revert: what = tr("A revert is half done."); break;
    case GitRepository::Operation::None: break;
    }
    if (!flow.isEmpty()) what = tr("%1 stopped half way.").arg(flow) + (what.isEmpty() ? QString() : u' ' + what);
    if (what.isEmpty()) {
        operationBar_->hide();
        return;
    }
    QString text = what + u' ';
    if (conflicts > 0)
        text += conflicts == 1 ? tr("1 file is in conflict: resolve it (its menu, or the editor's buttons) and stage it, then Continue.")
                               : tr("%1 files are in conflict: resolve them (their menu, or the editor's buttons) and stage them, then Continue.")
                                     .arg(conflicts);
    else
        text += tr("Continue to finish it, or Abort to go back to how it was.");
    operationText_->setText(text);
    QPalette p = operationBar_->palette();
    p.setColor(QPalette::Window, conflicts > 0 ? QColor(0xf6, 0xd8, 0xa8) : QColor(0xd6, 0xe9, 0xf8));
    p.setColor(QPalette::WindowText, QColor(0x20, 0x20, 0x20));
    operationBar_->setPalette(p);
    operationText_->setPalette(p);
    operationBar_->show();
}

void RepositoryWindow::continueOperation() {
    if (!repository_) return;
    if (!repository_->flowStopped().isEmpty()) {
        flowContinue();
        return;
    }
    const QPointer<RepositoryWindow> self(this);
    repository_->continueOperation([self](const GitRepository::Outcome& o) {
        if (self) self->report(tr("Continue"), o);
    });
}

void RepositoryWindow::abortOperation() {
    if (!repository_) return;
    if (!repository_->flowStopped().isEmpty()) {
        flowAbort();
        return;
    }
    const QPointer<RepositoryWindow> self(this);
    repository_->abortOperation([self](const GitRepository::Outcome& o) {
        if (self) self->report(tr("Abort"), o);
    });
}

void RepositoryWindow::resolveFiles(const QStringList& paths, int how) {
    if (!repository_) return;
    const QPointer<RepositoryWindow> self(this);
    repository_->resolve(paths, GitRepository::Resolution(how), [self](bool ok, const QString& error) {
        if (self && !ok) self->failed(tr("Could not resolve the conflict."), error);
    });
}

// GT-41 --------------------------------------------------------------------------------------

void RepositoryWindow::pushUndo(const QString& what, UndoRun run) {
    undo_.append({what, std::move(run)});
    if (undo_.size() > 20) undo_.removeFirst();
    updateUndo();
}

void RepositoryWindow::updateUndo() {
    undoAction_->setEnabled(!undo_.isEmpty());
    undoAction_->setText(undo_.isEmpty() ? tr("&Undo") : tr("&Undo %1").arg(undo_.last().what));
    undoAction_->setToolTip(undo_.isEmpty() ? tr("Nothing to undo") : tr("Undo the last %1").arg(undo_.last().what.toLower()));
}

void RepositoryWindow::undo() {
    if (!repository_ || undo_.isEmpty()) return;
    const UndoStep step = undo_.takeLast();
    updateUndo();
    const QPointer<RepositoryWindow> self(this);
    step.run(repository_, [self, what = step.what](const GitRepository::Outcome& o) {
        if (!self) return;
        if (o.ok) self->statusBar()->showMessage(tr("Undone: %1.").arg(what), 5000);
        else self->failed(tr("Could not undo %1.").arg(what.toLower()), o.message);
    });
}

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/git/ActionsView.h"

#include <QBrush>
#include <QColor>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QElapsedTimer>
#include <QHBoxLayout>
#include <QFontDatabase>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTextBlock>
#include <QStackedWidget>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

using namespace plumacode;
using namespace plumacode::github;

namespace {

constexpr int kIdRole = Qt::UserRole;

int pollMs = 10 * 1000;
int waitMs = 3 * 60 * 1000;
// A run or a deployment can wait for hours (an environment waiting for approval, a job queued on
// a runner that is off): after a while the follower asks less often, and in the end it stops.
int slowAfterMs = 15 * 60 * 1000;
int giveUpAfterMs = 3 * 60 * 60 * 1000;

QString mark(const QString& state) {
    if (state == QLatin1String("success")) return QStringLiteral("✓");
    if (state == QLatin1String("failure")) return QStringLiteral("✗");
    if (state == QLatin1String("cancelled")) return QStringLiteral("⊘");
    if (state == QLatin1String("in_progress")) return QStringLiteral("●");
    if (state == QLatin1String("queued")) return QStringLiteral("○");
    return QStringLiteral("–");
}

// Colours that read on light and dark backgrounds alike.
QBrush colour(const QString& state) {
    if (state == QLatin1String("success")) return QColor(0x2d, 0xa4, 0x4e);
    if (state == QLatin1String("failure")) return QColor(0xd7, 0x3a, 0x49);
    if (state == QLatin1String("in_progress") || state == QLatin1String("queued")) return QColor(0xd2, 0x99, 0x22);
    return QColor(0x8b, 0x94, 0x9e);
}

QString words(const QString& state) {
    if (state == QLatin1String("success")) return RunList::tr("Succeeded");
    if (state == QLatin1String("failure")) return RunList::tr("Failed");
    if (state == QLatin1String("cancelled")) return RunList::tr("Cancelled");
    if (state == QLatin1String("in_progress")) return RunList::tr("Running");
    if (state == QLatin1String("queued")) return RunList::tr("Queued");
    if (state == QLatin1String("skipped")) return RunList::tr("Skipped");
    return RunList::tr("Neutral");
}

QString eventWords(const QString& event) {
    if (event == QLatin1String("push")) return RunList::tr("Push");
    if (event == QLatin1String("pull_request") || event == QLatin1String("pull_request_target")) return RunList::tr("Pull request");
    if (event == QLatin1String("workflow_dispatch")) return RunList::tr("Manual");
    if (event == QLatin1String("schedule")) return RunList::tr("Scheduled");
    if (event == QLatin1String("release")) return RunList::tr("Release");
    return event;
}

QDateTime now() { return QDateTime::currentDateTimeUtc(); }

bool lookedAt(const QWidget* w) { return w->isVisible() && w->window()->isActiveWindow(); }

}  // namespace

// RunList ------------------------------------------------------------------------------------

RunList::RunList(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("runList"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);
    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(6, 6, 6, 0);
    scope_ = new QComboBox(this);
    scope_->addItem(tr("All Branches"), QString());
    scope_->addItem(tr("This Branch"), QStringLiteral("branch"));
    scope_->setAccessibleName(tr("Which runs"));
    bar->addWidget(scope_);
    workflow_ = new QComboBox(this);
    workflow_->setObjectName(QStringLiteral("workflowBox"));
    workflow_->addItem(tr("All Workflows"), 0);
    workflow_->setAccessibleName(tr("Workflow"));
    workflow_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    bar->addWidget(workflow_);
    runWorkflow_ = new QPushButton(tr("Run &Workflow…"), this);
    runWorkflow_->setObjectName(QStringLiteral("runWorkflowStart"));
    runWorkflow_->setEnabled(false);
    runWorkflow_->setToolTip(tr("Choose a workflow to run it by hand"));
    bar->addWidget(runWorkflow_);
    bar->addStretch(1);
    refresh_ = new QToolButton(this);
    refresh_->setText(tr("Refresh"));
    refresh_->setToolTip(tr("Ask GitHub again"));
    bar->addWidget(refresh_);
    layout->addLayout(bar);

    stack_ = new QStackedWidget(this);
    list_ = new QTreeWidget(stack_);
    list_->setObjectName(QStringLiteral("workflowRuns"));
    list_->setColumnCount(5);
    list_->setHeaderLabels({tr("Status"), tr("Run"), tr("Branch"), tr("Event"), tr("Time")});
    list_->setRootIsDecorated(false);
    list_->setUniformRowHeights(true);
    list_->setAlternatingRowColors(true);
    list_->header()->setStretchLastSection(false);
    list_->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    for (int c : {0, 2, 3, 4}) list_->header()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    list_->setAccessibleName(tr("Workflow runs"));
    stack_->addWidget(list_);
    signedOut_ = new QWidget(stack_);
    auto* s = new QVBoxLayout(signedOut_);
    auto* why = new QLabel(tr("Sign in to GitHub to follow this repository's GitHub Actions."), signedOut_);
    why->setWordWrap(true);
    why->setAlignment(Qt::AlignCenter);
    s->addStretch(1);
    s->addWidget(why);
    signIn_ = new QPushButton(tr("&Sign In to GitHub…"), signedOut_);
    signIn_->setObjectName(QStringLiteral("actionsSignInButton"));
    s->addWidget(signIn_, 0, Qt::AlignCenter);
    s->addStretch(2);
    stack_->addWidget(signedOut_);
    layout->addWidget(stack_, 1);
    message_ = new QLabel(this);
    message_->setObjectName(QStringLiteral("runsMessage"));
    message_->setWordWrap(true);
    message_->setContentsMargins(6, 0, 6, 6);
    message_->hide();
    layout->addWidget(message_);

    timer_ = new QTimer(this);
    timer_->setInterval(10 * 1000);
    connect(timer_, &QTimer::timeout, this, &RunList::tick);
    timer_->start();
    connect(scope_, &QComboBox::currentIndexChanged, this, &RunList::reload);
    connect(workflow_, &QComboBox::currentIndexChanged, this, &RunList::reload);
    connect(workflow_, &QComboBox::currentIndexChanged, this, &RunList::workflowChosen);
    connect(runWorkflow_, &QPushButton::clicked, this, [this] {
        const qint64 id = workflow_->currentData().toLongLong();
        for (const Workflow& w : workflows_)
            if (w.id == id) emit runWorkflowRequested(w);
    });
    connect(refresh_, &QToolButton::clicked, this, [this] {
        loadWorkflows();
        reload();
    });
    connect(signIn_, &QPushButton::clicked, this, &RunList::signInRequested);
    connect(list_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item) {
        if (item) emit runChosen(item->data(0, kIdRole).toLongLong());
    });
}

void RunList::tick() {
    // Only while it is looked at; every 10 s while something runs, else every minute.
    if (!lookedAt(this)) return;
    ++idleTicks_;
    if (activeCount() > 0 || idleTicks_ >= 6) reload();
}

void RunList::setSession(Session* session) {
    if (session_) disconnect(session_, nullptr, this, nullptr);
    session_ = session;
    if (session_) connect(session_, &Session::stateChanged, this, &RunList::sessionChanged);
    sessionChanged();
}

void RunList::setCurrentBranch(const QString& branch) {
    if (branch == branch_) return;
    branch_ = branch;
    if (!scope_->currentData().toString().isEmpty()) reload();
}

void RunList::setFollowed(const QString& sha) {
    followed_ = sha;
    fill();
}

void RunList::sessionChanged() {
    const Session::State state = session_ ? session_->state() : Session::State::SignedOut;
    refresh_->setEnabled(state == Session::State::Ready);
    if (state == Session::State::Looking) {
        stack_->setCurrentWidget(list_);
        message_->setText(tr("Looking for your GitHub account…"));
        message_->show();
        return;
    }
    if (state == Session::State::SignedOut) {
        stack_->setCurrentWidget(signedOut_);
        message_->hide();
        runs_.clear();
        list_->clear();
        return;
    }
    stack_->setCurrentWidget(list_);
    message_->hide();
    loadWorkflows();
    reload();
}

void RunList::loadWorkflows() {
    if (!session_ || session_->state() != Session::State::Ready) return;
    QPointer<RunList> self(this);
    session_->workflows([self](const QList<Workflow>& workflows, const Error& error) {
        if (!self || !error.ok()) return;
        self->workflows_ = workflows;
        self->fillWorkflows();
    });
}

void RunList::fillWorkflows() {
    const qint64 chosen = workflow_->currentData().toLongLong();
    const QSignalBlocker quiet(workflow_);
    workflow_->clear();
    workflow_->addItem(tr("All Workflows"), 0);
    for (const Workflow& w : workflows_) {
        workflow_->addItem(w.enabled() ? w.name : tr("%1 (disabled)").arg(w.name), w.id);
        workflow_->setItemData(workflow_->count() - 1, w.path, Qt::ToolTipRole);
    }
    const int at = workflow_->findData(chosen);
    workflow_->setCurrentIndex(at < 0 ? 0 : at);
    workflowChosen();
    // The one chosen is gone (its file was deleted): all of them again.
    if (at < 0 && chosen != 0) reload();
}

void RunList::workflowChosen() {
    const qint64 id = workflow_->currentData().toLongLong();
    const auto w = std::find_if(workflows_.cbegin(), workflows_.cend(), [id](const Workflow& w) { return w.id == id; });
    runWorkflow_->setEnabled(w != workflows_.cend() && w->enabled());
    runWorkflow_->setToolTip(w == workflows_.cend() ? tr("Choose a workflow to run it by hand")
                             : w->enabled()         ? tr("Run %1 by hand, on a branch").arg(w->name)
                                                    : tr("%1 is disabled").arg(w->name));
}

void RunList::chooseWorkflow(qint64 id) {
    const int at = workflow_->findData(id);
    if (at >= 0) workflow_->setCurrentIndex(at);
}

void RunList::reload() {
    if (!session_ || session_->state() != Session::State::Ready) return;
    idleTicks_ = 0;
    const QString branch = scope_->currentData().toString().isEmpty() ? QString() : branch_;
    const int request = ++request_;
    loading_ = true;
    QPointer<RunList> self(this);
    const qint64 workflow = workflow_->currentData().toLongLong();
    session_->runs({}, branch, [self, request](const QList<WorkflowRun>& runs, const Error& error) {
        if (!self || request != self->request_) return;
        self->loading_ = false;
        if (!error.ok()) {
            self->message_->setText(error.message);
            self->message_->show();
            return;
        }
        self->runs_ = runs;
        self->message_->setVisible(runs.isEmpty());
        if (runs.isEmpty()) self->message_->setText(tr("No workflow has run here yet."));
        self->fill();
        const int active = self->activeCount();
        if (active != self->active_) {
            self->active_ = active;
            emit self->activeCountChanged(active);
        }
    }, workflow);
}

void RunList::fill() {
    const qint64 current = currentId();
    const QSignalBlocker block(list_);
    list_->clear();
    const QDateTime t = now();
    for (const WorkflowRun& r : runs_) {
        const QString state = stateOf(r.status, r.conclusion);
        auto* item = new QTreeWidgetItem(list_);
        item->setData(0, kIdRole, r.id);
        item->setText(0, mark(state));
        item->setForeground(0, colour(state));
        item->setToolTip(0, words(state));
        item->setText(1, QStringLiteral("%1 #%2 · %3").arg(r.name).arg(r.number).arg(r.title));
        item->setToolTip(1, r.title);
        item->setText(2, r.branch);
        item->setText(3, eventWords(r.event));
        item->setText(4, r.active() ? duration(r.started, {}, t) : duration(r.started, r.updated, t));
        item->setToolTip(4, QLocale().toString(r.created.toLocalTime(), QLocale::ShortFormat));
        if (!followed_.isEmpty() && r.sha == followed_) {
            for (int c = 0; c < list_->columnCount(); ++c) {
                QFont f = item->font(c);
                f.setBold(true);
                item->setFont(c, f);
            }
        }
        if (r.id == current) list_->setCurrentItem(item);
    }
}

void RunList::select(qint64 id) {
    for (int i = 0; i < list_->topLevelItemCount(); ++i)
        if (list_->topLevelItem(i)->data(0, kIdRole).toLongLong() == id) {
            list_->setCurrentItem(list_->topLevelItem(i));
            return;
        }
}

qint64 RunList::currentId() const {
    const QTreeWidgetItem* item = list_->currentItem();
    return item ? item->data(0, kIdRole).toLongLong() : 0;
}

int RunList::activeCount() const {
    return int(std::count_if(runs_.cbegin(), runs_.cend(), [](const WorkflowRun& r) { return r.active(); }));
}

// RunView ------------------------------------------------------------------------------------

RunView::RunView(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("runView"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    stack_ = new QStackedWidget(this);
    empty_ = new QLabel(tr("Choose a run to see its jobs."), stack_);
    empty_->setAlignment(Qt::AlignCenter);
    stack_->addWidget(empty_);
    auto* page = new QWidget(stack_);
    auto* p = new QVBoxLayout(page);
    p->setContentsMargins(10, 10, 10, 6);
    auto* head = new QHBoxLayout;
    title_ = new QLabel(page);
    title_->setObjectName(QStringLiteral("runTitle"));
    title_->setWordWrap(true);
    title_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    QFont f = title_->font();
    f.setBold(true);
    f.setPointSizeF(f.pointSizeF() * 1.15);
    title_->setFont(f);
    head->addWidget(title_, 1);
    refresh_ = new QToolButton(page);
    refresh_->setText(tr("Refresh"));
    head->addWidget(refresh_);
    // DP-04: what can be done with it.
    // AW-04: an earlier attempt of a run that ran again.
    attemptBox_ = new QComboBox(page);
    attemptBox_->setObjectName(QStringLiteral("runAttemptBox"));
    attemptBox_->setAccessibleName(tr("Attempt"));
    attemptBox_->hide();
    head->addWidget(attemptBox_);
    // AW-02: as the web's "Re-run jobs".
    rerun_ = new QPushButton(tr("&Re-run Jobs"), page);
    rerun_->setObjectName(QStringLiteral("runRerunButton"));
    auto* rerunMenu = new QMenu(rerun_);
    rerunFailed_ = rerunMenu->addAction(tr("Re-run &Failed Jobs"));
    rerunFailed_->setObjectName(QStringLiteral("rerunFailedAction"));
    rerunAll_ = rerunMenu->addAction(tr("Re-run &All Jobs"));
    rerunAll_->setObjectName(QStringLiteral("rerunAllAction"));
    rerunMenu->addSeparator();
    debug_ = rerunMenu->addAction(tr("With &Debug Logging"));
    debug_->setObjectName(QStringLiteral("rerunDebugAction"));
    debug_->setCheckable(true);
    debug_->setToolTip(tr("The runner and the steps write more to the log"));
    rerunMenu->setToolTipsVisible(true);
    rerun_->setMenu(rerunMenu);
    rerun_->hide();
    head->addWidget(rerun_);
    cancel_ = new QPushButton(tr("&Cancel Run"), page);
    cancel_->setObjectName(QStringLiteral("runCancelButton"));
    cancel_->hide();
    head->addWidget(cancel_);
    web_ = new QPushButton(tr("Open on &GitHub"), page);
    web_->setObjectName(QStringLiteral("runWebButton"));
    head->addWidget(web_);
    p->addLayout(head);
    state_ = new QLabel(page);
    state_->setObjectName(QStringLiteral("runState"));
    p->addWidget(state_);
    info_ = new QLabel(page);
    info_->setObjectName(QStringLiteral("runInfo"));
    info_->setWordWrap(true);
    info_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    p->addWidget(info_);
    jobList_ = new QTreeWidget(page);
    jobList_->setObjectName(QStringLiteral("runJobs"));
    jobList_->setColumnCount(3);
    jobList_->setHeaderLabels({tr("Status"), tr("Job and step"), tr("Time")});
    jobList_->setUniformRowHeights(true);
    jobList_->header()->setStretchLastSection(false);
    jobList_->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    for (int c : {0, 2}) jobList_->header()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    jobList_->setAccessibleName(tr("Jobs"));
    // DP-04: the chosen job's log under the jobs.
    split_ = new QSplitter(Qt::Vertical, page);
    split_->setChildrenCollapsible(false);
    split_->addWidget(jobList_);
    auto* logBox = new QWidget(split_);
    auto* l = new QVBoxLayout(logBox);
    l->setContentsMargins(0, 4, 0, 0);
    l->setSpacing(2);
    logTitle_ = new QLabel(logBox);
    logTitle_->setObjectName(QStringLiteral("runLogTitle"));
    l->addWidget(logTitle_);
    log_ = new QPlainTextEdit(logBox);
    log_->setObjectName(QStringLiteral("runLog"));
    log_->setReadOnly(true);
    log_->setLineWrapMode(QPlainTextEdit::NoWrap);
    log_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    log_->setAccessibleName(tr("Job log"));
    l->addWidget(log_, 1);
    split_->addWidget(logBox);
    split_->setStretchFactor(0, 2);
    split_->setStretchFactor(1, 3);
    logBox->hide();
    p->addWidget(split_, 1);
    // DP-02: the environments its commit went to.
    deployLabel_ = new QLabel(tr("Deployments"), page);
    QFont bold = deployLabel_->font();
    bold.setBold(true);
    deployLabel_->setFont(bold);
    p->addWidget(deployLabel_);
    deployList_ = new QTreeWidget(page);
    deployList_->setObjectName(QStringLiteral("runDeployments"));
    deployList_->setColumnCount(4);
    deployList_->setHeaderLabels({tr("Status"), tr("Environment"), tr("Where"), tr("When")});
    deployList_->setRootIsDecorated(false);
    deployList_->setUniformRowHeights(true);
    deployList_->header()->setStretchLastSection(false);
    deployList_->header()->setSectionResizeMode(2, QHeaderView::Stretch);
    for (int c : {0, 1, 3}) deployList_->header()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    deployList_->setAccessibleName(tr("Deployments"));
    deployList_->setMaximumHeight(140);
    p->addWidget(deployList_);
    deployLabel_->hide();
    deployList_->hide();
    stack_->addWidget(page);
    layout->addWidget(stack_);

    timer_ = new QTimer(this);
    timer_->setInterval(5 * 1000);
    connect(timer_, &QTimer::timeout, this, [this] {
        if (lookedAt(this) && run_.active() && !loading()) reload();
    });
    timer_->start();
    connect(refresh_, &QToolButton::clicked, this, &RunView::reload);
    connect(web_, &QPushButton::clicked, this, [this] {
        if (!run_.url.isEmpty()) QDesktopServices::openUrl(QUrl(run_.url));
    });
    connect(deployList_, &QTreeWidget::itemActivated, this, [](QTreeWidgetItem* item) {
        const QString url = item->data(0, kIdRole).toString();
        if (!url.isEmpty()) QDesktopServices::openUrl(QUrl(url));
    });
    connect(jobList_, &QTreeWidget::itemActivated, this, [](QTreeWidgetItem* item) {
        const QString url = item->data(0, kIdRole).toString();
        if (!url.isEmpty()) QDesktopServices::openUrl(QUrl(url));
    });
    connect(jobList_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item) {
        if (!item) return;
        logChosen_ = true;
        showLog(chosenJob());
    });
    connect(rerunFailed_, &QAction::triggered, this, &RunView::rerunFailed);
    connect(rerunAll_, &QAction::triggered, this, &RunView::rerunAll);
    connect(attemptBox_, &QComboBox::activated, this, [this](int index) { showAttempt(attemptBox_->itemData(index).toInt()); });
    jobList_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(jobList_, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint& at) {
        QTreeWidgetItem* item = jobList_->itemAt(at);
        if (!item) return;
        QMenu* menu = jobMenu(item);
        menu->exec(jobList_->viewport()->mapToGlobal(at));
        menu->deleteLater();
    });
    connect(cancel_, &QPushButton::clicked, this, &RunView::cancelRun);
}

qint64 RunView::chosenJob() const {
    const QTreeWidgetItem* item = jobList_->currentItem();
    if (!item) return 0;
    if (item->parent()) item = item->parent();
    return item->data(1, kIdRole).toLongLong();
}

void RunView::showLog(qint64 jobId) {
    logJob_ = jobId;
    const auto job = std::find_if(jobs_.cbegin(), jobs_.cend(), [jobId](const WorkflowJob& j) { return j.id == jobId; });
    // GitHub gives the log once the job is done; a running one is read when it ends.
    if (job != jobs_.cend() && !job->status.isEmpty() && job->status == QLatin1String("completed") && !logs_.contains(jobId) &&
        !logReading_.contains(jobId) && !logErrors_.contains(jobId) && session_) {
        logReading_.insert(jobId);
        const qint64 run = id_;
        QPointer<RunView> self(this);
        session_->jobLog(jobId, [self, run, jobId](const QByteArray& raw, const Error& error) {
            if (!self || self->id_ != run) return;
            self->logReading_.remove(jobId);
            if (error.ok()) self->logs_.insert(jobId, readableLog(raw));
            else self->logErrors_.insert(jobId, error.message);
            if (self->logJob_ == jobId) self->renderLog();
        });
    }
    renderLog();
}

void RunView::renderLog() {
    QWidget* box = log_->parentWidget();
    const auto job = std::find_if(jobs_.cbegin(), jobs_.cend(), [this](const WorkflowJob& j) { return j.id == logJob_; });
    if (logJob_ == 0 || job == jobs_.cend()) {
        box->hide();
        return;
    }
    box->show();
    const QString title = tr("Log of %1").arg(job->name);
    QString text;
    QList<int> errors;
    if (const auto it = logs_.constFind(logJob_); it != logs_.cend()) {
        logTitle_->setText(it->cut ? title + QStringLiteral(" · ") + tr("only its end, it is very long") : title);
        text = it->text;
        errors = it->errorLines;
    } else if (logErrors_.contains(logJob_)) {
        logTitle_->setText(title);
        text = tr("Could not read the log: %1").arg(logErrors_.value(logJob_));
    } else if (job->status != QLatin1String("completed")) {
        logTitle_->setText(title);
        text = tr("The log is here once the job is done.");
    } else {
        logTitle_->setText(title);
        text = tr("Reading the log…");
    }
    if (log_->toPlainText() == text) return;  // keep where the person scrolled to
    log_->setPlainText(text);
    // The errors in red, and the first one in sight.
    QList<QTextEdit::ExtraSelection> marks;
    QColor back = colour(QStringLiteral("failure")).color();
    back.setAlpha(60);
    for (int line : errors) {
        QTextEdit::ExtraSelection mark;
        mark.cursor = QTextCursor(log_->document()->findBlockByNumber(line));
        mark.format.setBackground(back);
        mark.format.setProperty(QTextFormat::FullWidthSelection, true);
        marks << mark;
    }
    log_->setExtraSelections(marks);
    QTextCursor at(log_->document());
    if (!errors.isEmpty()) at = QTextCursor(log_->document()->findBlockByNumber(errors.first()));
    else at.movePosition(QTextCursor::End);
    log_->setTextCursor(at);
    log_->centerCursor();
}

QMenu* RunView::jobMenu(QTreeWidgetItem* item) {
    auto* menu = new QMenu(this);
    QTreeWidgetItem* top = item->parent() ? item->parent() : item;
    const qint64 jobId = top->data(1, kIdRole).toLongLong();
    const QString url = top->data(0, kIdRole).toString();
    const auto job = std::find_if(jobs_.cbegin(), jobs_.cend(), [jobId](const WorkflowJob& j) { return j.id == jobId; });
    QAction* again = menu->addAction(tr("Re-run This Job"));
    again->setObjectName(QStringLiteral("rerunJobAction"));
    // GitHub runs a job again only in the latest attempt, once the run is done.
    again->setEnabled(job != jobs_.cend() && job->status == QLatin1String("completed") && !run_.active() && attempt_ == 0);
    connect(again, &QAction::triggered, this, [this, jobId] { rerunJob(jobId); });
    QAction* web = menu->addAction(tr("Open on GitHub"));
    web->setEnabled(!url.isEmpty());
    connect(web, &QAction::triggered, this, [url] { QDesktopServices::openUrl(QUrl(url)); });
    return menu;
}

void RunView::rerunFailed() { rerun(QStringLiteral("failed"), 0); }
void RunView::rerunAll() { rerun(QStringLiteral("all"), 0); }
void RunView::rerunJob(qint64 jobId) { rerun(QStringLiteral("job"), jobId); }

void RunView::rerun(const QString& kind, qint64 jobId) {
    if (!session_ || id_ == 0) return;
    rerun_->setEnabled(false);
    const qint64 run = id_;
    const bool debug = debug_->isChecked();
    QPointer<RunView> self(this);
    auto done = [self, run, kind](const Error& error) {
        if (!self) return;
        // Enabled again even when another run is shown meanwhile: the button is the same one.
        self->rerun_->setEnabled(true);
        if (!error.ok()) {
            emit self->failed(kind == QLatin1String("job") ? tr("Could not run the job again.")
                              : kind == QLatin1String("all") ? tr("Could not run the jobs again.")
                                                             : tr("Could not run the failed jobs again."),
                              error.message);
            return;
        }
        if (self->id_ != run) return;
        // A new attempt: the latest is shown, and followed.
        self->attempt_ = 0;
        self->logJob_ = 0;
        self->logChosen_ = false;
        self->run_.status = QStringLiteral("queued");
        self->run_.conclusion.clear();
        self->render();
        emit self->restarted(self->run_.sha, self->run_.branch);
        self->reload();
    };
    if (kind == QLatin1String("job")) session_->rerunJob(jobId, done, debug);
    else if (kind == QLatin1String("all")) session_->rerunAll(run, done, debug);
    else session_->rerunFailed(run, done, debug);
}

void RunView::showAttempt(int attempt) {
    if (attempt == latestAttempt_) attempt = 0;
    if (attempt == attempt_) return;
    attempt_ = attempt;
    logJob_ = 0;
    logChosen_ = false;
    jobs_.clear();
    jobList_->clear();
    reload();
}

void RunView::cancelRun() {
    if (!session_ || id_ == 0) return;
    cancel_->setEnabled(false);
    const qint64 run = id_;
    QPointer<RunView> self(this);
    session_->cancelRun(run, [self, run](const Error& error) {
        if (!self) return;
        self->cancel_->setEnabled(true);
        if (!error.ok()) {
            emit self->failed(tr("Could not cancel the run."), error.message);
            return;
        }
        if (self->id_ == run) self->reload();
    });
}

void RunView::setSession(Session* session) {
    session_ = session;
    showRun(0);
}

void RunView::showRun(qint64 id) {
    if (id != id_) {
        run_ = {};
        jobs_.clear();
        jobList_->clear();
        deployments_.clear();
        deployList_->clear();
        deployLabel_->hide();
        deployList_->hide();
        logJob_ = 0;
        logChosen_ = false;
        logs_.clear();
        logErrors_.clear();
        logReading_.clear();
        log_->clear();
        log_->parentWidget()->hide();
        attempt_ = 0;
        latestAttempt_ = 1;
    }
    id_ = id;
    if (id == 0) {
        ++request_;
        loading_ = 0;
        stack_->setCurrentWidget(empty_);
        return;
    }
    stack_->setCurrentIndex(1);
    reload();
}

void RunView::reload() {
    if (!session_ || id_ == 0) return;
    const int request = ++request_;
    loading_ = 2;
    QPointer<RunView> self(this);
    const int attempt = attempt_;
    session_->run(id_, [self, request, attempt](const WorkflowRun& run, const Error& error) {
        if (!self || request != self->request_) return;
        --self->loading_;
        if (!error.ok()) {
            emit self->failed(tr("Could not read the run."), error.message);
            return;
        }
        self->run_ = run;
        if (attempt == 0) self->latestAttempt_ = run.attempt;
        self->render();
        if (run.sha.isEmpty() || !self->session_) return;
        ++self->loading_;
        self->session_->deployments(run.sha, [self, request](const QList<Deployment>& deployments, const Error& error) {
            if (!self || request != self->request_) return;
            --self->loading_;
            if (!error.ok()) return;
            self->deployments_ = deployments;
            self->render();
        });
    });
    session_->jobs(id_, [self, request](const QList<WorkflowJob>& jobs, const Error& error) {
        if (!self || request != self->request_) return;
        --self->loading_;
        if (!error.ok()) return;
        self->jobs_ = jobs;
        self->render();
    }, attempt);
}

void RunView::render() {
    const QDateTime t = now();
    const QString state = stateOf(run_.status, run_.conclusion);
    title_->setText(QStringLiteral("%1 #%2 · %3").arg(run_.name).arg(run_.number).arg(run_.title));
    const QString took = run_.active() ? duration(run_.started, {}, t) : duration(run_.started, run_.updated, t);
    state_->setText(QStringLiteral("%1 %2%3").arg(mark(state), words(state), took.isEmpty() ? QString() : QStringLiteral(" · ") + took));
    QString info = tr("%1 · %2 on %3 · commit %4").arg(eventWords(run_.event), run_.actor, run_.branch, run_.sha.left(7));
    if (run_.attempt > 1) info += QStringLiteral(" · ") + tr("attempt %1").arg(run_.attempt);
    info_->setText(info);

    const QString runState = stateOf(run_.status, run_.conclusion);
    // AW-02: only the latest attempt runs again, once it is done; failed jobs when some did not pass.
    const bool latest = attempt_ == 0;
    rerun_->setVisible(latest && !run_.active() && !run_.status.isEmpty());
    const bool someFailed = runState == QLatin1String("failure") || runState == QLatin1String("cancelled") ||
                            std::any_of(jobs_.cbegin(), jobs_.cend(), [](const WorkflowJob& j) {
                                const QString js = stateOf(j.status, j.conclusion);
                                return js == QLatin1String("failure") || js == QLatin1String("cancelled");
                            });
    rerunFailed_->setEnabled(someFailed);
    cancel_->setVisible(latest && run_.active() && !run_.status.isEmpty());
    // AW-04: the attempts, newest first.
    {
        const QSignalBlocker quiet(attemptBox_);
        attemptBox_->clear();
        for (int a = latestAttempt_; a >= 1; --a)
            attemptBox_->addItem(a == latestAttempt_ ? tr("Attempt %1 (latest)").arg(a) : tr("Attempt %1").arg(a), a);
        attemptBox_->setCurrentIndex(attemptBox_->findData(latest ? latestAttempt_ : attempt_));
        attemptBox_->setVisible(latestAttempt_ > 1);
    }

    // The jobs again, keeping which ones were opened or closed, and the chosen row.
    QTreeWidgetItem* was = jobList_->currentItem();
    const int wasStep = was && was->parent() ? was->parent()->indexOfChild(was) : -1;
    QHash<qint64, bool> expanded;
    for (int i = 0; i < jobList_->topLevelItemCount(); ++i) {
        const QTreeWidgetItem* item = jobList_->topLevelItem(i);
        expanded.insert(item->data(1, kIdRole).toLongLong(), item->isExpanded());
    }
    jobList_->clear();
    for (const WorkflowJob& j : jobs_) {
        const QString js = stateOf(j.status, j.conclusion);
        auto* item = new QTreeWidgetItem(jobList_);
        item->setText(0, mark(js));
        item->setForeground(0, colour(js));
        item->setToolTip(0, words(js));
        item->setText(1, j.name);
        item->setText(2, duration(j.started, j.completed, t));
        item->setData(0, kIdRole, j.url);
        item->setData(1, kIdRole, j.id);
        for (const WorkflowStep& s : j.steps) {
            const QString ss = stateOf(s.status, s.conclusion);
            auto* step = new QTreeWidgetItem(item);
            step->setText(0, mark(ss));
            step->setForeground(0, colour(ss));
            step->setToolTip(0, words(ss));
            step->setText(1, QStringLiteral("%1. %2").arg(s.number).arg(s.name));
            step->setText(2, duration(s.started, s.completed, t));
            step->setData(0, kIdRole, j.url);
        }
        // Open: what is running or went wrong; unless the person chose otherwise.
        const bool open = js == QLatin1String("in_progress") || js == QLatin1String("failure");
        item->setExpanded(expanded.value(j.id, open));
    }
    // Choosing the same row again, quietly.
    {
        const QSignalBlocker quiet(jobList_);
        for (int i = 0; i < jobList_->topLevelItemCount(); ++i) {
            QTreeWidgetItem* item = jobList_->topLevelItem(i);
            if (item->data(1, kIdRole).toLongLong() != logJob_ || logJob_ == 0) continue;
            jobList_->setCurrentItem(wasStep >= 0 && wasStep < item->childCount() ? item->child(wasStep) : item);
        }
    }
    // Nothing chosen yet: the first failed job's log.
    if (!logChosen_ && !run_.active()) {
        const auto bad = std::find_if(jobs_.cbegin(), jobs_.cend(), [](const WorkflowJob& j) {
            return stateOf(j.status, j.conclusion) == QLatin1String("failure");
        });
        if (bad != jobs_.cend() && bad->id != logJob_) {
            for (int i = 0; i < jobList_->topLevelItemCount(); ++i) {
                if (jobList_->topLevelItem(i)->data(1, kIdRole).toLongLong() != bad->id) continue;
                const QSignalBlocker quiet(jobList_);
                jobList_->setCurrentItem(jobList_->topLevelItem(i));
            }
            showLog(bad->id);
        }
    }
    if (logJob_ != 0) showLog(logJob_);

    deployList_->clear();
    for (const Deployment& d : deployments_) {
        const QString ds = deploymentState(d.state);
        auto* item = new QTreeWidgetItem(deployList_);
        item->setText(0, mark(ds));
        item->setForeground(0, colour(ds));
        item->setToolTip(0, d.state == QLatin1String("inactive") ? tr("Replaced by a later deployment") : words(ds));
        item->setText(1, d.environment);
        item->setText(2, d.environmentUrl);
        item->setText(3, QLocale().toString(d.updated.isValid() ? d.updated.toLocalTime() : d.created.toLocalTime(), QLocale::ShortFormat));
        // A double click: the environment, or else its log.
        item->setData(0, kIdRole, d.environmentUrl.isEmpty() ? d.logUrl : d.environmentUrl);
    }
    deployLabel_->setVisible(!deployments_.isEmpty());
    deployList_->setVisible(!deployments_.isEmpty());
}

// RunFollower --------------------------------------------------------------------------------

void RunFollower::setIntervalsForTesting(int poll, int wait, int slowAfter, int giveUpAfter) {
    pollMs = poll;
    waitMs = wait;
    if (slowAfter > 0) slowAfterMs = slowAfter;
    if (giveUpAfter > 0) giveUpAfterMs = giveUpAfter;
}

RunFollower::RunFollower(QObject* parent) : QObject(parent) {
    timer_ = new QTimer(this);
    timer_->setSingleShot(true);
    connect(timer_, &QTimer::timeout, this, &RunFollower::ask);
}

void RunFollower::setSession(Session* session) {
    session_ = session;
    if (!session_) stop();
}

void RunFollower::follow(const QString& sha, const QString& branch) {
    sha_ = sha;
    branch_ = branch;
    runs_.clear();
    deployments_.clear();
    gaveUp_ = false;
    active_ = true;
    since_ = QDateTime::currentMSecsSinceEpoch();
    ++request_;
    emit changed();
    // GitHub starts the runs a few seconds after the push.
    timer_->start(std::min(pollMs, 3000));
}

void RunFollower::stop() {
    timer_->stop();
    ++request_;
    sha_.clear();
    branch_.clear();
    runs_.clear();
    deployments_.clear();
    gaveUp_ = false;
    active_ = false;
    emit changed();
}

bool RunFollower::following() const { return active_; }

void RunFollower::ask() {
    if (!session_ || session_->state() != Session::State::Ready || sha_.isEmpty()) {
        settle(false);
        return;
    }
    const int request = ++request_;
    QPointer<RunFollower> self(this);
    session_->runs(sha_, {}, [self, request](const QList<WorkflowRun>& runs, const Error& error) {
        if (!self || request != self->request_) return;
        if (error.ok()) self->runs_ = runs;
        if (error.unauthorized()) return self->settle(false);
        // DP-02: and where the commit is being deployed (jobs with an environment).
        self->session_->deployments(self->sha_, [self, request](const QList<Deployment>& deployments, const Error& error) {
            if (!self || request != self->request_) return;
            if (error.ok()) {
                // The latest of each environment.
                QList<Deployment> latest;
                for (const Deployment& d : deployments)
                    if (std::none_of(latest.cbegin(), latest.cend(), [&d](const Deployment& l) { return l.environment == d.environment; }))
                        latest << d;
                self->deployments_ = latest;
            }
            const QString overall = self->overall();
            if (self->runs_.isEmpty() && QDateTime::currentMSecsSinceEpoch() - self->since_ > waitMs) {
                self->gaveUp_ = true;
                self->settle(false);
            } else {
                self->settle(overall.isEmpty() || overall == QLatin1String("in_progress"));
            }
        });
    });
}

void RunFollower::settle(bool keepAsking) {
    const qint64 elapsed = QDateTime::currentMSecsSinceEpoch() - since_;
    if (keepAsking && elapsed > giveUpAfterMs) {
        gaveUp_ = true;
        keepAsking = false;
    }
    if (keepAsking) {
        timer_->start(elapsed > slowAfterMs ? pollMs * 6 : pollMs);
        emit changed();
        return;
    }
    const bool was = active_;
    active_ = false;
    emit changed();
    if (was) emit finished();
}

QString RunFollower::overall() const {
    QString runs = overallRuns(runs_);
    if (runs.isEmpty()) return {};
    for (const Deployment& d : deployments_) {
        const QString s = deploymentState(d.state);
        if (s == QLatin1String("queued") || s == QLatin1String("in_progress")) return QStringLiteral("in_progress");
        if (s == QLatin1String("failure") && runs != QLatin1String("in_progress")) runs = QStringLiteral("failure");
    }
    return runs;
}

QString RunFollower::stateKey() const {
    QString key = sha_ + u'|' + QString::number(active_) + QString::number(gaveUp_);
    for (const WorkflowRun& r : runs_)
        key += QStringLiteral("|%1:%2:%3:%4").arg(r.id).arg(r.status, r.conclusion, r.updated.toString(Qt::ISODate));
    for (const Deployment& d : deployments_) key += QStringLiteral("|%1:%2").arg(d.id).arg(d.state);
    return key;
}

QString RunFollower::summary() const {
    if (sha_.isEmpty()) return {};
    const QString where = branch_.isEmpty() ? sha_.left(7) : branch_;
    if (gaveUp_ && runs_.isEmpty()) return tr("No GitHub Actions ran for %1.").arg(where);
    if (gaveUp_ && overall() == QLatin1String("in_progress"))
        return tr("GitHub Actions on %1 still not done; no longer followed (see Actions).").arg(where);
    const QString overall = this->overall();
    if (overall.isEmpty()) return tr("○ Waiting for GitHub Actions on %1…").arg(where);
    // DP-02: each environment, with how its deployment went.
    QString deployed;
    for (const Deployment& d : deployments_) {
        const QString s = deploymentState(d.state);
        if (s == QLatin1String("neutral")) continue;
        deployed += QStringLiteral(" · %1 %2").arg(d.environment, mark(s));
    }
    if (overall == QLatin1String("in_progress")) {
        const int active = int(std::count_if(runs_.cbegin(), runs_.cend(), [](const WorkflowRun& r) { return r.active(); }));
        QDateTime first;
        for (const WorkflowRun& r : runs_)
            if (!first.isValid() || r.started < first) first = r.started;
        return tr("● GitHub Actions on %1: %2 of %3 running · %4").arg(where).arg(active).arg(runs_.size()).arg(duration(first, {}, now())) + deployed;
    }
    if (overall == QLatin1String("success")) return tr("✓ GitHub Actions on %1 passed").arg(where) + deployed;
    if (overall == QLatin1String("cancelled")) return tr("⊘ GitHub Actions on %1 cancelled").arg(where) + deployed;
    QStringList failed;
    for (const WorkflowRun& r : runs_)
        if (stateOf(r.status, r.conclusion) == QLatin1String("failure")) failed << r.name;
    for (const Deployment& d : deployments_)
        if (deploymentState(d.state) == QLatin1String("failure")) failed << d.environment;
    return tr("✗ GitHub Actions on %1 failed: %2").arg(where, failed.join(QStringLiteral(", ")));
}

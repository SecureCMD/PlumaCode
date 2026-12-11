// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/git/PullRequestsView.h"

#include <QAbstractButton>
#include <QComboBox>
#include <QDesktopServices>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRandomGenerator>
#include <QScrollBar>
#include <QShortcut>
#include <QSplitter>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTextBrowser>
#include <QTimer>
#include <QToolButton>
#include <QSet>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

#include <Scintilla.h>

#include <algorithm>

#include "core/GitParse.h"
#include "editor/EditorView.h"
#include "markdown/MdHtml.h"
#include "markdown/MdParser.h"
#include "ui/git/DiffView.h"
#include "ui/git/GitHubDialogs.h"

using namespace plumacode;
using namespace plumacode::github;

namespace {

constexpr int kNumberRole = Qt::UserRole;
constexpr int kShaRole = Qt::UserRole + 1;

QString hex(Rgb rgb) { return QStringLiteral("#%1").arg(rgb & 0xFFFFFF, 6, 16, QChar(u'0')); }

QString checksMark(const QString& overall) {
    if (overall == QLatin1String("success")) return QStringLiteral("✓");
    if (overall == QLatin1String("failure")) return QStringLiteral("✗");
    if (overall == QLatin1String("pending")) return QStringLiteral("●");
    return {};
}

QString checksWords(const QString& overall) {
    if (overall == QLatin1String("success")) return PullRequestList::tr("All checks passed");
    if (overall == QLatin1String("failure")) return PullRequestList::tr("Some checks failed");
    if (overall == QLatin1String("pending")) return PullRequestList::tr("Checks running");
    return {};
}

// A message box named for the tests, asking before something that cannot be undone.
bool confirm(QWidget* parent, const QString& name, const QString& text, const QString& yes) {
    QMessageBox box(QMessageBox::Question, PullRequestView::tr("Pull Request"), text, QMessageBox::Cancel, parent);
    box.setObjectName(name);
    QPushButton* ok = box.addButton(yes, QMessageBox::AcceptRole);
    ok->setObjectName(QStringLiteral("yes"));
    box.setDefaultButton(ok);
    box.exec();
    return box.clickedButton() == ok;
}

}  // namespace

// PullRequestList ----------------------------------------------------------------------------

PullRequestList::PullRequestList(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("pullRequestList"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);
    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(6, 6, 6, 0);
    state_ = new QComboBox(this);
    state_->addItem(tr("Open"), QStringLiteral("open"));
    state_->addItem(tr("Closed"), QStringLiteral("closed"));
    state_->addItem(tr("All"), QStringLiteral("all"));
    state_->setAccessibleName(tr("Which pull requests"));
    bar->addWidget(state_);
    bar->addStretch(1);
    refresh_ = new QToolButton(this);
    refresh_->setText(tr("Refresh"));
    refresh_->setToolTip(tr("Ask GitHub again"));
    bar->addWidget(refresh_);
    new_ = new QPushButton(tr("New Pull Re&quest…"), this);
    new_->setObjectName(QStringLiteral("newPullRequestButton"));
    new_->setToolTip(tr("Open a pull request of the current branch"));
    bar->addWidget(new_);
    layout->addLayout(bar);

    stack_ = new QStackedWidget(this);
    list_ = new QTreeWidget(stack_);
    list_->setObjectName(QStringLiteral("pullRequests"));
    list_->setColumnCount(5);
    list_->setHeaderLabels({tr("Number"), tr("Title"), tr("Author"), tr("Checks"), tr("Comments")});
    list_->setRootIsDecorated(false);
    list_->setUniformRowHeights(true);
    list_->setAlternatingRowColors(true);
    list_->header()->setStretchLastSection(false);
    list_->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    for (int c : {0, 2, 3, 4}) list_->header()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    list_->setAccessibleName(tr("Pull requests"));
    stack_->addWidget(list_);
    signedOut_ = new QWidget(stack_);
    auto* s = new QVBoxLayout(signedOut_);
    auto* why = new QLabel(tr("Sign in to GitHub to see this repository's pull requests, comment on them and open new ones."), signedOut_);
    why->setWordWrap(true);
    why->setAlignment(Qt::AlignCenter);
    s->addStretch(1);
    s->addWidget(why);
    signIn_ = new QPushButton(tr("&Sign In to GitHub…"), signedOut_);
    signIn_->setObjectName(QStringLiteral("signInButton"));
    s->addWidget(signIn_, 0, Qt::AlignCenter);
    s->addStretch(2);
    stack_->addWidget(signedOut_);
    layout->addWidget(stack_, 1);
    message_ = new QLabel(this);
    message_->setObjectName(QStringLiteral("pullRequestsMessage"));
    message_->setWordWrap(true);
    message_->setContentsMargins(6, 0, 6, 6);
    message_->hide();
    layout->addWidget(message_);

    timer_ = new QTimer(this);
    timer_->setInterval(60 * 1000);
    connect(timer_, &QTimer::timeout, this, [this] {
        // Only while it is looked at: in a window in front.
        if (isVisible() && window()->isActiveWindow()) reload();
    });
    timer_->start();
    connect(state_, &QComboBox::currentIndexChanged, this, &PullRequestList::reload);
    connect(refresh_, &QToolButton::clicked, this, &PullRequestList::reload);
    connect(new_, &QPushButton::clicked, this, &PullRequestList::newPullRequested);
    connect(signIn_, &QPushButton::clicked, this, &PullRequestList::signInRequested);
    connect(list_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item) {
        if (item) emit pullChosen(item->data(0, kNumberRole).toInt());
    });
}

void PullRequestList::setSession(Session* session) {
    if (session_) disconnect(session_, nullptr, this, nullptr);
    session_ = session;
    if (session_) connect(session_, &Session::stateChanged, this, &PullRequestList::sessionChanged);
    sessionChanged();
}

void PullRequestList::sessionChanged() {
    const Session::State state = session_ ? session_->state() : Session::State::SignedOut;
    new_->setEnabled(state == Session::State::Ready);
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
        list_->clear();
        return;
    }
    stack_->setCurrentWidget(list_);
    message_->hide();
    reload();
}

void PullRequestList::reload() {
    if (!session_ || session_->state() != Session::State::Ready) return;
    const QString state = state_->currentData().toString();
    const int request = ++request_;
    loading_ = true;
    QPointer<PullRequestList> self(this);
    session_->pulls(state, [self, request, state](const QList<PullRequest>& pulls, const Error& error) {
        if (!self || request != self->request_) return;
        self->loading_ = false;
        if (!error.ok()) {
            self->message_->setText(error.message);
            self->message_->show();
            return;
        }
        self->message_->hide();
        if (state == QLatin1String("open") && self->openCount_ != int(pulls.size())) {
            self->openCount_ = int(pulls.size());
            emit self->openCountChanged(self->openCount_);
        }
        self->fill(pulls);
    });
}

void PullRequestList::fill(const QList<PullRequest>& input) {
    const QString me = session_ ? session_->login() : QString();
    // Those asking for my review, then mine, then the rest; each by when it changed.
    QList<PullRequest> pulls = input;
    // Only the checks of the commits listed are kept.
    QSet<QString> shown;
    for (const PullRequest& p : pulls) shown.insert(p.headSha);
    for (auto it = checks_.begin(); it != checks_.end();) it = shown.contains(it.key()) ? std::next(it) : checks_.erase(it);
    auto rank = [&me](const PullRequest& p) {
        if (!me.isEmpty() && p.requestedReviewers.contains(me)) return 0;
        if (!me.isEmpty() && p.author == me) return 1;
        return 2;
    };
    std::stable_sort(pulls.begin(), pulls.end(), [&](const PullRequest& a, const PullRequest& b) { return rank(a) < rank(b); });
    const int current = currentNumber();
    const QSignalBlocker block(list_);
    list_->clear();
    QTreeWidgetItem* chosen = nullptr;
    int asked = 0;
    for (const PullRequest& p : pulls) {
        QString title = p.title;
        if (p.draft) title = tr("[Draft] %1").arg(title);
        if (!p.isOpen()) title = (p.merged ? tr("[Merged] %1") : tr("[Closed] %1")).arg(title);
        auto* item = new QTreeWidgetItem(list_, {QStringLiteral("#%1").arg(p.number), title, p.author, QString(),
                                                 p.comments + p.reviewComments > 0 ? QString::number(p.comments + p.reviewComments) : QString()});
        item->setData(0, kNumberRole, p.number);
        item->setData(0, kShaRole, p.headSha);
        item->setTextAlignment(4, Qt::AlignRight | Qt::AlignVCenter);
        item->setTextAlignment(3, Qt::AlignCenter);
        QString tip = QStringLiteral("#%1 %2\n").arg(p.number).arg(p.title) + tr("%1 → %2, by %3").arg(p.headRef, p.baseRef, p.author);
        if (!p.labels.isEmpty()) tip += u'\n' + tr("Labels: %1").arg(p.labels.join(QStringLiteral(", ")));
        if (rank(p) == 0) {
            tip += u'\n' + tr("Your review is asked for");
            QFont f = item->font(1);
            f.setBold(true);
            item->setFont(1, f);
        }
        for (int c = 0; c < 5; ++c) item->setToolTip(c, tip);
        if (p.isOpen() && checks_.contains(p.headSha)) setChecks(item, checks_.value(p.headSha));
        if (p.number == current) chosen = item;
        // GH-02: the checks of the open ones (the first ones: each is two requests), and again
        // while they are running (the answers come from GitHub's cache when nothing changed).
        const bool known = checks_.contains(p.headSha) && checks_.value(p.headSha) != QLatin1String("pending");
        if (p.isOpen() && session_ && !known && asked++ < 20) {
            QPointer<PullRequestList> self(this);
            const QString sha = p.headSha;
            session_->checksOf(sha, [self, sha](const QList<CheckRun>& runs) {
                if (!self) return;
                self->checks_.insert(sha, overallChecks(runs));
                for (int i = 0; i < self->list_->topLevelItemCount(); ++i)
                    if (self->list_->topLevelItem(i)->data(0, kShaRole).toString() == sha)
                        self->setChecks(self->list_->topLevelItem(i), self->checks_.value(sha));
            });
        }
    }
    if (chosen) list_->setCurrentItem(chosen);
    if (pulls.isEmpty()) {
        message_->setText(state_->currentData().toString() == QLatin1String("open") ? tr("No open pull requests.") : tr("No pull requests."));
        message_->show();
    }
}

void PullRequestList::setChecks(QTreeWidgetItem* item, const QString& overall) {
    item->setText(3, checksMark(overall));
    item->setToolTip(3, checksWords(overall));
}

void PullRequestList::select(int number) {
    for (int i = 0; i < list_->topLevelItemCount(); ++i)
        if (list_->topLevelItem(i)->data(0, kNumberRole).toInt() == number) {
            list_->setCurrentItem(list_->topLevelItem(i));
            return;
        }
}

int PullRequestList::currentNumber() const {
    return list_->currentItem() ? list_->currentItem()->data(0, kNumberRole).toInt() : 0;
}

// PullRequestView ----------------------------------------------------------------------------

PullRequestView::PullRequestView(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("pullRequestView"));
    nonce_ = QString::number(QRandomGenerator::global()->generate64(), 16);
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    stack_ = new QStackedWidget(this);
    outer->addWidget(stack_);
    empty_ = new QLabel(tr("Choose a pull request."), stack_);
    empty_->setAlignment(Qt::AlignCenter);
    empty_->setWordWrap(true);
    stack_->addWidget(empty_);

    auto* page = new QWidget(stack_);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(8, 8, 8, 4);
    layout->setSpacing(4);
    auto* top = new QHBoxLayout;
    title_ = new QLabel(page);
    title_->setObjectName(QStringLiteral("pullTitle"));
    title_->setWordWrap(true);
    title_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    QFont big = title_->font();
    big.setBold(true);
    if (big.pointSizeF() > 0) big.setPointSizeF(big.pointSizeF() * 1.3);
    title_->setFont(big);
    top->addWidget(title_, 1);
    refresh_ = new QToolButton(page);
    refresh_->setText(tr("Refresh"));
    top->addWidget(refresh_, 0, Qt::AlignTop);
    layout->addLayout(top);
    state_ = new QLabel(page);
    state_->setObjectName(QStringLiteral("pullState"));
    state_->setWordWrap(true);
    state_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(state_);
    checksSummary_ = new QLabel(page);
    layout->addWidget(checksSummary_);
    auto* actions = new QHBoxLayout;
    closeButton_ = new QPushButton(page);
    closeButton_->setObjectName(QStringLiteral("closePullRequest"));
    mergeButton_ = new QPushButton(tr("&Merge…"), page);
    mergeButton_->setObjectName(QStringLiteral("mergePullRequestButton"));
    readyButton_ = new QPushButton(tr("Ready for Re&view"), page);
    readyButton_->setObjectName(QStringLiteral("readyForReview"));
    checkoutButton_ = new QPushButton(tr("Check &Out"), page);
    checkoutButton_->setObjectName(QStringLiteral("checkoutPullRequest"));
    checkoutButton_->setToolTip(tr("Work on its branch here"));
    webButton_ = new QPushButton(tr("Open on &GitHub"), page);
    for (QPushButton* b : {mergeButton_, readyButton_, closeButton_, checkoutButton_, webButton_}) actions->addWidget(b);
    actions->addStretch(1);
    layout->addLayout(actions);

    tabs_ = new QTabWidget(page);
    tabs_->setObjectName(QStringLiteral("pullTabs"));
    // Conversation.
    auto* talk = new QWidget(tabs_);
    auto* t = new QVBoxLayout(talk);
    t->setContentsMargins(0, 4, 0, 0);
    auto* split = new QSplitter(Qt::Vertical, talk);
    conversation_ = new QTextBrowser(split);
    conversation_->setObjectName(QStringLiteral("pullConversation"));
    conversation_->setOpenLinks(false);
    conversation_->setAccessibleName(tr("Conversation"));
    auto* box = new QWidget(split);
    auto* b = new QVBoxLayout(box);
    b->setContentsMargins(0, 0, 0, 0);
    replyBar_ = new QWidget(box);
    auto* rb = new QHBoxLayout(replyBar_);
    rb->setContentsMargins(0, 0, 0, 0);
    replyLabel_ = new QLabel(replyBar_);
    replyLabel_->setObjectName(QStringLiteral("replyLabel"));
    rb->addWidget(replyLabel_, 1);
    auto* cancel = new QToolButton(replyBar_);
    cancel->setText(tr("Cancel"));
    rb->addWidget(cancel);
    replyBar_->hide();
    b->addWidget(replyBar_);
    auto* editStack = new QStackedWidget(box);
    composer_ = new QPlainTextEdit(editStack);
    composer_->setObjectName(QStringLiteral("pullComposer"));
    composer_->setPlaceholderText(tr("Leave a comment (Markdown). %1+Return sends it.")
                                      .arg(QKeySequence(Qt::CTRL).toString(QKeySequence::NativeText).remove(u'+')));
    composer_->setAccessibleName(tr("Comment"));
    preview_ = new QTextBrowser(editStack);
    preview_->setOpenExternalLinks(true);
    editStack->addWidget(composer_);
    editStack->addWidget(preview_);
    b->addWidget(editStack, 1);
    auto* send = new QHBoxLayout;
    previewButton_ = new QPushButton(tr("&Preview"), box);
    previewButton_->setCheckable(true);
    send->addWidget(previewButton_);
    send->addStretch(1);
    closeWithComment_ = new QPushButton(box);
    closeWithComment_->setObjectName(QStringLiteral("closeWithComment"));
    send->addWidget(closeWithComment_);
    commentButton_ = new QPushButton(tr("&Comment"), box);
    commentButton_->setObjectName(QStringLiteral("commentButton"));
    commentButton_->setDefault(true);
    send->addWidget(commentButton_);
    b->addLayout(send);
    split->addWidget(conversation_);
    split->addWidget(box);
    split->setStretchFactor(0, 4);
    split->setStretchFactor(1, 1);
    t->addWidget(split);
    tabs_->addTab(talk, tr("Conversation"));
    // Commits.
    commits_ = new QTreeWidget(tabs_);
    commits_->setObjectName(QStringLiteral("pullCommits"));
    commits_->setHeaderLabels({tr("Commit"), tr("Subject"), tr("Author"), tr("Date")});
    commits_->setRootIsDecorated(false);
    commits_->header()->setStretchLastSection(false);
    commits_->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    tabs_->addTab(commits_, tr("Commits"));
    // Files, with the review being written.
    auto* filesPage = new QWidget(tabs_);
    auto* f = new QVBoxLayout(filesPage);
    f->setContentsMargins(0, 4, 0, 0);
    auto* reviewBar = new QHBoxLayout;
    reviewLabel_ = new QLabel(filesPage);
    reviewLabel_->setObjectName(QStringLiteral("reviewLabel"));
    reviewBar->addWidget(reviewLabel_, 1);
    discardReviewButton_ = new QPushButton(tr("&Discard Review"), filesPage);
    reviewBar->addWidget(discardReviewButton_);
    reviewButton_ = new QPushButton(tr("&Finish Review…"), filesPage);
    reviewButton_->setObjectName(QStringLiteral("finishReview"));
    reviewBar->addWidget(reviewButton_);
    f->addLayout(reviewBar);
    auto* fileSplit = new QSplitter(Qt::Horizontal, filesPage);
    files_ = new QListWidget(fileSplit);
    files_->setObjectName(QStringLiteral("pullFiles"));
    files_->setAccessibleName(tr("Files changed"));
    diff_ = new DiffView(fileSplit);
    fileSplit->addWidget(files_);
    fileSplit->addWidget(diff_);
    fileSplit->setStretchFactor(0, 1);
    fileSplit->setStretchFactor(1, 3);
    f->addWidget(fileSplit, 1);
    tabs_->addTab(filesPage, tr("Files"));
    // Checks.
    checks_ = new QTreeWidget(tabs_);
    checks_->setObjectName(QStringLiteral("pullChecks"));
    checks_->setHeaderLabels({tr("Check"), tr("Result")});
    checks_->setRootIsDecorated(false);
    checks_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tabs_->addTab(checks_, tr("Checks"));
    layout->addWidget(tabs_, 1);
    stack_->addWidget(page);

    connect(refresh_, &QToolButton::clicked, this, &PullRequestView::reload);
    connect(conversation_, &QTextBrowser::anchorClicked, this, &PullRequestView::openLink);
    connect(cancel, &QToolButton::clicked, this, &PullRequestView::cancelReply);
    connect(commentButton_, &QPushButton::clicked, this, &PullRequestView::comment);
    connect(closeButton_, &QPushButton::clicked, this, [this] { setOpen(!detail_.pull.isOpen()); });
    connect(closeWithComment_, &QPushButton::clicked, this, [this] {
        // The comment first, then the change of state, as GitHub's button does.
        const bool open = !detail_.pull.isOpen();
        const QString body = composer_->toPlainText().trimmed();
        if (body.isEmpty() || !session_) return setOpen(open);
        busy(true);
        QPointer<PullRequestView> self(this);
        session_->comment(number_, body, [self, open](const Comment&, const Error& error) {
            if (!self) return;
            if (!error.ok()) {
                self->busy(false);
                emit self->failed(tr("Could not comment."), error.message);
                return;
            }
            self->composer_->clear();
            self->setOpen(open);
        });
    });
    connect(mergeButton_, &QPushButton::clicked, this, &PullRequestView::merge);
    connect(readyButton_, &QPushButton::clicked, this, &PullRequestView::markReady);
    connect(checkoutButton_, &QPushButton::clicked, this, [this] { emit checkoutRequested(detail_.pull); });
    connect(webButton_, &QPushButton::clicked, this, [this] {
        if (!detail_.pull.url.isEmpty()) QDesktopServices::openUrl(QUrl(detail_.pull.url));
    });
    connect(previewButton_, &QPushButton::toggled, this, [this, editStack](bool on) {
        if (on) updatePreview();
        editStack->setCurrentWidget(on ? static_cast<QWidget*>(preview_) : composer_);
    });
    connect(composer_, &QPlainTextEdit::textChanged, this, &PullRequestView::updateHeader);
    auto* send1 = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Return), composer_, nullptr, nullptr, Qt::WidgetShortcut);
    connect(send1, &QShortcut::activated, this, &PullRequestView::comment);
    auto* send2 = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Enter), composer_, nullptr, nullptr, Qt::WidgetShortcut);
    connect(send2, &QShortcut::activated, this, &PullRequestView::comment);
    connect(commits_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item) {
        emit commitRequested(item->data(0, kShaRole).toString());
    });
    connect(checks_, &QTreeWidget::itemActivated, this, [](QTreeWidgetItem* item) {
        const QString url = item->data(0, kShaRole).toString();
        if (!url.isEmpty()) QDesktopServices::openUrl(QUrl(url));
    });
    connect(files_, &QListWidget::currentRowChanged, this, &PullRequestView::showFileRow);
    connect(reviewButton_, &QPushButton::clicked, this, &PullRequestView::finishReview);
    connect(discardReviewButton_, &QPushButton::clicked, this, &PullRequestView::discardReview);
    diff_->menuHook = [this](QMenu* menu, int viewLine) {
        if (!session_ || session_->state() != Session::State::Ready) return;
        auto [first, last] = diff_->selectedLines();
        if (viewLine < first || viewLine > last) first = last = viewLine;
        const QString text = first == last ? tr("Co&mment on This Line…") : tr("Co&mment on These Lines…");
        QAction* a = menu->addAction(text, this, [this, first, last] { addLineComment(first, last); });
        const DiffView::LineInfo info = diff_->lineInfo(viewLine);
        a->setEnabled(info.kind == ' ' || info.kind == '+' || info.kind == '-');
    };
    updateReviewBar();
}

void PullRequestView::setSession(Session* session) {
    session_ = session;
    showPull(0);
}

void PullRequestView::setAppearance(const Theme& theme, const QString& fontFamily, double fontSize) {
    theme_ = theme;
    fontFamily_ = fontFamily;
    fontSize_ = fontSize;
    diff_->setAppearance(theme, fontFamily, fontSize);
    if (number_ > 0) render();
}

void PullRequestView::showPull(int number) {
    if (number != number_) {
        review_.clear();
        cancelReply();
        composer_->clear();
    }
    number_ = number;
    if (number <= 0 || !session_) {
        ++request_;
        loading_ = false;
        stack_->setCurrentWidget(empty_);
        return;
    }
    reload();
}

void PullRequestView::reload() {
    if (number_ <= 0 || !session_ || session_->state() != Session::State::Ready) return;
    const int request = ++request_;
    loading_ = true;
    if (detail_.pull.number != number_) {
        title_->setText(QStringLiteral("#%1").arg(number_));
        state_->setText(tr("Loading…"));
        conversation_->clear();
        stack_->setCurrentIndex(1);
    }
    QPointer<PullRequestView> self(this);
    session_->detail(number_, [self, request](const Session::Detail& detail, const Error& error) {
        if (!self || request != self->request_) return;
        self->loading_ = false;
        if (!error.ok() && detail.pull.number == 0) {
            self->state_->setText(error.message);
            return;
        }
        self->loaded(detail);
        if (!error.ok()) emit self->message(error.message);
    });
}

void PullRequestView::loaded(const Session::Detail& detail) {
    const QString shownFile = files_->currentItem() ? files_->currentItem()->data(Qt::UserRole).toString() : QString();
    const bool same = detail.pull.number == detail_.pull.number;
    detail_ = detail;
    stack_->setCurrentIndex(1);
    render();
    updateHeader();
    // Commits.
    commits_->clear();
    for (const Commit& c : detail_.commits) {
        auto* item = new QTreeWidgetItem(commits_, {c.sha.left(7), c.message.section(u'\n', 0, 0), c.author, when(c.date)});
        item->setData(0, kShaRole, c.sha);
        item->setToolTip(1, c.message);
    }
    tabs_->setTabText(1, tr("Commits (%1)").arg(detail_.commits.size()));
    // Files.
    {
        const QSignalBlocker block(files_);
        files_->clear();
        for (const File& file : detail_.files) {
            QString mark = QStringLiteral("M");
            if (file.status == QLatin1String("added")) mark = QStringLiteral("A");
            else if (file.status == QLatin1String("removed")) mark = QStringLiteral("D");
            else if (file.status == QLatin1String("renamed")) mark = QStringLiteral("R");
            auto* item = new QListWidgetItem(QStringLiteral("%1  %2   +%3 −%4").arg(mark, file.path).arg(file.additions).arg(file.deletions), files_);
            item->setData(Qt::UserRole, file.path);
            item->setToolTip(file.previousPath.isEmpty() ? file.path : tr("%1 (from %2)").arg(file.path, file.previousPath));
        }
    }
    tabs_->setTabText(2, tr("Files (%1)").arg(detail_.files.size()));
    int row = 0;
    if (same)
        for (int i = 0; i < files_->count(); ++i)
            if (files_->item(i)->data(Qt::UserRole).toString() == shownFile) row = i;
    if (files_->count() > 0) {
        files_->setCurrentRow(row);
        showFileRow(row);
    } else {
        diff_->showMessage(QString(), tr("No files changed."));
    }
    // Checks.
    checks_->clear();
    for (const CheckRun& r : detail_.checks) {
        QString result = r.status == QLatin1String("completed") ? r.conclusion : r.status;
        result.replace(u'_', u' ');
        auto* item = new QTreeWidgetItem(checks_, {r.name, result});
        item->setData(0, kShaRole, r.url);
        item->setText(1, checksMark(overallChecks({r})) + u' ' + result);
    }
    tabs_->setTabText(3, tr("Checks (%1)").arg(detail_.checks.size()));
    updateReviewBar();
}

void PullRequestView::updateHeader() {
    const PullRequest& p = detail_.pull;
    if (p.number == 0) return;
    title_->setText(QStringLiteral("%1  #%2").arg(p.title).arg(p.number));
    QString state;
    if (p.merged) state = tr("Merged");
    else if (!p.isOpen()) state = tr("Closed");
    else if (p.draft) state = tr("Draft");
    else state = tr("Open");
    const int commits = std::max(p.commits, int(detail_.commits.size()));
    QString line;
    if (p.merged)
        line = (commits == 1 ? tr("%1 merged 1 commit into %2 from %3") : tr("%1 merged %4 commits into %2 from %3").arg(QStringLiteral("%1"), QStringLiteral("%2"), QStringLiteral("%3"), QString::number(commits))).arg(p.mergedBy.isEmpty() ? p.author : p.mergedBy, p.baseRef, p.headRef);
    else
        line = (commits == 1 ? tr("%1 wants to merge 1 commit into %2 from %3") : tr("%1 wants to merge %4 commits into %2 from %3").arg(QStringLiteral("%1"), QStringLiteral("%2"), QStringLiteral("%3"), QString::number(commits))).arg(p.author, p.baseRef, p.headRef);
    QString extra;
    if (!p.labels.isEmpty()) extra += QStringLiteral(" · ") + tr("Labels: %1").arg(p.labels.join(QStringLiteral(", ")));
    if (!p.requestedReviewers.isEmpty()) extra += QStringLiteral(" · ") + tr("Review asked of %1").arg(p.requestedReviewers.join(QStringLiteral(", ")));
    if (p.isOpen() && (p.mergeable == false || p.mergeableState == QLatin1String("dirty")))
        extra += QStringLiteral(" · ") + tr("Has conflicts with %1").arg(p.baseRef);
    state_->setText(QStringLiteral("<b>%1</b> · %2%3").arg(state.toHtmlEscaped(), line.toHtmlEscaped(), extra.toHtmlEscaped()));
    const QString overall = overallChecks(detail_.checks);
    checksSummary_->setText(overall.isEmpty() ? QString() : checksMark(overall) + u' ' + checksWords(overall));
    checksSummary_->setVisible(!overall.isEmpty());

    const bool ready = session_ && session_->state() == Session::State::Ready;
    const bool hasText = !composer_->toPlainText().trimmed().isEmpty();
    closeButton_->setText(p.isOpen() ? tr("C&lose") : tr("R&eopen"));
    closeButton_->setVisible(!p.merged);
    closeButton_->setEnabled(ready);
    closeWithComment_->setText(p.isOpen() ? tr("Close with Comment") : tr("Reopen with Comment"));
    closeWithComment_->setVisible(!p.merged && hasText && replyTo_ == 0 && editing_ == 0);
    mergeButton_->setVisible(p.isOpen());
    mergeButton_->setEnabled(ready && !p.draft);
    mergeButton_->setToolTip(p.draft ? tr("A draft cannot be merged: mark it ready for review first") : QString());
    readyButton_->setVisible(p.isOpen() && p.draft);
    checkoutButton_->setEnabled(!p.headRef.isEmpty() && !p.merged);
    commentButton_->setEnabled(ready && hasText);
    commentButton_->setText(editing_ ? tr("&Save") : replyTo_ ? tr("&Reply") : tr("&Comment"));
}

QString PullRequestView::when(const QDateTime& time) const {
    if (!time.isValid()) return {};
    return QLocale().toString(time.toLocalTime(), QLocale::ShortFormat);
}

QString PullRequestView::markdown(const QString& text) const {
    if (text.trimmed().isEmpty()) return QStringLiteral("<p><i>%1</i></p>").arg(tr("No description.").toHtmlEscaped());
    plumamd::HtmlOptions options;
    options.tagFilter = true;
    return plumamd::toHtml(plumamd::parse(text), options);
}

QUrl PullRequestView::actionUrl(const QString& action, const QString& id) const {
    return QUrl(QStringLiteral("pr%1:%2/%3").arg(nonce_, action, QString::fromLatin1(QUrl::toPercentEncoding(id))));
}

QString PullRequestView::link(const QString& action, const QString& id, const QString& text) const {
    return QStringLiteral("<a href=\"%1\">%2</a>").arg(actionUrl(action, id).toString(QUrl::FullyEncoded).toHtmlEscaped(), text.toHtmlEscaped());
}

QString PullRequestView::commentHtml(const Comment& c, bool inThread) const {
    const auto& col = theme_.markdown.colors;
    const bool mine = session_ && c.author == session_->login();
    QStringList actions;
    if (c.onCode) actions << link(QStringLiteral("reply"), QString::number(c.id), tr("Reply"));
    else actions << link(QStringLiteral("quote"), QString::number(c.id), tr("Quote"));
    if (mine) {
        actions << link(QStringLiteral("edit"), QString::number(c.id), tr("Edit"));
        actions << link(QStringLiteral("delete"), QString::number(c.id), tr("Delete"));
    }
    if (inThread && c.onCode) actions.removeFirst();  // a thread has its own Reply, at its end
    QString edited;
    if (c.updated.isValid() && c.created.isValid() && c.updated > c.created.addSecs(60)) edited = QStringLiteral(" · ") + tr("edited");
    return QStringLiteral("<table width=\"100%\" cellspacing=\"0\" cellpadding=\"6\" style=\"border: 1px solid %1;\">"
                          "<tr><td style=\"background-color: %2;\"><b>%3</b> <span style=\"color: %4;\">%5%6</span>"
                          "<span style=\"float: right;\">&nbsp;&nbsp;%7</span></td></tr>"
                          "<tr><td>%8</td></tr></table>")
        .arg(hex(col.tableBorder), hex(col.codeBackground), c.author.toHtmlEscaped(), hex(col.marker), when(c.created).toHtmlEscaped(), edited,
             actions.join(QStringLiteral(" · ")), markdown(c.body));
}

QString PullRequestView::entryHtml(const Entry& e) const {
    const auto& col = theme_.markdown.colors;
    const QString muted = hex(col.marker);
    switch (e.kind) {
    case Entry::Kind::Comment: return commentHtml(e.comment, false);
    case Entry::Kind::Review: {
        const Review& r = e.review;
        QString what;
        if (r.state == QLatin1String("APPROVED")) what = tr("✓ %1 approved these changes");
        else if (r.state == QLatin1String("CHANGES_REQUESTED")) what = tr("✗ %1 requested changes");
        else if (r.state == QLatin1String("DISMISSED")) what = tr("%1's review was dismissed");
        else what = tr("%1 reviewed");
        QString html = QStringLiteral("<p><b>%1</b> <span style=\"color: %2;\">%3</span></p>")
                           .arg(what.arg(r.author).toHtmlEscaped(), muted, when(r.submitted).toHtmlEscaped());
        if (!r.body.trimmed().isEmpty())
            html += QStringLiteral("<table width=\"100%\" cellspacing=\"0\" cellpadding=\"6\" style=\"border: 1px solid %1;\"><tr><td>%2</td></tr></table>")
                        .arg(hex(col.tableBorder), markdown(r.body));
        return html;
    }
    case Entry::Kind::Thread: {
        const Thread& t = e.thread;
        const Comment& first = t.comments.first();
        QString place = first.path;
        if (first.line > 0) place += u':' + (first.startLine > 0 && first.startLine < first.line
                                                 ? QStringLiteral("%1–%2").arg(first.startLine).arg(first.line)
                                                 : QString::number(first.line));
        QStringList tags;
        if (t.outdated()) tags << tr("Outdated");
        if (t.resolved) tags << tr("Resolved");
        QString head = QStringLiteral("<b>%1</b>").arg(t.outdated() ? place.toHtmlEscaped()
                                                                   : link(QStringLiteral("file"), first.path + u'#' + QString::number(first.line), place));
        if (!tags.isEmpty()) head += QStringLiteral(" <span style=\"color: %1;\">(%2)</span>").arg(muted, tags.join(QStringLiteral(", ")).toHtmlEscaped());
        // The last lines of the hunk, up to the line commented on.
        QStringList hunk = first.diffHunk.split(u'\n');
        if (hunk.size() > 5) hunk = hunk.mid(hunk.size() - 4);
        else if (!hunk.isEmpty() && hunk.first().startsWith(QLatin1String("@@"))) hunk.removeFirst();
        QString code;
        for (const QString& l : hunk) {
            const QString colour = l.startsWith(u'+') ? hex(theme_.editor.diffAdded) : l.startsWith(u'-') ? hex(theme_.editor.diffDeleted) : hex(col.text);
            code += QStringLiteral("<span style=\"color: %1;\">%2</span><br>").arg(colour, l.toHtmlEscaped().replace(u' ', QStringLiteral("&nbsp;")));
        }
        QString html = QStringLiteral("<table width=\"100%\" cellspacing=\"0\" cellpadding=\"6\" style=\"border: 1px solid %1;\">"
                                      "<tr><td style=\"background-color: %2;\">%3</td></tr>")
                           .arg(hex(col.tableBorder), hex(col.codeBackground), head);
        if (!code.isEmpty() && !t.resolved)
            html += QStringLiteral("<tr><td><tt>%1</tt></td></tr>").arg(code);
        if (!t.resolved) {
            for (const Comment& c : t.comments) html += QStringLiteral("<tr><td>%1</td></tr>").arg(commentHtml(c, true));
        } else {
            html += QStringLiteral("<tr><td style=\"color: %1;\">%2</td></tr>")
                        .arg(muted, (t.comments.size() == 1 ? tr("1 comment, resolved") : tr("%1 comments, resolved").arg(t.comments.size())).toHtmlEscaped());
        }
        QStringList actions;
        actions << link(QStringLiteral("reply"), QString::number(t.comments.last().id), tr("Reply"));
        if (!t.nodeId.isEmpty())
            actions << (t.resolved ? link(QStringLiteral("unresolve"), t.nodeId, tr("Unresolve"))
                                   : link(QStringLiteral("resolve"), t.nodeId, tr("Resolve conversation")));
        html += QStringLiteral("<tr><td>%1</td></tr></table>").arg(actions.join(QStringLiteral(" · ")));
        return html;
    }
    case Entry::Kind::Event: {
        const Event& ev = e.event;
        QString text;
        if (ev.kind == QLatin1String("closed")) text = tr("%1 closed this");
        else if (ev.kind == QLatin1String("reopened")) text = tr("%1 reopened this");
        else if (ev.kind == QLatin1String("merged")) text = tr("%1 merged this");
        else if (ev.kind == QLatin1String("head_ref_force_pushed")) text = tr("%1 force-pushed the branch");
        else if (ev.kind == QLatin1String("ready_for_review")) text = tr("%1 marked this ready for review");
        else if (ev.kind == QLatin1String("convert_to_draft")) text = tr("%1 made this a draft");
        else if (ev.kind == QLatin1String("review_requested")) text = tr("%1 asked %2 for a review");
        else if (ev.kind == QLatin1String("head_ref_deleted")) text = tr("%1 deleted the branch");
        else if (ev.kind == QLatin1String("head_ref_restored")) text = tr("%1 restored the branch");
        else if (ev.kind == QLatin1String("renamed")) text = tr("%1 changed the title to %2");
        else text = ev.kind;
        text = text.arg(ev.actor);
        if (text.contains(QLatin1String("%2"))) text = text.arg(ev.detail);
        return QStringLiteral("<p style=\"color: %1;\">● %2 · %3</p>").arg(muted, text.toHtmlEscaped(), when(ev.when).toHtmlEscaped());
    }
    case Entry::Kind::Commits: {
        QStringList authors;
        for (const Commit& c : e.commits)
            if (!authors.contains(c.author)) authors << c.author;
        QString html = QStringLiteral("<p style=\"color: %1;\">%2</p><p>")
                           .arg(muted, (e.commits.size() == 1 ? tr("%1 added a commit").arg(authors.join(QStringLiteral(", "))) : tr("%1 added %2 commits").arg(authors.join(QStringLiteral(", "))).arg(e.commits.size())).toHtmlEscaped());
        for (const Commit& c : e.commits)
            html += QStringLiteral("<tt>%1</tt> %2<br>").arg(link(QStringLiteral("commit"), c.sha, c.sha.left(7)), c.message.section(u'\n', 0, 0).toHtmlEscaped());
        return html + QStringLiteral("</p>");
    }
    }
    return {};
}

void PullRequestView::render() {
    const auto& col = theme_.markdown.colors;
    const PullRequest& p = detail_.pull;
    QString html = QStringLiteral("<html><head><style>a { color: %1; } pre, code, tt { background-color: %2; }"
                                  " blockquote { color: %3; } table { margin-bottom: 10px; }</style></head>"
                                  "<body style=\"background-color: %4; color: %5;\">")
                       .arg(hex(col.link), hex(col.codeBackground), hex(col.quoteText), hex(col.background), hex(col.text));
    Comment description;
    description.author = p.author;
    description.body = p.body;
    description.created = p.created;
    html += QStringLiteral("<table width=\"100%\" cellspacing=\"0\" cellpadding=\"6\" style=\"border: 1px solid %1;\">"
                           "<tr><td style=\"background-color: %2;\"><b>%3</b> <span style=\"color: %4;\">%5</span></td></tr>"
                           "<tr><td>%6</td></tr></table>")
                .arg(hex(col.tableBorder), hex(col.codeBackground), p.author.toHtmlEscaped(), hex(col.marker),
                     tr("opened this · %1").arg(when(p.created)).toHtmlEscaped(), markdown(p.body));
    for (const Entry& e : detail_.conversation) html += entryHtml(e);
    html += QStringLiteral("</body></html>");
    const int scroll = conversation_->verticalScrollBar() ? conversation_->verticalScrollBar()->value() : 0;
    conversation_->setHtml(html);
    QPalette pal = conversation_->palette();
    pal.setColor(QPalette::Base, QColor::fromRgb(col.background));
    pal.setColor(QPalette::Text, QColor::fromRgb(col.text));
    conversation_->setPalette(pal);
    if (conversation_->verticalScrollBar()) conversation_->verticalScrollBar()->setValue(scroll);
}

void PullRequestView::updatePreview() {
    const auto& col = theme_.markdown.colors;
    preview_->setHtml(QStringLiteral("<html><body style=\"background-color: %1; color: %2;\">%3</body></html>")
                          .arg(hex(col.background), hex(col.text), markdown(composer_->toPlainText())));
}

const Comment* PullRequestView::findComment(qint64 id) const {
    for (const Comment& c : detail_.comments)
        if (c.id == id) return &c;
    for (const Thread& t : detail_.threads)
        for (const Comment& c : t.comments)
            if (c.id == id) return &c;
    return nullptr;
}

void PullRequestView::openLink(const QUrl& url) {
    if (url.scheme() != QStringLiteral("pr") + nonce_) {
        if (url.scheme() == QLatin1String("https") || url.scheme() == QLatin1String("http") || url.scheme() == QLatin1String("mailto"))
            QDesktopServices::openUrl(url);
        return;
    }
    const QString path = url.path(QUrl::FullyEncoded);
    const QString action = path.section(u'/', 0, 0);
    const QString id = QUrl::fromPercentEncoding(path.section(u'/', 1).toUtf8());
    if (action == QLatin1String("reply")) replyTo(id.toLongLong());
    else if (action == QLatin1String("edit")) editComment(id.toLongLong());
    else if (action == QLatin1String("delete")) deleteComment(id.toLongLong());
    else if (action == QLatin1String("resolve")) resolveThread(id, true);
    else if (action == QLatin1String("unresolve")) resolveThread(id, false);
    else if (action == QLatin1String("commit")) emit commitRequested(id);
    else if (action == QLatin1String("file")) showFile(id.section(u'#', 0, -2), id.section(u'#', -1).toInt());
    else if (action == QLatin1String("quote")) {
        if (const Comment* c = findComment(id.toLongLong())) {
            QString quoted;
            for (const QString& line : c->body.split(u'\n')) quoted += QStringLiteral("> ") + line + u'\n';
            composer_->setPlainText(composer_->toPlainText() + quoted + u'\n');
            composer_->moveCursor(QTextCursor::End);
            composer_->setFocus();
        }
    }
}

void PullRequestView::busy(bool on) {
    for (QWidget* w : {static_cast<QWidget*>(commentButton_), static_cast<QWidget*>(closeButton_), static_cast<QWidget*>(closeWithComment_),
                       static_cast<QWidget*>(mergeButton_), static_cast<QWidget*>(reviewButton_), static_cast<QWidget*>(readyButton_)})
        w->setEnabled(!on);
    if (!on) {
        updateHeader();
        updateReviewBar();
    }
}

void PullRequestView::comment() {
    const QString body = composer_->toPlainText().trimmed();
    if (body.isEmpty() || !session_ || number_ <= 0 || detail_.pull.number == 0) return;
    busy(true);
    QPointer<PullRequestView> self(this);
    const int number = number_;
    auto done = [self, number](const Comment&, const Error& error) {
        if (!self) return;
        self->busy(false);
        if (!error.ok()) {
            emit self->failed(tr("Could not send the comment."), error.message);
            return;
        }
        emit self->changed(number);
        // Another pull request may be shown by now, with its own draft in the composer.
        if (self->number_ != number) return;
        self->composer_->clear();
        self->previewButton_->setChecked(false);
        self->cancelReply();
        self->reload();
    };
    if (editing_) {
        if (const Comment* c = findComment(editing_)) session_->editComment(*c, body, done);
        else busy(false);
    } else if (replyTo_) {
        session_->reply(number_, replyTo_, body, done);
    } else {
        session_->comment(number_, body, done);
    }
}

void PullRequestView::replyTo(qint64 commentId) {
    const Comment* c = findComment(commentId);
    if (!c) return;
    editing_ = 0;
    // A reply goes to the thread's first comment (GitHub takes any, but says so).
    qint64 root = commentId;
    for (const Thread& t : detail_.threads)
        for (const Comment& tc : t.comments)
            if (tc.id == commentId) root = t.comments.first().id;
    replyTo_ = root;
    replyLabel_->setText(tr("Replying on %1").arg(c->path + (c->line > 0 ? u':' + QString::number(c->line) : QString())));
    replyBar_->show();
    tabs_->setCurrentIndex(0);
    composer_->setFocus();
    updateHeader();
}

void PullRequestView::editComment(qint64 commentId) {
    const Comment* c = findComment(commentId);
    if (!c) return;
    replyTo_ = 0;
    editing_ = commentId;
    replyLabel_->setText(tr("Changing your comment"));
    replyBar_->show();
    composer_->setPlainText(c->body);
    composer_->setFocus();
    updateHeader();
}

void PullRequestView::cancelReply() {
    if (editing_) composer_->clear();
    replyTo_ = 0;
    editing_ = 0;
    replyBar_->hide();
    updateHeader();
}

void PullRequestView::deleteComment(qint64 commentId) {
    const Comment* c = findComment(commentId);
    if (!c || !session_) return;
    // A copy: the question waits in its own event loop, where a reload may replace detail_ (and
    // the session may go, if the remote changes).
    const Comment copy = *c;
    if (!confirm(this, QStringLiteral("deleteComment"), tr("Delete this comment of yours? It cannot be undone."), tr("Delete"))) return;
    if (!session_) return;
    QPointer<PullRequestView> self(this);
    const int number = number_;
    session_->deleteComment(copy, [self, number](const Error& error) {
        if (!self) return;
        if (!error.ok()) {
            emit self->failed(tr("Could not delete the comment."), error.message);
            return;
        }
        self->reload();
        emit self->changed(number);
    });
}

void PullRequestView::setOpen(bool open) {
    if (!session_ || number_ <= 0) return;
    busy(true);
    QPointer<PullRequestView> self(this);
    const int number = number_;
    session_->setOpen(number_, open, [self, open, number](const PullRequest&, const Error& error) {
        if (!self) return;
        self->busy(false);
        if (!error.ok()) {
            emit self->failed(open ? tr("Could not reopen the pull request.") : tr("Could not close the pull request."), error.message);
            return;
        }
        emit self->message(open ? tr("Pull request #%1 reopened.").arg(number) : tr("Pull request #%1 closed.").arg(number));
        self->reload();
        emit self->changed(number);
    });
}

// GH-07 --------------------------------------------------------------------------------------

void PullRequestView::showFileRow(int row) {
    if (row < 0 || row >= files_->count()) return;
    const QString path = files_->item(row)->data(Qt::UserRole).toString();
    for (const File& file : detail_.files) {
        if (file.path != path) continue;
        if (file.patch.isEmpty()) {
            diff_->showMessage(path, file.status == QLatin1String("renamed") && file.additions + file.deletions == 0
                                         ? tr("Renamed from %1, with no other changes.").arg(file.previousPath)
                                         : tr("GitHub does not show this file's changes (a binary file, or too big)."));
        } else {
            diff_->showDiff(path, gitparse::parseDiff(unifiedDiff(file)), false);
        }
        break;
    }
    updateFileNotes();
}

void PullRequestView::showFile(const QString& path, int line) {
    for (int i = 0; i < files_->count(); ++i) {
        if (files_->item(i)->data(Qt::UserRole).toString() != path) continue;
        tabs_->setCurrentIndex(2);
        files_->setCurrentRow(i);
        if (line > 0) {
            const int at = diff_->viewLineOf(true, line);
            if (at >= 0) {
                diff_->editor()->send(SCI_GOTOLINE, at);
                diff_->editor()->send(SCI_SCROLLCARET);
            }
        }
        return;
    }
    emit message(tr("%1 is not among the files of this pull request now.").arg(path));
}

void PullRequestView::updateFileNotes() {
    const QString path = diff_->path();
    QList<std::pair<int, QString>> notes;
    for (const Thread& t : detail_.threads) {
        const Comment& first = t.comments.first();
        if (first.path != path || first.line <= 0) continue;
        const int at = diff_->viewLineOf(first.side != QLatin1String("LEFT"), first.line);
        if (at < 0) continue;
        QStringList lines;
        if (t.resolved) lines << (t.comments.size() == 1 ? tr("✓ Resolved (1 comment)") : tr("✓ Resolved (%1 comments)").arg(t.comments.size()));
        else
            for (const Comment& c : t.comments) lines << QStringLiteral("💬 %1: %2").arg(c.author, c.body.trimmed());
        notes << std::pair{at, lines.join(u'\n')};
    }
    for (const Session::DraftComment& d : review_) {
        if (d.path != path) continue;
        const int at = diff_->viewLineOf(d.side != QLatin1String("LEFT"), d.line);
        if (at >= 0) notes << std::pair{at, tr("✎ In your review: %1").arg(d.body)};
    }
    diff_->setNotes(notes);
}

void PullRequestView::updateReviewBar() {
    const bool open = detail_.pull.number > 0 && detail_.pull.isOpen();
    reviewLabel_->setText(review_.isEmpty() ? tr("Right-click a line to comment on it.")
                                            : (review_.size() == 1 ? tr("1 comment in your review, not sent yet.") : tr("%1 comments in your review, not sent yet.").arg(review_.size())));
    discardReviewButton_->setVisible(!review_.isEmpty());
    reviewButton_->setEnabled(open && session_ && session_->state() == Session::State::Ready);
    tabs_->setTabText(2, review_.isEmpty() ? tr("Files (%1)").arg(detail_.files.size())
                                           : tr("Files (%1) · review: %2").arg(detail_.files.size()).arg(review_.size()));
}

void PullRequestView::addLineComment(int firstViewLine, int lastViewLine) {
    if (!session_ || detail_.pull.number == 0) return;
    // The lines that can take a comment: of one side (the new version, or only removed lines:
    // the old one).
    bool allRemoved = true;
    bool any = false;
    for (int l = firstViewLine; l <= lastViewLine; ++l) {
        const DiffView::LineInfo info = diff_->lineInfo(l);
        if (info.kind != ' ' && info.kind != '+' && info.kind != '-') continue;
        any = true;
        if (info.kind != '-') allRemoved = false;
    }
    if (!any) return;
    int start = 0;
    int end = 0;
    QStringList quoted;
    const QList<QByteArray> text = diff_->text().split('\n');
    for (int l = firstViewLine; l <= lastViewLine; ++l) {
        const DiffView::LineInfo info = diff_->lineInfo(l);
        const int number = allRemoved ? info.oldLine : (info.kind == '-' ? 0 : info.newLine);
        if (number <= 0) continue;
        if (start == 0) start = number;
        end = number;
        quoted << QString::fromUtf8(text.value(l));
    }
    if (end == 0) return;
    Session::DraftComment draft;
    draft.path = diff_->path();
    draft.side = allRemoved ? QStringLiteral("LEFT") : QStringLiteral("RIGHT");
    draft.line = end;
    draft.startLine = start < end ? start : 0;
    const QString where = draft.path + u':' + (draft.startLine ? QStringLiteral("%1–%2").arg(start).arg(end) : QString::number(end));
    LineCommentDialog dialog(where, quoted.join(u'\n'), this);
    // The dialog waits in its own event loop: the session may go meanwhile (the remote changed).
    if (dialog.exec() != QDialog::Accepted || !session_) return;
    draft.body = dialog.body();
    if (!dialog.now()) {
        review_ << draft;
        updateReviewBar();
        updateFileNotes();
        return;
    }
    QPointer<PullRequestView> self(this);
    const int number = number_;
    session_->submitReview(number_, detail_.pull.headSha, QStringLiteral("COMMENT"), {}, {draft}, [self, number](const Error& error) {
        if (!self) return;
        if (!error.ok()) {
            emit self->failed(tr("Could not send the comment."), error.message);
            return;
        }
        self->reload();
        emit self->changed(number);
    });
}

void PullRequestView::finishReview() {
    if (!session_ || detail_.pull.number == 0) return;
    SubmitReviewDialog dialog(int(review_.size()), detail_.pull.author == session_->login(), this);
    if (dialog.exec() != QDialog::Accepted || !session_) return;
    busy(true);
    QPointer<PullRequestView> self(this);
    const int number = number_;
    session_->submitReview(number_, detail_.pull.headSha, dialog.verdict(), dialog.body(), review_, [self, number](const Error& error) {
        if (!self) return;
        self->busy(false);
        if (!error.ok()) {
            emit self->failed(tr("Could not send the review."), error.message);
            return;
        }
        self->review_.clear();
        emit self->message(tr("Review of #%1 sent.").arg(number));
        self->reload();
        emit self->changed(number);
    });
}

void PullRequestView::discardReview() {
    if (review_.isEmpty()) return;
    if (!confirm(this, QStringLiteral("discardReview"), (review_.size() == 1 ? tr("Throw away the comment of your review, not sent yet?") : tr("Throw away the %1 comments of your review, not sent yet?").arg(review_.size())),
                 tr("Discard")))
        return;
    review_.clear();
    updateReviewBar();
    updateFileNotes();
}

void PullRequestView::resolveThread(const QString& threadId, bool resolve) {
    if (!session_) return;
    QPointer<PullRequestView> self(this);
    session_->resolveThread(threadId, resolve, [self, resolve](const Error& error) {
        if (!self) return;
        if (!error.ok()) {
            emit self->failed(resolve ? tr("Could not resolve the conversation.") : tr("Could not unresolve the conversation."), error.message);
            return;
        }
        self->reload();
    });
}

// GH-08 --------------------------------------------------------------------------------------

void PullRequestView::merge() {
    if (!session_ || detail_.pull.number == 0) return;
    busy(true);
    QPointer<PullRequestView> self(this);
    session_->repoInfo([self](const Session::RepoInfo& info, const Error& error) {
        if (!self) return;
        self->busy(false);
        if (!error.ok()) {
            emit self->failed(tr("Could not merge."), error.message);
            return;
        }
        const PullRequest pull = self->detail_.pull;
        const bool here = pull.headRepo.isEmpty() || pull.headRepo.compare(self->session_->repo().fullName(), Qt::CaseInsensitive) == 0;
        MergePullRequestDialog dialog(pull, info, here, self);
        if (dialog.exec() != QDialog::Accepted || !self || !self->session_) return;
        const bool deleteBranch = dialog.deleteBranch() && !info.deleteBranchOnMerge;
        self->busy(true);
        self->session_->merge(pull.number, dialog.method(), dialog.commitTitle(), dialog.commitMessage(), pull.headSha,
                              [self, pull, deleteBranch](const QString& mergeSha, const Error& error) {
                                  if (!self) return;
                                  self->busy(false);
                                  if (!error.ok()) {
                                      emit self->failed(tr("Could not merge."), error.message);
                                      return;
                                  }
                                  emit self->message(tr("Pull request #%1 merged.").arg(pull.number));
                                  if (!mergeSha.isEmpty()) emit self->merged(mergeSha, pull.baseRef);
                                  auto after = [self, pull] {
                                      if (!self) return;
                                      self->reload();
                                      emit self->changed(pull.number);
                                  };
                                  if (!deleteBranch || !self->session_) return after();
                                  self->session_->deleteBranch(pull.headRef, [self, pull, after](const Error& error) {
                                      if (self && !error.ok())
                                          emit self->failed(tr("Merged, but the branch %1 could not be deleted.").arg(pull.headRef), error.message);
                                      after();
                                  });
                              });
    });
}

void PullRequestView::markReady() {
    if (!session_ || detail_.pull.nodeId.isEmpty()) return;
    busy(true);
    QPointer<PullRequestView> self(this);
    const int number = number_;
    session_->markReady(detail_.pull.nodeId, [self, number](const Error& error) {
        if (!self) return;
        self->busy(false);
        if (!error.ok()) {
            emit self->failed(tr("Could not mark it ready for review."), error.message);
            return;
        }
        self->reload();
        emit self->changed(number);
    });
}

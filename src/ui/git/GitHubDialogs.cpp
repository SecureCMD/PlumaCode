// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/git/GitHubDialogs.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QUrl>
#include <QVBoxLayout>

#include "github/GitHubAccount.h"

using namespace plumacode;
using namespace plumacode::github;

namespace {

QStringList names(const QString& text) {
    QStringList out;
    for (QString n : text.split(QRegularExpression(QStringLiteral("[,\\s]+")), Qt::SkipEmptyParts)) {
        if (n.startsWith(u'@')) n.remove(0, 1);
        if (!n.isEmpty() && !out.contains(n)) out << n;
    }
    return out;
}

}  // namespace

// GitHubSignInDialog -------------------------------------------------------------------------

GitHubSignInDialog::GitHubSignInDialog(Session* session, QWidget* parent) : QDialog(parent), session_(session) {
    setObjectName(QStringLiteral("githubSignIn"));
    setWindowTitle(tr("Sign In to GitHub"));
    const QString host = session ? session->repo().host : QStringLiteral("github.com");
    auto* layout = new QVBoxLayout(this);
    auto* intro = new QLabel(tr("PlumaCode did not find a GitHub account for %1: neither the GitHub CLI (gh) nor git's "
                                "credential helper has one. Sign in to see and work with the pull requests.")
                                 .arg(host),
                             this);
    intro->setWordWrap(true);
    layout->addWidget(intro);

    if (!account::clientId().isEmpty()) {
        auto* box = new QGroupBox(tr("With the browser"), this);
        auto* b = new QVBoxLayout(box);
        browser_ = new QPushButton(tr("Sign In with the &Browser…"), box);
        browser_->setObjectName(QStringLiteral("signInBrowser"));
        b->addWidget(browser_);
        code_ = new QLabel(box);
        code_->setObjectName(QStringLiteral("signInCode"));
        code_->setTextInteractionFlags(Qt::TextSelectableByMouse);
        code_->setWordWrap(true);
        code_->hide();
        b->addWidget(code_);
        layout->addWidget(box);
        connect(browser_, &QPushButton::clicked, this, &GitHubSignInDialog::startBrowser);
    }

    auto* tokenBox = new QGroupBox(tr("With a token"), this);
    auto* t = new QVBoxLayout(tokenBox);
    auto* how = new QLabel(tr("<a href=\"%1\">Make a token on GitHub</a> (classic, with the \"repo\" scope) and paste it here.")
                               .arg(account::newTokenUrl(host)),
                           tokenBox);
    how->setOpenExternalLinks(true);
    how->setWordWrap(true);
    t->addWidget(how);
    auto* row = new QHBoxLayout;
    token_ = new QLineEdit(tokenBox);
    token_->setObjectName(QStringLiteral("signInToken"));
    token_->setEchoMode(QLineEdit::Password);
    token_->setPlaceholderText(tr("ghp_…"));
    token_->setAccessibleName(tr("Token"));
    row->addWidget(token_, 1);
    useToken_ = new QPushButton(tr("&Use Token"), tokenBox);
    useToken_->setObjectName(QStringLiteral("signInUseToken"));
    useToken_->setEnabled(false);
    row->addWidget(useToken_);
    t->addLayout(row);
    layout->addWidget(tokenBox);

    keep_ = new QCheckBox(tr("&Keep it in the system's credential store (through git), for the next times"), this);
    keep_->setChecked(true);
    layout->addWidget(keep_);
    error_ = new QLabel(this);
    error_->setObjectName(QStringLiteral("signInError"));
    error_->setWordWrap(true);
    error_->hide();
    layout->addWidget(error_);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    layout->addWidget(buttons);

    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(token_, &QLineEdit::textChanged, this, [this](const QString& text) { useToken_->setEnabled(!text.trimmed().isEmpty()); });
    connect(token_, &QLineEdit::returnPressed, useToken_, &QPushButton::click);
    connect(useToken_, &QPushButton::clicked, this, [this] { tryToken(token_->text().trimmed()); });
    connect(this, &QDialog::finished, this, [this] {
        if (flow_) flow_->cancel();
    });
}

void GitHubSignInDialog::startBrowser() {
    if (!session_) return;
    if (flow_) flow_->deleteLater();
    flow_ = new account::DeviceFlow(session_->repo().host, this);
    browser_->setEnabled(false);
    error_->hide();
    code_->setText(tr("Asking GitHub for a code…"));
    code_->show();
    connect(flow_, &account::DeviceFlow::codeReady, this, [this](const QString& userCode, const QString& url) {
        code_->setText(tr("Enter this code at %1 (it is copied):<br><b style=\"font-size: x-large\">%2</b><br>Waiting for GitHub…")
                           .arg(url.toHtmlEscaped(), userCode.toHtmlEscaped()));
        code_->setTextFormat(Qt::RichText);
        QApplication::clipboard()->setText(userCode);
        QDesktopServices::openUrl(QUrl(url));
    });
    connect(flow_, &account::DeviceFlow::succeeded, this, [this](const QString& token) { tryToken(token); });
    connect(flow_, &account::DeviceFlow::failed, this, [this](const QString& message) {
        browser_->setEnabled(true);
        code_->hide();
        error_->setText(message);
        error_->show();
    });
    flow_->start();
}

void GitHubSignInDialog::tryToken(const QString& token) {
    if (!session_ || token.isEmpty()) return;
    useToken_->setEnabled(false);
    error_->setText(tr("Checking it with GitHub…"));
    error_->show();
    QPointer<GitHubSignInDialog> self(this);
    session_->useToken(token, keep_->isChecked(), [self](const Error& error, bool kept) {
        if (!self) return;
        if (!error.ok()) {
            self->useToken_->setEnabled(true);
            self->error_->setText(error.message);
            if (self->browser_) self->browser_->setEnabled(true);
            return;
        }
        self->setProperty("kept", kept);
        self->accept();
    });
}

// NewPullRequestDialog -----------------------------------------------------------------------

NewPullRequestDialog::NewPullRequestDialog(const QString& head, const QStringList& bases, const QString& base, const QString& title,
                                           const QString& body, const QString& note, QWidget* parent)
    : QDialog(parent), head_(head) {
    setObjectName(QStringLiteral("newPullRequest"));
    setWindowTitle(tr("New Pull Request"));
    resize(640, 520);
    auto* layout = new QVBoxLayout(this);
    auto* form = new QFormLayout;
    auto* from = new QLabel(head.toHtmlEscaped(), this);
    from->setTextInteractionFlags(Qt::TextSelectableByMouse);
    form->addRow(tr("From:"), from);
    base_ = new QComboBox(this);
    base_->setEditable(true);
    base_->addItems(bases);
    base_->setCurrentText(base);
    form->addRow(tr("&Into:"), base_);
    title_ = new QLineEdit(title, this);
    form->addRow(tr("&Title:"), title_);
    layout->addLayout(form);
    body_ = new QPlainTextEdit(body, this);
    body_->setPlaceholderText(tr("Description (Markdown)"));
    body_->setAccessibleName(tr("Description"));
    layout->addWidget(body_, 1);
    auto* more = new QFormLayout;
    reviewers_ = new QLineEdit(this);
    reviewers_->setPlaceholderText(tr("user, other-user"));
    more->addRow(tr("&Reviewers:"), reviewers_);
    labels_ = new QLineEdit(this);
    labels_->setPlaceholderText(tr("bug, enhancement"));
    more->addRow(tr("&Labels:"), labels_);
    layout->addLayout(more);
    draft_ = new QCheckBox(tr("&Draft (not ready for review yet)"), this);
    layout->addWidget(draft_);
    if (!note.isEmpty()) {
        auto* n = new QLabel(note, this);
        n->setWordWrap(true);
        layout->addWidget(n);
    }
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    QPushButton* create = buttons->addButton(tr("&Create Pull Request"), QDialogButtonBox::AcceptRole);
    create->setObjectName(QStringLiteral("createPullRequest"));
    create->setDefault(true);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto check = [this, create] {
        create->setEnabled(!title_->text().trimmed().isEmpty() && !base_->currentText().trimmed().isEmpty() &&
                           base_->currentText().trimmed() != head_);
    };
    connect(title_, &QLineEdit::textChanged, this, check);
    connect(base_, &QComboBox::currentTextChanged, this, check);
    check();
    title_->setFocus();
    title_->selectAll();
}

Session::NewPull NewPullRequestDialog::pull() const {
    Session::NewPull p;
    p.head = head_;
    p.base = base_->currentText().trimmed();
    p.title = title_->text().trimmed();
    p.body = body_->toPlainText();
    p.draft = draft_->isChecked();
    p.reviewers = names(reviewers_->text());
    p.labels = names(labels_->text());
    return p;
}

// MergePullRequestDialog ---------------------------------------------------------------------

MergePullRequestDialog::MergePullRequestDialog(const PullRequest& pull, const Session::RepoInfo& info, bool branchHere, QWidget* parent) : QDialog(parent) {
    setObjectName(QStringLiteral("mergePullRequest"));
    setWindowTitle(tr("Merge Pull Request #%1").arg(pull.number));
    resize(560, 360);
    mergeTitle_ = tr("Merge pull request #%1 from %2").arg(pull.number).arg(pull.headRepo.section(u'/', 0, 0) + u'/' + pull.headRef);
    squashTitle_ = QStringLiteral("%1 (#%2)").arg(pull.title).arg(pull.number);
    auto* layout = new QVBoxLayout(this);
    auto* form = new QFormLayout;
    method_ = new QComboBox(this);
    if (info.allowMerge) method_->addItem(tr("Create a merge commit"), QStringLiteral("merge"));
    if (info.allowSquash) method_->addItem(tr("Squash and merge"), QStringLiteral("squash"));
    if (info.allowRebase) method_->addItem(tr("Rebase and merge"), QStringLiteral("rebase"));
    form->addRow(tr("&How:"), method_);
    title_ = new QLineEdit(this);
    titleLabel_ = new QLabel(tr("&Title:"), this);
    titleLabel_->setBuddy(title_);
    form->addRow(titleLabel_, title_);
    layout->addLayout(form);
    messageLabel_ = new QLabel(tr("&Message:"), this);
    message_ = new QPlainTextEdit(this);
    messageLabel_->setBuddy(message_);
    layout->addWidget(messageLabel_);
    layout->addWidget(message_, 1);
    delete_ = new QCheckBox(tr("&Delete the branch %1 after merging").arg(pull.headRef), this);
    delete_->setChecked(info.deleteBranchOnMerge);
    // A branch of a fork is not ours to delete.
    delete_->setVisible(branchHere);
    layout->addWidget(delete_);
    if (pull.mergeable == false || pull.mergeableState == QLatin1String("dirty")) {
        auto* warn = new QLabel(tr("This branch has conflicts with %1: GitHub will refuse to merge it until they are resolved.").arg(pull.baseRef), this);
        warn->setWordWrap(true);
        layout->addWidget(warn);
    } else if (pull.mergeableState == QLatin1String("blocked")) {
        auto* warn = new QLabel(tr("The branch's rules ask for something first (reviews, checks): GitHub may refuse."), this);
        warn->setWordWrap(true);
        layout->addWidget(warn);
    }
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    QPushButton* merge = buttons->addButton(tr("&Merge"), QDialogButtonBox::AcceptRole);
    merge->setObjectName(QStringLiteral("mergeButton"));
    merge->setDefault(true);
    merge->setEnabled(method_->count() > 0);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(method_, &QComboBox::currentIndexChanged, this, &MergePullRequestDialog::methodChanged);
    methodChanged();
}

void MergePullRequestDialog::methodChanged() {
    const QString m = method();
    const bool rebase = m == QLatin1String("rebase");
    title_->setText(m == QLatin1String("squash") ? squashTitle_ : mergeTitle_);
    for (QWidget* w : {static_cast<QWidget*>(title_), static_cast<QWidget*>(titleLabel_), static_cast<QWidget*>(message_),
                       static_cast<QWidget*>(messageLabel_)})
        w->setVisible(!rebase);  // a rebase makes no commit of its own
}

QString MergePullRequestDialog::method() const { return method_->currentData().toString(); }
QString MergePullRequestDialog::commitTitle() const { return method() == QLatin1String("rebase") ? QString() : title_->text().trimmed(); }
QString MergePullRequestDialog::commitMessage() const { return method() == QLatin1String("rebase") ? QString() : message_->toPlainText(); }
bool MergePullRequestDialog::deleteBranch() const { return !delete_->isHidden() && delete_->isChecked(); }

// SubmitReviewDialog -------------------------------------------------------------------------

SubmitReviewDialog::SubmitReviewDialog(int pendingComments, bool ownPull, QWidget* parent) : QDialog(parent) {
    setObjectName(QStringLiteral("submitReview"));
    setWindowTitle(tr("Finish the Review"));
    resize(520, 360);
    auto* layout = new QVBoxLayout(this);
    if (pendingComments > 0) layout->addWidget(new QLabel((pendingComments == 1 ? tr("Your comment on the code goes with it.") : tr("Your %1 comments on the code go with it.").arg(pendingComments)), this));
    body_ = new QPlainTextEdit(this);
    body_->setPlaceholderText(tr("Leave a comment (Markdown)"));
    body_->setAccessibleName(tr("Review comment"));
    layout->addWidget(body_, 1);
    comment_ = new QRadioButton(tr("&Comment: feedback, without approving it"), this);
    approve_ = new QRadioButton(tr("&Approve: ready to merge"), this);
    changes_ = new QRadioButton(tr("&Request changes: to be fixed before merging"), this);
    comment_->setChecked(true);
    if (ownPull) {
        // GitHub does not let anyone approve or ask for changes on their own pull request.
        approve_->setEnabled(false);
        changes_->setEnabled(false);
        approve_->setToolTip(tr("Not on your own pull request"));
        changes_->setToolTip(approve_->toolTip());
    }
    layout->addWidget(comment_);
    layout->addWidget(approve_);
    layout->addWidget(changes_);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    QPushButton* submit = buttons->addButton(tr("&Submit Review"), QDialogButtonBox::AcceptRole);
    submit->setObjectName(QStringLiteral("submitReviewButton"));
    submit->setDefault(true);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    // A plain comment says something: with no comment on the code, it needs words.
    auto check = [this, submit, pendingComments] {
        submit->setEnabled(!comment_->isChecked() || pendingComments > 0 || !body_->toPlainText().trimmed().isEmpty());
    };
    connect(body_, &QPlainTextEdit::textChanged, this, check);
    connect(comment_, &QRadioButton::toggled, this, check);
    check();
}

QString SubmitReviewDialog::verdict() const {
    if (approve_->isChecked()) return QStringLiteral("APPROVE");
    if (changes_->isChecked()) return QStringLiteral("REQUEST_CHANGES");
    return QStringLiteral("COMMENT");
}

QString SubmitReviewDialog::body() const { return body_->toPlainText().trimmed(); }

// LineCommentDialog --------------------------------------------------------------------------

LineCommentDialog::LineCommentDialog(const QString& where, const QString& quoted, QWidget* parent) : QDialog(parent) {
    setObjectName(QStringLiteral("lineComment"));
    setWindowTitle(tr("Comment on %1").arg(where));
    resize(560, 340);
    auto* layout = new QVBoxLayout(this);
    if (!quoted.isEmpty()) {
        auto* code = new QPlainTextEdit(quoted, this);
        code->setReadOnly(true);
        code->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        code->setMaximumHeight(110);
        code->setLineWrapMode(QPlainTextEdit::NoWrap);
        layout->addWidget(code);
    }
    body_ = new QPlainTextEdit(this);
    body_->setPlaceholderText(tr("Comment (Markdown). A ```suggestion block proposes a change to these lines."));
    body_->setAccessibleName(tr("Comment"));
    layout->addWidget(body_, 1);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    nowButton_ = buttons->addButton(tr("Comment &Now"), QDialogButtonBox::ActionRole);
    nowButton_->setObjectName(QStringLiteral("lineCommentNow"));
    nowButton_->setToolTip(tr("Send this comment alone, at once"));
    add_ = buttons->addButton(tr("&Add to Review"), QDialogButtonBox::AcceptRole);
    add_->setObjectName(QStringLiteral("lineCommentAdd"));
    add_->setToolTip(tr("Keep it with the review, sent when you finish it"));
    add_->setDefault(true);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(nowButton_, &QPushButton::clicked, this, [this] {
        now_ = true;
        accept();
    });
    auto check = [this] {
        const bool any = !body_->toPlainText().trimmed().isEmpty();
        add_->setEnabled(any);
        nowButton_->setEnabled(any);
    };
    connect(body_, &QPlainTextEdit::textChanged, this, check);
    check();
    body_->setFocus();
}

QString LineCommentDialog::body() const { return body_->toPlainText().trimmed(); }

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// GH-01, GH-06..GH-08: the dialogs of the pull requests: signing in to GitHub, opening a pull
// request, merging one, finishing a review and commenting on lines of the code.

#pragma once

#include <QDialog>
#include <QPointer>

#include "github/GitHubSession.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QRadioButton;

namespace plumacode::github::account {
class DeviceFlow;
}

// GH-01: signing in with a code in the browser (when PlumaCode has an OAuth app) or with a
// token made on GitHub and pasted.
class GitHubSignInDialog : public QDialog {
    Q_OBJECT

public:
    GitHubSignInDialog(plumacode::github::Session* session, QWidget* parent = nullptr);

    QLineEdit* tokenField() const { return token_; }
    QPushButton* useTokenButton() const { return useToken_; }
    QPushButton* browserButton() const { return browser_; }
    QCheckBox* keepBox() const { return keep_; }
    QLabel* codeLabel() const { return code_; }
    QLabel* errorLabel() const { return error_; }

private:
    void startBrowser();
    void tryToken(const QString& token);

    QPointer<plumacode::github::Session> session_;
    QLineEdit* token_ = nullptr;
    QPushButton* useToken_ = nullptr;
    QPushButton* browser_ = nullptr;
    QCheckBox* keep_ = nullptr;
    QLabel* code_ = nullptr;
    QLabel* error_ = nullptr;
    plumacode::github::account::DeviceFlow* flow_ = nullptr;
};

// GH-06: a new pull request of a branch.
class NewPullRequestDialog : public QDialog {
    Q_OBJECT

public:
    NewPullRequestDialog(const QString& head, const QStringList& bases, const QString& base, const QString& title, const QString& body,
                         const QString& note, QWidget* parent = nullptr);

    plumacode::github::Session::NewPull pull() const;
    QComboBox* baseBox() const { return base_; }
    QLineEdit* titleField() const { return title_; }
    QPlainTextEdit* bodyField() const { return body_; }
    QCheckBox* draftBox() const { return draft_; }
    QLineEdit* reviewersField() const { return reviewers_; }
    QLineEdit* labelsField() const { return labels_; }

private:
    QString head_;
    QComboBox* base_ = nullptr;
    QLineEdit* title_ = nullptr;
    QPlainTextEdit* body_ = nullptr;
    QCheckBox* draft_ = nullptr;
    QLineEdit* reviewers_ = nullptr;
    QLineEdit* labels_ = nullptr;
};

// GH-08: how to merge a pull request.
class MergePullRequestDialog : public QDialog {
    Q_OBJECT

public:
    // `branchHere`: the pull request's branch is in this repository (not in a fork), so it can
    // be deleted after merging.
    MergePullRequestDialog(const plumacode::github::PullRequest& pull, const plumacode::github::Session::RepoInfo& info, bool branchHere,
                           QWidget* parent = nullptr);

    QString method() const;  // "merge", "squash", "rebase"
    QString commitTitle() const;
    QString commitMessage() const;
    bool deleteBranch() const;
    QComboBox* methodBox() const { return method_; }
    QCheckBox* deleteBox() const { return delete_; }

private:
    void methodChanged();

    QComboBox* method_ = nullptr;
    QLineEdit* title_ = nullptr;
    QPlainTextEdit* message_ = nullptr;
    QCheckBox* delete_ = nullptr;
    QLabel* titleLabel_ = nullptr;
    QLabel* messageLabel_ = nullptr;
    QString mergeTitle_;
    QString squashTitle_;
};

// GH-07: the review's summary and verdict.
class SubmitReviewDialog : public QDialog {
    Q_OBJECT

public:
    SubmitReviewDialog(int pendingComments, bool ownPull, QWidget* parent = nullptr);

    QString verdict() const;  // "COMMENT", "APPROVE", "REQUEST_CHANGES"
    QString body() const;
    QRadioButton* commentButton() const { return comment_; }
    QRadioButton* approveButton() const { return approve_; }
    QRadioButton* changesButton() const { return changes_; }
    QPlainTextEdit* bodyField() const { return body_; }

private:
    QRadioButton* comment_ = nullptr;
    QRadioButton* approve_ = nullptr;
    QRadioButton* changes_ = nullptr;
    QPlainTextEdit* body_ = nullptr;
};

// GH-07: a comment on some lines of a file: added to the review, or sent at once.
class LineCommentDialog : public QDialog {
    Q_OBJECT

public:
    LineCommentDialog(const QString& where, const QString& quoted, QWidget* parent = nullptr);

    QString body() const;
    // Sent alone at once ("Comment Now") instead of added to the review.
    bool now() const { return now_; }
    QPlainTextEdit* bodyField() const { return body_; }
    QPushButton* addButton() const { return add_; }
    QPushButton* nowButton() const { return nowButton_; }

private:
    QPlainTextEdit* body_ = nullptr;
    QPushButton* add_ = nullptr;
    QPushButton* nowButton_ = nullptr;
    bool now_ = false;
};

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// GH-02..GH-08: the repository window's pull requests, as Tower shows them: the list in the
// middle (open or closed, mine and those asking for my review first), and the one chosen at the
// right: its description and conversation (comments, reviews, threads on the code, what
// happened), its commits, its files (with comments on the lines, and a review being written)
// and its checks; commenting, closing and reopening, merging and checking it out.

#pragma once

#include <QHash>
#include <QPointer>
#include <QWidget>

#include "core/Theme.h"
#include "github/GitHubSession.h"

class DiffView;
class QComboBox;
class QLabel;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QStackedWidget;
class QTabWidget;
class QTextBrowser;
class QTimer;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;
class QUrl;

class PullRequestList : public QWidget {
    Q_OBJECT

public:
    explicit PullRequestList(QWidget* parent = nullptr);

    void setSession(plumacode::github::Session* session);
    // Asks GitHub for the list again (only what changed costs anything).
    void reload();
    // Chooses #number when it is in the list.
    void select(int number);
    int currentNumber() const;

    QTreeWidget* list() const { return list_; }
    QComboBox* stateBox() const { return state_; }
    QPushButton* newButton() const { return new_; }
    QPushButton* signInButton() const { return signIn_; }
    QLabel* messageLabel() const { return message_; }
    // How many are open (the side bar's number); -1 before the first answer.
    int openCount() const { return openCount_; }
    bool loading() const { return loading_; }

signals:
    void pullChosen(int number);
    void newPullRequested();
    void signInRequested();
    void openCountChanged(int count);

private:
    void sessionChanged();
    void fill(const QList<plumacode::github::PullRequest>& pulls);
    void setChecks(QTreeWidgetItem* item, const QString& overall);

    QPointer<plumacode::github::Session> session_;
    QComboBox* state_ = nullptr;
    QPushButton* new_ = nullptr;
    QToolButton* refresh_ = nullptr;
    QStackedWidget* stack_ = nullptr;
    QTreeWidget* list_ = nullptr;
    QWidget* signedOut_ = nullptr;
    QPushButton* signIn_ = nullptr;
    QLabel* message_ = nullptr;
    QTimer* timer_ = nullptr;
    QHash<QString, QString> checks_;  // head sha -> overall
    int openCount_ = -1;
    bool loading_ = false;
    int request_ = 0;
};

class PullRequestView : public QWidget {
    Q_OBJECT

public:
    explicit PullRequestView(QWidget* parent = nullptr);

    void setSession(plumacode::github::Session* session);
    void setAppearance(const plumacode::Theme& theme, const QString& fontFamily, double fontSize);
    // Shows #number (0: nothing), asking GitHub for all of it.
    void showPull(int number);
    void reload();
    int number() const { return number_; }
    const plumacode::github::Session::Detail& detail() const { return detail_; }
    bool loading() const { return loading_; }

    // GH-04: what the box under the conversation sends: a comment, or a reply to a thread on the
    // code, or a comment of mine changed.
    void comment();
    void replyTo(qint64 commentId);
    void editComment(qint64 commentId);
    void deleteComment(qint64 commentId);
    void cancelReply();
    // GH-05.
    void setOpen(bool open);
    // GH-07.
    void addLineComment(int firstViewLine, int lastViewLine);
    void finishReview();
    void discardReview();
    void resolveThread(const QString& threadId, bool resolve);
    // GH-08.
    void merge();
    void markReady();
    // Shows `path` in the Files tab (at `line` of its new version, 0: its start).
    void showFile(const QString& path, int line = 0);

    QLabel* titleLabel() const { return title_; }
    QLabel* stateLabel() const { return state_; }
    QTabWidget* tabs() const { return tabs_; }
    QTextBrowser* conversation() const { return conversation_; }
    QPlainTextEdit* composer() const { return composer_; }
    QPushButton* commentButton() const { return commentButton_; }
    QPushButton* closeButton() const { return closeButton_; }
    QPushButton* mergeButton() const { return mergeButton_; }
    QPushButton* checkoutButton() const { return checkoutButton_; }
    QPushButton* readyButton() const { return readyButton_; }
    QPushButton* reviewButton() const { return reviewButton_; }
    QLabel* replyLabel() const { return replyLabel_; }
    QTreeWidget* commitList() const { return commits_; }
    QListWidget* fileList() const { return files_; }
    DiffView* fileDiff() const { return diff_; }
    QTreeWidget* checkList() const { return checks_; }
    const QList<plumacode::github::Session::DraftComment>& pendingReview() const { return review_; }
    // The link the conversation has for an action ("reply", "edit", "delete", "resolve",
    // "unresolve", "file") on `id` (tests click it).
    QUrl actionUrl(const QString& action, const QString& id) const;
    void openLink(const QUrl& url);

signals:
    // GH-08: check the pull request out in the repository.
    void checkoutRequested(const plumacode::github::PullRequest& pull);
    void commitRequested(const QString& sha);
    // DP-01: merged into `base` as commit `sha` (its runs are followed).
    void merged(const QString& sha, const QString& base);
    // It changed on GitHub (commented, closed, merged…): the list says so too.
    void changed(int number);
    // How it went, for the status bar.
    void message(const QString& text);
    void failed(const QString& what, const QString& error);

private:
    void loaded(const plumacode::github::Session::Detail& detail);
    void render();
    QString entryHtml(const plumacode::github::Entry& entry) const;
    QString commentHtml(const plumacode::github::Comment& comment, bool inThread) const;
    QString markdown(const QString& text) const;
    QString when(const QDateTime& time) const;
    QString link(const QString& action, const QString& id, const QString& text) const;
    void updateHeader();
    void updatePreview();
    void showFileRow(int row);
    void updateFileNotes();
    void updateReviewBar();
    const plumacode::github::Comment* findComment(qint64 id) const;
    void busy(bool on);

    QPointer<plumacode::github::Session> session_;
    plumacode::github::Session::Detail detail_;
    int number_ = 0;
    int request_ = 0;
    bool loading_ = false;
    QString nonce_;  // in the action links, so a comment's own links cannot pass for them
    plumacode::Theme theme_;
    QString fontFamily_;
    double fontSize_ = 0;

    QStackedWidget* stack_ = nullptr;
    QLabel* empty_ = nullptr;
    QLabel* title_ = nullptr;
    QLabel* state_ = nullptr;
    QLabel* checksSummary_ = nullptr;
    QPushButton* closeButton_ = nullptr;
    QPushButton* mergeButton_ = nullptr;
    QPushButton* readyButton_ = nullptr;
    QPushButton* checkoutButton_ = nullptr;
    QPushButton* webButton_ = nullptr;
    QToolButton* refresh_ = nullptr;
    QTabWidget* tabs_ = nullptr;
    QTextBrowser* conversation_ = nullptr;
    QWidget* replyBar_ = nullptr;
    QLabel* replyLabel_ = nullptr;
    QPlainTextEdit* composer_ = nullptr;
    QTextBrowser* preview_ = nullptr;
    QPushButton* previewButton_ = nullptr;
    QPushButton* commentButton_ = nullptr;
    QPushButton* closeWithComment_ = nullptr;
    QTreeWidget* commits_ = nullptr;
    QListWidget* files_ = nullptr;
    DiffView* diff_ = nullptr;
    QLabel* reviewLabel_ = nullptr;
    QPushButton* reviewButton_ = nullptr;
    QPushButton* discardReviewButton_ = nullptr;
    QTreeWidget* checks_ = nullptr;
    qint64 replyTo_ = 0;
    qint64 editing_ = 0;
    QList<plumacode::github::Session::DraftComment> review_;
};

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// GT-13: under the changed files, as in Tower: the commit's subject (counted: past 50
// characters it says so, past 72 louder), its body, "Amend the last commit", and a button that
// says how many files go in. Cmd/Ctrl+Enter commits from either field.

#pragma once

#include <QWidget>

class QCheckBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;

class CommitComposer : public QWidget {
    Q_OBJECT

public:
    // Above this many characters, a subject is long (git's own advice).
    static constexpr int kSubjectLength = 50;
    static constexpr int kSubjectTooLong = 72;

    explicit CommitComposer(QWidget* parent = nullptr);

    // How many files are staged (the button says it; none: it cannot commit, unless amending).
    void setStagedCount(int files);
    // While a commit runs, nothing can be changed.
    void setBusy(bool busy);
    // The message, subject and body with a blank line between them.
    QString message() const;
    void setMessage(const QString& message);
    bool amend() const;
    void setAmend(bool amend);
    void clear();
    bool canCommit() const;

    QLineEdit* subject() const { return subject_; }
    QPlainTextEdit* body() const { return body_; }
    QPushButton* commitButton() const { return commit_; }
    QCheckBox* amendBox() const { return amend_; }

signals:
    void commitRequested();
    // "Amend" checked or not: the window fills in the last commit's message.
    void amendToggled(bool amend);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void update();

    QLineEdit* subject_ = nullptr;
    QLabel* count_ = nullptr;
    QPlainTextEdit* body_ = nullptr;
    QCheckBox* amend_ = nullptr;
    QPushButton* commit_ = nullptr;
    int staged_ = 0;
    bool busy_ = false;
};

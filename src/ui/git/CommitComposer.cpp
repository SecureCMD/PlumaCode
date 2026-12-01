// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/git/CommitComposer.h"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

CommitComposer::CommitComposer(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("gitCommitComposer"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 6, 8, 8);
    layout->setSpacing(4);
    auto* top = new QHBoxLayout;
    subject_ = new QLineEdit(this);
    subject_->setObjectName(QStringLiteral("gitCommitSubject"));
    subject_->setPlaceholderText(tr("Commit subject"));
    subject_->setAccessibleName(tr("Commit subject"));
    top->addWidget(subject_, 1);
    count_ = new QLabel(this);
    count_->setMinimumWidth(count_->fontMetrics().horizontalAdvance(QStringLiteral("000")));
    count_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    top->addWidget(count_);
    layout->addLayout(top);
    body_ = new QPlainTextEdit(this);
    body_->setObjectName(QStringLiteral("gitCommitBody"));
    body_->setPlaceholderText(tr("Description (optional)"));
    body_->setAccessibleName(tr("Commit description"));
    body_->setTabChangesFocus(true);
    body_->setMinimumHeight(48);
    layout->addWidget(body_, 1);
    auto* bottom = new QHBoxLayout;
    amend_ = new QCheckBox(tr("A&mend last commit"), this);
    amend_->setToolTip(tr("Replace the last commit with this one: its changes and the ones staged, with this message"));
    bottom->addWidget(amend_);
    bottom->addStretch(1);
    commit_ = new QPushButton(this);
    commit_->setObjectName(QStringLiteral("gitCommit"));
#ifdef Q_OS_MACOS
    commit_->setToolTip(tr("Commit (⌘↩)"));
#else
    commit_->setToolTip(tr("Commit (Ctrl+Enter)"));
#endif
    bottom->addWidget(commit_);
    layout->addLayout(bottom);

    subject_->installEventFilter(this);
    body_->installEventFilter(this);
    connect(subject_, &QLineEdit::textChanged, this, &CommitComposer::update);
    connect(body_, &QPlainTextEdit::textChanged, this, &CommitComposer::update);
    connect(amend_, &QCheckBox::toggled, this, [this](bool on) {
        update();
        emit amendToggled(on);
    });
    connect(commit_, &QPushButton::clicked, this, [this] {
        if (canCommit()) emit commitRequested();
    });
    update();
}

bool CommitComposer::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::KeyPress) {
        auto* key = static_cast<QKeyEvent*>(event);
        const bool enter = key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter;
        if (enter && (key->modifiers() & Qt::ControlModifier)) {
            if (canCommit()) emit commitRequested();
            return true;
        }
        // Enter in the subject goes on to the body, as in Tower.
        if (enter && watched == subject_ && key->modifiers() == Qt::NoModifier) {
            body_->setFocus();
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void CommitComposer::update() {
    const int length = int(subject_->text().trimmed().size());
    count_->setText(length > 0 ? QString::number(length) : QString());
    // Long: a warning colour, but it can still be committed.
    QPalette p = count_->palette();
    p.setColor(QPalette::WindowText, length > kSubjectTooLong ? QColor(0xd0, 0x40, 0x40)
                                     : length > kSubjectLength ? QColor(0xd0, 0x90, 0x20)
                                                               : palette().color(QPalette::PlaceholderText));
    count_->setPalette(p);
    count_->setToolTip(length > kSubjectLength ? tr("A subject is easier to read in logs with %1 characters or fewer").arg(kSubjectLength)
                                               : QString());
    if (amend_->isChecked()) commit_->setText(tr("&Amend Commit"));
    else if (staged_ == 1) commit_->setText(tr("&Commit 1 File"));
    else commit_->setText(tr("&Commit %1 Files").arg(staged_));
    commit_->setEnabled(canCommit());
    subject_->setEnabled(!busy_);
    body_->setEnabled(!busy_);
    amend_->setEnabled(!busy_);
}

bool CommitComposer::canCommit() const {
    return !busy_ && !subject_->text().trimmed().isEmpty() && (staged_ > 0 || amend_->isChecked());
}

void CommitComposer::setStagedCount(int files) {
    staged_ = files;
    update();
}

void CommitComposer::setBusy(bool busy) {
    busy_ = busy;
    update();
}

QString CommitComposer::message() const {
    const QString subject = subject_->text().trimmed();
    const QString body = body_->toPlainText().trimmed();
    return body.isEmpty() ? subject : subject + QStringLiteral("\n\n") + body;
}

void CommitComposer::setMessage(const QString& message) {
    const qsizetype end = message.indexOf(u'\n');
    subject_->setText(end < 0 ? message : message.left(end));
    body_->setPlainText(end < 0 ? QString() : message.sliced(end + 1).trimmed());
}

bool CommitComposer::amend() const { return amend_->isChecked(); }

void CommitComposer::setAmend(bool amend) { amend_->setChecked(amend); }

void CommitComposer::clear() {
    subject_->clear();
    body_->clear();
    const QSignalBlocker block(amend_);
    amend_->setChecked(false);
    update();
}

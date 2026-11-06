// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "ui/GoToLineBar.h"

#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QRegularExpressionValidator>

#include <Scintilla.h>

#include "editor/EditorView.h"

GoToLineBar::GoToLineBar(QWidget* parent) : QWidget(parent) {
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(6, 4, 6, 4);
    label_ = new QLabel(tr("Go to Line:"), this);
    layout->addWidget(label_);
    field_ = new QLineEdit(this);
    field_->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral(":?\\d{0,10}(:\\d{0,10})?")), field_));
    field_->installEventFilter(this);
    field_->setMaximumWidth(field_->fontMetrics().horizontalAdvance(QStringLiteral("0")) * 24);
    layout->addWidget(field_);
    layout->addStretch();
    connect(field_, &QLineEdit::textEdited, this, &GoToLineBar::preview);
    hide();
}

void GoToLineBar::setEditor(EditorView* editor) {
    if (editor != editor_ && isVisible()) hide();  // the saved position belongs to the old editor
    editor_ = editor;
}

void GoToLineBar::open() {
    if (!editor_) return;
    anchor_ = editor_->send(SCI_GETANCHOR);
    caret_ = editor_->send(SCI_GETCURRENTPOS);
    firstLine_ = editor_->send(SCI_GETFIRSTVISIBLELINE);
    field_->clear();
    field_->setPlaceholderText(tr("1 – %1, or line:column").arg(editor_->lineCount()));
    show();
    field_->setFocus();
}

std::pair<qsizetype, qsizetype> GoToLineBar::parse(const QString& text) {
    QString t = text.trimmed();
    if (t.startsWith(u':')) t.remove(0, 1);
    const QStringList parts = t.split(u':');
    if (parts.isEmpty() || parts.size() > 2) return {0, 0};
    bool ok = false;
    const qsizetype line = parts[0].toLongLong(&ok);
    if (!ok || line <= 0) return {0, 0};
    qsizetype column = 1;
    if (parts.size() == 2 && !parts[1].isEmpty()) {
        column = parts[1].toLongLong(&ok);
        if (!ok || column <= 0) column = 1;
    }
    return {line, column};
}

void GoToLineBar::preview() {
    const auto [line, column] = parse(field_->text());
    if (editor_ && line > 0) editor_->goToLine(line, column);
}

bool GoToLineBar::accept() {
    const auto [line, column] = parse(field_->text());
    if (!editor_ || line <= 0) {
        cancel();
        return false;
    }
    editor_->goToLine(line, column);
    finish();
    return true;
}

void GoToLineBar::cancel() {
    if (editor_ && isVisible()) {
        editor_->send(SCI_SETSEL, anchor_, caret_);
        editor_->send(SCI_SETFIRSTVISIBLELINE, firstLine_);
    }
    finish();
}

void GoToLineBar::finish() {
    hide();
    if (editor_) editor_->setFocus();
}

bool GoToLineBar::eventFilter(QObject* watched, QEvent* event) {
    if (watched == field_ && event->type() == QEvent::KeyPress) {
        const int key = static_cast<QKeyEvent*>(event)->key();
        if (key == Qt::Key_Escape) {
            cancel();
            return true;
        }
        if (key == Qt::Key_Return || key == Qt::Key_Enter) {
            accept();
            return true;
        }
    } else if (watched == field_ && event->type() == QEvent::FocusOut && isVisible() &&
               static_cast<QFocusEvent*>(event)->reason() != Qt::ActiveWindowFocusReason) {
        // Clicking elsewhere keeps the new position, as Enter would.
        if (parse(field_->text()).first > 0) accept();
        else cancel();
    }
    return QWidget::eventFilter(watched, event);
}

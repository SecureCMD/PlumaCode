// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/GoToLineBar.h"

#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QRegularExpressionValidator>


GoToLineBar::GoToLineBar(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_StyledBackground);  // a theme's "ui" colours (ui/Chrome.h)
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(6, 4, 6, 4);
    label_ = new QLabel(tr("Go to Line:"), this);
    layout->addWidget(label_);
    field_ = new QLineEdit(this);
    label_->setBuddy(field_);  // NF-07: the field is named by its label
    field_->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral(":?\\d{0,10}(:\\d{0,10})?")), field_));
    field_->installEventFilter(this);
    field_->setMaximumWidth(field_->fontMetrics().horizontalAdvance(QStringLiteral("0")) * 24);
    layout->addWidget(field_);
    layout->addStretch();
    connect(field_, &QLineEdit::textEdited, this, &GoToLineBar::preview);
    hide();
}

void GoToLineBar::setTarget(TextTarget* target) {
    if (target != live() && isVisible()) hide();  // the saved position belongs to the old editor
    target_ = target;
    guard_ = target ? target->widget() : nullptr;
}

void GoToLineBar::open() {
    TextTarget* t = live();
    if (!t) return;
    saved_ = t->viewState();
    field_->clear();
    field_->setPlaceholderText(tr("1 – %1, or line:column").arg(t->lineCount()));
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
    if (TextTarget* t = live(); t && line > 0) t->goToLine(line, column);
}

bool GoToLineBar::accept() {
    const auto [line, column] = parse(field_->text());
    TextTarget* t = live();
    if (!t || line <= 0) {
        cancel();
        return false;
    }
    t->goToLine(line, column);
    finish();
    return true;
}

void GoToLineBar::cancel() {
    if (TextTarget* t = live(); t && isVisible()) t->restoreViewState(saved_);
    finish();
}

void GoToLineBar::finish() {
    hide();
    if (TextTarget* t = live()) t->widget()->setFocus();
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

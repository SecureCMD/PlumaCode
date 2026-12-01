// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/InfoBar.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>

InfoBar::InfoBar(QWidget* parent) : QFrame(parent) {
    setFrameShape(QFrame::StyledPanel);
    setAutoFillBackground(true);
    setBackgroundRole(QPalette::ToolTipBase);
    setForegroundRole(QPalette::ToolTipText);
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(10, 4, 6, 4);
    label_ = new QLabel(this);
    label_->setWordWrap(true);
    layout->addWidget(label_, 1);
    buttons_ = new QHBoxLayout();
    buttons_->setSpacing(6);
    layout->addLayout(buttons_);
    hide();
}

void InfoBar::showMessage(const QString& text, const QList<Action>& actions) {
    label_->setText(text);
    while (QLayoutItem* item = buttons_->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    actions_ = actions;
    for (const Action& action : actions) {
        auto* button = new QPushButton(action.text, this);
        button->setFocusPolicy(Qt::NoFocus);  // typing goes on in the editor
        connect(button, &QPushButton::clicked, this, [this, text = action.text] { trigger(text); });
        buttons_->addWidget(button);
    }
    show();
}

QString InfoBar::text() const {
    return isHidden() ? QString() : label_->text();
}

QStringList InfoBar::actionTexts() const {
    QStringList texts;
    for (const Action& action : actions_) texts.append(action.text);
    return texts;
}

bool InfoBar::trigger(const QString& text) {
    for (const Action& action : actions_) {
        if (action.text != text) continue;
        const std::function<void()> run = action.run;  // the action may show another message
        hide();
        actions_.clear();
        if (run) run();
        return true;
    }
    return false;
}

void InfoBar::dismiss() {
    hide();
    actions_.clear();
}

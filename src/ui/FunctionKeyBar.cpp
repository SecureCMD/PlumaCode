// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/FunctionKeyBar.h"

#include <QAction>
#include <QHBoxLayout>
#include <QLabel>
#include <QToolButton>

FunctionKeyBar::FunctionKeyBar(QWidget* parent) : QWidget(parent) {
    layout_ = new QHBoxLayout(this);
    layout_->setContentsMargins(4, 0, 4, 0);
    layout_->setSpacing(0);
    setAccessibleName(tr("Function keys"));
    setAttribute(Qt::WA_StyledBackground);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
}

void FunctionKeyBar::setKeys(const QList<Key>& keys) {
    keys_ = keys;
    while (QLayoutItem* item = layout_->takeAt(0)) {
        if (QWidget* w = item->widget()) w->deleteLater();
        delete item;
    }
    buttons_.clear();
    for (const Key& key : keys) {
        // The key in one colour, what it does in another (the style sheet's), side by side.
        auto* name = new QLabel(key.key, this);
        name->setObjectName(QStringLiteral("functionKeyName"));
        auto* button = new QToolButton(this);
        button->setObjectName(QStringLiteral("functionKeyLabel"));
        button->setText(key.label);
        button->setAutoRaise(true);
        button->setFocusPolicy(Qt::NoFocus);  // the keys are the way to it, not Tab
        button->setAccessibleName(QStringLiteral("%1: %2").arg(key.key, key.label));
        // A key that only tells (Enter, Esc) looks like the others but does nothing.
        button->setEnabled(!key.action || key.action->isEnabled());
        if (QAction* action = key.action) connect(button, &QToolButton::clicked, action, &QAction::trigger);
        name->setBuddy(button);
        layout_->addWidget(name);
        layout_->addWidget(button);
        layout_->addSpacing(8);
        buttons_.append(button);
    }
    layout_->addStretch(1);
}

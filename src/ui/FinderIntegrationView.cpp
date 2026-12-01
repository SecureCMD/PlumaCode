// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/FinderIntegrationView.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

#include <utility>

FinderIntegrationView::FinderIntegrationView(QWidget* parent, StateFn state, EnableFn enable)
    : QWidget(parent), state_(std::move(state)), enable_(std::move(enable)) {

    auto* intro = new QLabel(
        tr("PlumaCode can add <b>Open in PlumaCode</b> to the menu of files and folders in Finder, "
           "and <b>New File…</b> to the menu of the background of a folder."),
        this);
    intro->setWordWrap(true);
    status_ = new QLabel(this);
    status_->setWordWrap(true);
    auto* toolbar = new QLabel(
        tr("For the toolbar button, choose <i>View → Customize Toolbar…</i> in Finder and drag the "
           "PlumaCode button to the toolbar."),
        this);
    toolbar->setWordWrap(true);

    auto* buttons = new QHBoxLayout();
    turnOn_ = new QPushButton(tr("Turn On"), this);
    settings_ = new QPushButton(tr("Open System Settings…"), this);
    buttons->addWidget(turnOn_);
    buttons->addWidget(settings_);
    buttons->addStretch(1);
    connect(settings_, &QPushButton::clicked, this, [] { finder::openSystemSettings(); });
    connect(turnOn_, &QPushButton::clicked, this, [this] {
        QString error;
        if (!enable_(&error)) {
            refresh();
            status_->setText(tr("The extension could not be turned on: %1. Turn it on in System "
                                "Settings, under General → Login Items & Extensions.")
                                 .arg(error.isEmpty() ? tr("unknown error") : error.toHtmlEscaped()));
            return;
        }
        refresh();
    });

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(intro);
    layout->addWidget(status_);
    layout->addLayout(buttons);
    layout->addWidget(toolbar);
    refresh();
}

QString FinderIntegrationView::status() const {
    return status_->text();
}

void FinderIntegrationView::refresh() {
    const finder::State state = state_();
    switch (state) {
    case finder::State::Missing:
        status_->setText(tr("This copy of PlumaCode has no Finder extension."));
        break;
    case finder::State::Enabled:
        status_->setText(tr("The Finder extension is <b>on</b>."));
        break;
    case finder::State::NotRegistered:
    case finder::State::Disabled:
        status_->setText(tr("The Finder extension is <b>off</b>."));
        break;
    }
    turnOn_->setVisible(state == finder::State::Disabled || state == finder::State::NotRegistered);
    settings_->setVisible(state != finder::State::Missing);
}

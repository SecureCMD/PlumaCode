// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "ui/FinderIntegrationDialog.h"

#include <QDialogButtonBox>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

#include <utility>

FinderIntegrationDialog::FinderIntegrationDialog(QWidget* parent, StateFn state, EnableFn enable)
    : QDialog(parent), state_(std::move(state)), enable_(std::move(enable)) {
    setWindowTitle(tr("Finder Integration"));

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

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    turnOn_ = buttons->addButton(tr("Turn On"), QDialogButtonBox::ActionRole);
    settings_ = buttons->addButton(tr("Open System Settings…"), QDialogButtonBox::ActionRole);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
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
    layout->addWidget(intro);
    layout->addWidget(status_);
    layout->addWidget(toolbar);
    layout->addWidget(buttons);
    setMinimumWidth(460);
    refresh();
}

QString FinderIntegrationDialog::status() const {
    return status_->text();
}

void FinderIntegrationDialog::refresh() {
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

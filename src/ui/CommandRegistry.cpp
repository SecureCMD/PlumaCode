// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/CommandRegistry.h"

#include <QAction>

#include "app/Keymap.h"

void CommandRegistry::add(const QString& id, QAction* action, const QString& category) {
    Q_ASSERT_X(!index_.contains(id), "CommandRegistry", qPrintable(id));
    action->setObjectName(id);
    index_.insert(id, commands_.size());
    commands_.append({id, action, category});
}

QAction* CommandRegistry::action(const QString& id) const {
    const auto it = index_.constFind(id);
    return it == index_.cend() ? nullptr : commands_[*it].action;
}

void CommandRegistry::applyKeymap(const Keymap& keymap) {
    for (const Command& command : commands_) command.action->setShortcuts(keymap.keysFor(command.id));
}

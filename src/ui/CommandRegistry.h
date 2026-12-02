// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QHash>
#include <QList>
#include <QString>

class QAction;
class Keymap;

// The editor's commands (B-04, C-02): one per menu item, each with an id (the name in
// keybindings.jsonc) and the menu it is in. Menus, keys and the command palette all use them.
class CommandRegistry {
public:
    struct Command {
        QString id;
        QAction* action = nullptr;
        QString category;  // the menu, as shown: "Edit", "Line"…
    };

    void add(const QString& id, QAction* action, const QString& category);
    bool contains(const QString& id) const { return index_.contains(id); }
    QAction* action(const QString& id) const;
    const QList<Command>& commands() const { return commands_; }

    // Gives every command the keys the keymap binds to it (none if it binds none).
    void applyKeymap(const Keymap& keymap);

private:
    QList<Command> commands_;
    QHash<QString, qsizetype> index_;
};

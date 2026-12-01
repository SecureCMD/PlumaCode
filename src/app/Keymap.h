// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QByteArray>
#include <QKeySequence>
#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

// Key bindings (U-08, C-02): Sublime's defaults for this system, from the resource
// default-keybindings.jsonc, with the user's keybindings.jsonc on top. A binding of the user
// replaces the default one with the same keys; one with an empty command removes it.
class Keymap {
public:
    struct Binding {
        QKeySequence keys;
        QString command;  // empty: the keys do nothing
        int index = 0;    // 1-based position in the file it came from, for messages
        bool operator==(const Binding&) const = default;
    };

    // "macos", "windows" or "linux".
    static QString currentPlatform();
    static QByteArray defaultsJsonc();
    // The default bindings of this system.
    static const Keymap& defaults();

    // The bindings of a keybindings.jsonc for `platform`. A binding with a mistake is left out
    // and reported in `problems`; nullopt (with the problem) if the file is not a JSON list.
    static std::optional<QList<Binding>> parse(const QByteArray& jsonc, QStringList* problems,
                                               const QString& platform = currentPlatform());

    // Adds bindings on top of these ones: they win over existing bindings with the same keys
    // (and, within the list, a later binding over an earlier one).
    void add(const QList<Binding>& bindings);

    // The keys of a command: those added last first, else in file order (menus show the first).
    QList<QKeySequence> keysFor(const QString& command) const;
    // The command bound to some keys, or empty.
    QString commandFor(const QKeySequence& keys) const;
    // Every binding with a command, the last added first.
    QList<Binding> bindings() const;

    bool operator==(const Keymap&) const = default;

private:
    QList<Binding> bindings_;  // the last added first, one per keys
};

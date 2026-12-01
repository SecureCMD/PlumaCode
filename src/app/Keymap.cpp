// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "app/Keymap.h"

#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>

#include <algorithm>

#include "core/Jsonc.h"

QString Keymap::currentPlatform() {
#if defined(Q_OS_MACOS)
    return QStringLiteral("macos");
#elif defined(Q_OS_WIN)
    return QStringLiteral("windows");
#else
    return QStringLiteral("linux");
#endif
}

QByteArray Keymap::defaultsJsonc() {
    QFile file(QStringLiteral(":/keymaps/default-keybindings.jsonc"));
    if (!file.open(QIODevice::ReadOnly)) return "[]";
    return file.readAll();
}

const Keymap& Keymap::defaults() {
    static const Keymap keymap = [] {
        Keymap k;
        QStringList problems;
        if (const auto bindings = parse(defaultsJsonc(), &problems)) k.add(*bindings);
        Q_ASSERT_X(problems.isEmpty(), "Keymap", qPrintable(problems.join(u'\n')));
        return k;
    }();
    return keymap;
}

std::optional<QList<Keymap::Binding>> Keymap::parse(const QByteArray& jsonc, QStringList* problems, const QString& platform) {
    auto problem = [problems](const QString& text) {
        if (problems) problems->append(text);
    };
    QString error;
    const QJsonDocument doc = plumacode::parseJsonc(jsonc, &error);
    if (!doc.isArray()) {
        problem(error.isEmpty() ? QCoreApplication::translate("Keymap", "the key bindings must be a JSON list [ … ]") : error);
        return std::nullopt;
    }
    QList<Binding> bindings;
    const QJsonArray array = doc.array();
    for (qsizetype i = 0; i < array.size(); ++i) {
        const int index = int(i + 1);
        const QString where = QCoreApplication::translate("Keymap", "binding %1").arg(index);
        if (!array[i].isObject()) {
            problem(QCoreApplication::translate("Keymap", "%1: must be an object { \"keys\": …, \"command\": … }").arg(where));
            continue;
        }
        const QJsonObject object = array[i].toObject();
        bool ok = true;
        for (auto it = object.begin(); it != object.end(); ++it) {
            if (it.key() != QLatin1String("keys") && it.key() != QLatin1String("command") && it.key() != QLatin1String("platform")) {
                problem(QCoreApplication::translate("Keymap", "%1: \"%2\" is not a field (the fields are \"keys\", \"command\" and \"platform\")").arg(where, it.key()));
                ok = false;
            }
        }
        // Only for some systems?
        const QJsonValue platforms = object.value(QLatin1String("platform"));
        QStringList names;
        if (platforms.isString()) names << platforms.toString();
        else if (platforms.isArray())
            for (const QJsonValue& v : platforms.toArray()) names << v.toString();
        else if (!platforms.isUndefined()) names << QString();
        static const QStringList known = {QStringLiteral("macos"), QStringLiteral("windows"), QStringLiteral("linux")};
        for (const QString& name : names) {
            if (!known.contains(name)) {
                problem(QCoreApplication::translate("Keymap", "%1: \"platform\" must be \"macos\", \"windows\", \"linux\" or a list of them").arg(where));
                ok = false;
                break;
            }
        }

        const QJsonValue keysValue = object.value(QLatin1String("keys"));
        const QJsonValue commandValue = object.value(QLatin1String("command"));
        QKeySequence keys;
        if (!keysValue.isString() || keysValue.toString().trimmed().isEmpty()) {
            problem(QCoreApplication::translate("Keymap", "%1: \"keys\" must be a text like \"Ctrl+Shift+D\"").arg(where));
            ok = false;
        } else {
            keys = QKeySequence::fromString(keysValue.toString(), QKeySequence::PortableText);
            bool valid = !keys.isEmpty();
            for (int k = 0; k < keys.count(); ++k)
                if (keys[k].key() == Qt::Key_unknown || keys[k].key() == 0) valid = false;
            if (!valid) {
                problem(QCoreApplication::translate("Keymap", "%1: \"%2\" is not a key combination").arg(where, keysValue.toString()));
                ok = false;
            }
        }
        if (!commandValue.isString()) {
            problem(QCoreApplication::translate("Keymap", "%1: \"command\" must be the name of a command, or \"\" to unbind the keys").arg(where));
            ok = false;
        }
        if (!ok) continue;
        if (!names.isEmpty() && !names.contains(platform)) continue;
        bindings.append({keys, commandValue.toString(), index});
    }
    return bindings;
}

void Keymap::add(const QList<Binding>& bindings) {
    QList<Binding> incoming;
    for (const Binding& binding : bindings) {
        incoming.removeIf([&](const Binding& b) { return b.keys == binding.keys; });
        incoming.append(binding);
    }
    bindings_.removeIf([&](const Binding& b) {
        return std::any_of(incoming.begin(), incoming.end(), [&](const Binding& i) { return i.keys == b.keys; });
    });
    bindings_ = incoming + bindings_;
}

QList<QKeySequence> Keymap::keysFor(const QString& command) const {
    QList<QKeySequence> keys;
    for (const Binding& b : bindings_)
        if (b.command == command) keys.append(b.keys);
    return keys;
}

QString Keymap::commandFor(const QKeySequence& keys) const {
    for (const Binding& b : bindings_)
        if (b.keys == keys) return b.command;
    return {};
}

QList<Keymap::Binding> Keymap::bindings() const {
    QList<Binding> list;
    for (const Binding& b : bindings_)
        if (!b.command.isEmpty()) list.append(b);
    return list;
}

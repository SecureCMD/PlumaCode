// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// JSON with comments, and what reads it: the settings, the themes, and the editing of one value
// in place (setJsoncValue), which must leave a file that still parses with the new value.

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include "FuzzInput.h"
#include "core/Jsonc.h"
#include "core/Settings.h"
#include "core/Theme.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
    if (size > 64 * 1024) return 0;
    FuzzInput in(data, size);
    const QString key = QString::fromUtf8(in.field()).left(40);
    const bool nested = in.flag();
    const QByteArray jsonc = in.rest();

    (void)plumacode::stripJsonc(jsonc);
    QString error;
    const QJsonDocument doc = plumacode::parseJsonc(jsonc, &error);
    QStringList problems;
    (void)plumacode::Settings::fromJsonc(jsonc, plumacode::Settings::defaults(), &problems);
    (void)plumacode::Settings::commentedOut(jsonc, plumacode::Settings::defaults());
    (void)plumacode::Theme::fromJsonc(jsonc, &error);
    (void)plumacode::Theme::fromJsonc(jsonc, &error, nullptr, true);

    if (!key.isEmpty() && doc.isObject()) {
        const QStringList path = nested ? QStringList{key, QStringLiteral("inner")} : QStringList{key};
        if (const auto edited = plumacode::setJsoncValue(jsonc, path, QJsonValue(42))) {
            QString again;
            const QJsonDocument after = plumacode::parseJsonc(*edited, &again);
            FUZZ_ASSERT(after.isObject());
            QJsonValue v = after.object().value(path[0]);
            if (nested) v = v.toObject().value(path[1]);
            FUZZ_ASSERT(v.toInt() == 42);
        }
    }
    return 0;
}

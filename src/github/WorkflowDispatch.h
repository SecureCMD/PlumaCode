// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// AW-05: running a workflow by hand ("Run workflow" on the web). Whether its file lets it
// (`on: workflow_dispatch`) and the inputs it asks for, read from the `on:` part of the YAML file.
// Only that part is read, with a small reader of YAML's block style (maps, lists, scalars,
// quoted strings, flow lists and block scalars), which is what that part is written in.

#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVariant>

#include <optional>

namespace plumacode::github {

struct WorkflowInput {
    QString name;
    QString description;
    QString type = QStringLiteral("string");  // "string", "boolean", "choice", "number", "environment"
    bool required = false;
    QString defaultValue;
    QStringList options;  // a choice's
};

// The inputs of a workflow run by hand, in the file's order; nullopt when the file does not let
// it be run by hand.
std::optional<QList<WorkflowInput>> dispatchInputs(const QString& yaml);

// What the reader makes of a piece of block YAML: QVariantMap, QVariantList, QString, or an
// invalid QVariant (null). A map keeps its keys in the file's order under kYamlKeys. Exposed for
// the tests.
inline const QString kYamlKeys = QStringLiteral("\u0001keys");
QVariant readYaml(const QString& text);

}  // namespace plumacode::github

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// AW-05: "Run workflow", as on the web: the branch to run it on, and the inputs its file asks
// for on that branch (text, yes/no, a choice, a number, an environment). GitHub takes the order
// and starts the run a few seconds later.

#pragma once

#include <QDialog>
#include <QHash>
#include <QPointer>

#include "github/GitHubSession.h"
#include "github/WorkflowDispatch.h"

class QComboBox;
class QFormLayout;
class QLabel;
class QPushButton;
class QTimer;
class QWidget;

class RunWorkflowDialog : public QDialog {
    Q_OBJECT

public:
    RunWorkflowDialog(plumacode::github::Session* session, const plumacode::github::Workflow& workflow, const QString& branch,
                      QWidget* parent = nullptr);

    QString branch() const;
    // The inputs as GitHub takes them (name → text).
    QJsonObject values() const;
    const QList<plumacode::github::WorkflowInput>& inputs() const { return inputs_; }
    // The widget of input `name` (tests).
    QWidget* inputWidget(const QString& name) const { return widgets_.value(name); }
    QComboBox* branchBox() const { return branch_; }
    QPushButton* runButton() const { return run_; }
    QLabel* messageLabel() const { return message_; }
    bool loading() const { return loading_; }

private:
    void load();
    // The widgets of inputs_, with what was typed in `before` (name → text) where it applies.
    void build(const QJsonObject& before = {});
    void check();
    void start();

    QPointer<plumacode::github::Session> session_;
    plumacode::github::Workflow workflow_;
    QComboBox* branch_ = nullptr;
    QWidget* form_ = nullptr;
    QFormLayout* formLayout_ = nullptr;
    QLabel* message_ = nullptr;
    QPushButton* run_ = nullptr;
    QTimer* wait_ = nullptr;
    QList<plumacode::github::WorkflowInput> inputs_;
    QHash<QString, QWidget*> widgets_;
    bool dispatchable_ = false;
    bool loading_ = false;
    bool sending_ = false;
    int request_ = 0;
};

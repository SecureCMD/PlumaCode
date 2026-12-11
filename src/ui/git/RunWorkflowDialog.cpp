// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/git/RunWorkflowDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleValidator>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

using namespace plumacode::github;

RunWorkflowDialog::RunWorkflowDialog(Session* session, const Workflow& workflow, const QString& branch, QWidget* parent)
    : QDialog(parent), session_(session), workflow_(workflow) {
    setObjectName(QStringLiteral("runWorkflow"));
    setWindowTitle(tr("Run Workflow %1").arg(workflow.name));
    resize(520, 320);
    auto* layout = new QVBoxLayout(this);
    auto* what = new QLabel(tr("Runs %1 (%2) by hand, with what the file asks for on the branch chosen.")
                                .arg(workflow.name.toHtmlEscaped(), QStringLiteral("<code>%1</code>").arg(workflow.path.toHtmlEscaped())),
                            this);
    what->setWordWrap(true);
    layout->addWidget(what);
    auto* top = new QFormLayout;
    branch_ = new QComboBox(this);
    branch_->setObjectName(QStringLiteral("runWorkflowBranch"));
    branch_->setEditable(true);
    branch_->addItem(branch);
    branch_->setCurrentText(branch);
    top->addRow(tr("&Branch:"), branch_);
    layout->addLayout(top);
    form_ = new QWidget(this);
    formLayout_ = new QFormLayout(form_);
    formLayout_->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(form_);
    message_ = new QLabel(this);
    message_->setObjectName(QStringLiteral("runWorkflowMessage"));
    message_->setWordWrap(true);
    layout->addWidget(message_);
    layout->addStretch(1);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    run_ = buttons->addButton(tr("&Run Workflow"), QDialogButtonBox::AcceptRole);
    run_->setObjectName(QStringLiteral("runWorkflowButton"));
    run_->setDefault(true);
    run_->setEnabled(false);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &RunWorkflowDialog::start);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    // The file may differ from branch to branch: read again once the name stops changing.
    wait_ = new QTimer(this);
    wait_->setSingleShot(true);
    wait_->setInterval(400);
    connect(wait_, &QTimer::timeout, this, &RunWorkflowDialog::load);
    connect(branch_, &QComboBox::currentTextChanged, this, [this] {
        dispatchable_ = false;
        check();
        wait_->start();
    });
    if (session_) {
        QPointer<RunWorkflowDialog> self(this);
        session_->branches([self](const QStringList& names, const Error& error) {
            if (!self || !error.ok()) return;
            const QString current = self->branch();
            const QSignalBlocker quiet(self->branch_);
            self->branch_->clear();
            self->branch_->addItems(names);
            if (!names.contains(current)) self->branch_->insertItem(0, current);
            self->branch_->setCurrentText(current);
        });
    }
    load();
}

QString RunWorkflowDialog::branch() const { return branch_->currentText().trimmed(); }

void RunWorkflowDialog::load() {
    wait_->stop();
    const QString ref = branch();
    if (!session_ || ref.isEmpty()) return;
    const int request = ++request_;
    loading_ = true;
    dispatchable_ = false;
    message_->setText(tr("Reading %1 on %2…").arg(workflow_.path, ref));
    check();
    QPointer<RunWorkflowDialog> self(this);
    session_->fileAt(workflow_.path, ref, [self, request, ref](const QString& text, const Error& error) {
        if (!self || request != self->request_) return;
        self->loading_ = false;
        // What was typed stays when the branch changes, for the inputs that are still there.
        const QJsonObject before = self->values();
        self->inputs_.clear();
        if (!error.ok()) {
            self->message_->setText(error.status == 404 ? tr("The branch %1 has no %2.").arg(ref, self->workflow_.path)
                                                        : tr("Could not read the workflow: %1").arg(error.message));
            self->build(before);
            return;
        }
        const auto inputs = dispatchInputs(text);
        if (!inputs) {
            self->message_->setText(tr("This workflow cannot be run by hand on %1: its file has no workflow_dispatch trigger.").arg(ref));
            self->build(before);
            return;
        }
        self->inputs_ = *inputs;
        self->dispatchable_ = true;
        self->message_->setText(inputs->isEmpty() ? tr("It asks for nothing.") : QString());
        self->build(before);
    });
}

void RunWorkflowDialog::build(const QJsonObject& before) {
    while (formLayout_->rowCount() > 0) formLayout_->removeRow(0);
    widgets_.clear();
    for (const WorkflowInput& in : inputs_) {
        const QString was = before.value(in.name).toString(in.defaultValue);
        QWidget* w = nullptr;
        if (in.type == QLatin1String("boolean")) {
            auto* box = new QCheckBox(in.description.isEmpty() ? in.name : in.description, form_);
            box->setChecked(was == QLatin1String("true"));
            connect(box, &QCheckBox::toggled, this, &RunWorkflowDialog::check);
            w = box;
        } else if (in.type == QLatin1String("choice")) {
            auto* box = new QComboBox(form_);
            box->addItems(in.options);
            const int at = box->findText(was);
            if (at >= 0) box->setCurrentIndex(at);
            connect(box, &QComboBox::currentIndexChanged, this, &RunWorkflowDialog::check);
            w = box;
        } else {
            auto* edit = new QLineEdit(was, form_);
            if (in.type == QLatin1String("number")) edit->setValidator(new QDoubleValidator(edit));
            if (in.type == QLatin1String("environment")) edit->setPlaceholderText(tr("An environment of the repository"));
            connect(edit, &QLineEdit::textChanged, this, &RunWorkflowDialog::check);
            w = edit;
        }
        w->setObjectName(QStringLiteral("input_") + in.name);
        w->setToolTip(in.description);
        widgets_.insert(in.name, w);
        QString label = in.name + (in.required ? QStringLiteral(" *") : QString()) + u':';
        if (in.type == QLatin1String("boolean")) label = QString();
        formLayout_->addRow(label, w);
        if (!in.description.isEmpty() && in.type != QLatin1String("boolean")) {
            auto* help = new QLabel(in.description, form_);
            help->setWordWrap(true);
            help->setEnabled(false);  // the softer colour
            formLayout_->addRow(QString(), help);
        }
    }
    check();
}

QJsonObject RunWorkflowDialog::values() const {
    QJsonObject out;
    for (const WorkflowInput& in : inputs_) {
        QWidget* w = widgets_.value(in.name);
        if (auto* box = qobject_cast<QCheckBox*>(w)) out.insert(in.name, box->isChecked() ? QStringLiteral("true") : QStringLiteral("false"));
        else if (auto* combo = qobject_cast<QComboBox*>(w)) out.insert(in.name, combo->currentText());
        else if (auto* edit = qobject_cast<QLineEdit*>(w)) out.insert(in.name, edit->text());
    }
    return out;
}

void RunWorkflowDialog::check() {
    bool ok = dispatchable_ && !loading_ && !sending_ && !branch().isEmpty();
    const QJsonObject v = values();
    for (const WorkflowInput& in : inputs_)
        if (in.required && in.type != QLatin1String("boolean") && v.value(in.name).toString().trimmed().isEmpty()) ok = false;
    run_->setEnabled(ok);
}

void RunWorkflowDialog::start() {
    if (!session_ || !run_->isEnabled()) return;
    sending_ = true;  // until GitHub answers: a second click would run it twice
    run_->setEnabled(false);
    message_->setText(tr("Asking GitHub…"));
    QPointer<RunWorkflowDialog> self(this);
    session_->dispatch(workflow_.id, branch(), values(), [self](const Error& error) {
        if (!self) return;
        self->sending_ = false;
        if (!error.ok()) {
            self->message_->setText(tr("GitHub did not run it: %1").arg(error.message));
            self->check();
            return;
        }
        self->accept();
    });
}

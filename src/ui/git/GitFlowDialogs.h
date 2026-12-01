// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// GT-20..GT-22: the dialogs of git-flow in the repository window: setting it up (the two
// branches and the prefixes), starting a feature, release or hotfix (its name, or the next
// version), and finishing one (how a feature is merged, the tag's message, keeping the branch,
// pushing).

#pragma once

#include <QDialog>
#include <QStringList>

#include "core/GitFlow.h"

class QCheckBox;
class QComboBox;
class QDialogButtonBox;
class QLabel;
class QLineEdit;

class FlowInitDialog : public QDialog {
    Q_OBJECT

public:
    // `config`: what to propose; `branches`: the local branches (a missing development branch
    // is made).
    FlowInitDialog(const plumacode::gitflow::Config& config, const QStringList& branches, QWidget* parent = nullptr);
    plumacode::gitflow::Config config() const;
    QLineEdit* field(const char* name) const;

private:
    void check();
    QStringList branches_;
    QLineEdit* production_ = nullptr;
    QLineEdit* development_ = nullptr;
    QLineEdit* feature_ = nullptr;
    QLineEdit* release_ = nullptr;
    QLineEdit* hotfix_ = nullptr;
    QLineEdit* support_ = nullptr;
    QLineEdit* versionTag_ = nullptr;
    QLabel* note_ = nullptr;
    QDialogButtonBox* buttons_ = nullptr;
};

class FlowStartDialog : public QDialog {
    Q_OBJECT

public:
    // `proposal`: the name to start with (the next version); `branches`: names taken.
    FlowStartDialog(const plumacode::gitflow::Config& config, plumacode::gitflow::Kind kind, const QString& proposal,
                    const QStringList& branches, QWidget* parent = nullptr);
    QString name() const;
    QLineEdit* nameField() const { return name_; }
    bool canStart() const;

private:
    void check();
    plumacode::gitflow::Config config_;
    plumacode::gitflow::Kind kind_;
    QStringList branches_;
    QLineEdit* name_ = nullptr;
    QLabel* note_ = nullptr;
    QDialogButtonBox* buttons_ = nullptr;
};

class FlowFinishDialog : public QDialog {
    Q_OBJECT

public:
    // `remote`: where to push ("" if the repository has none); `remoteBranch`: the branch is
    // published there.
    FlowFinishDialog(const plumacode::gitflow::Config& config, plumacode::gitflow::Kind kind, const QString& name,
                     const QString& remote, bool remoteBranch, QWidget* parent = nullptr);
    plumacode::gitflow::FinishOptions options() const;
    QComboBox* mergeBox() const { return merge_; }
    QCheckBox* keepBox() const { return keep_; }
    QCheckBox* pushBox() const { return push_; }
    QLineEdit* tagMessage() const { return tagMessage_; }

private:
    QString remote_;
    bool remoteBranch_ = false;
    QComboBox* merge_ = nullptr;
    QLineEdit* tagMessage_ = nullptr;
    QCheckBox* keep_ = nullptr;
    QCheckBox* push_ = nullptr;
};

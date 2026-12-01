// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/git/GitFlowDialogs.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

using namespace plumacode;

namespace {

QString kindName(gitflow::Kind kind) {
    switch (kind) {
    case gitflow::Kind::Feature: return QObject::tr("Feature");
    case gitflow::Kind::Release: return QObject::tr("Release");
    case gitflow::Kind::Hotfix: return QObject::tr("Hotfix");
    }
    return {};
}

QLabel* noteLabel(QWidget* parent) {
    auto* note = new QLabel(parent);
    note->setWordWrap(true);
    note->setObjectName(QStringLiteral("gitFlowNote"));
    return note;
}

}  // namespace

FlowInitDialog::FlowInitDialog(const gitflow::Config& config, const QStringList& branches, QWidget* parent)
    : QDialog(parent), branches_(branches) {
    setObjectName(QStringLiteral("gitFlowInit"));
    setWindowTitle(tr("Initialize Git-flow"));
    auto* layout = new QVBoxLayout(this);
    auto* intro = new QLabel(tr("Git-flow works with two long-lived branches: production, with what is released, and "
                                "development, where features meet. Features, releases and hotfixes are branches with "
                                "these prefixes. The same settings as the git flow command."),
                             this);
    intro->setWordWrap(true);
    layout->addWidget(intro);
    auto* form = new QFormLayout;
    auto field = [&](const QString& label, const QString& value, const char* name) {
        auto* edit = new QLineEdit(value, this);
        edit->setObjectName(QString::fromLatin1(name));
        form->addRow(label, edit);
        connect(edit, &QLineEdit::textChanged, this, &FlowInitDialog::check);
        return edit;
    };
    production_ = field(tr("&Production branch:"), config.production, "production");
    development_ = field(tr("&Development branch:"), config.development, "development");
    feature_ = field(tr("&Feature prefix:"), config.feature, "feature");
    release_ = field(tr("&Release prefix:"), config.release, "release");
    hotfix_ = field(tr("&Hotfix prefix:"), config.hotfix, "hotfix");
    support_ = field(tr("&Support prefix:"), config.support, "support");
    versionTag_ = field(tr("&Version tag prefix:"), config.versionTag, "versionTag");
    layout->addLayout(form);
    note_ = noteLabel(this);
    layout->addWidget(note_);
    buttons_ = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons_->button(QDialogButtonBox::Ok)->setText(tr("&Initialize"));
    layout->addWidget(buttons_);
    connect(buttons_, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons_, &QDialogButtonBox::rejected, this, &QDialog::reject);
    check();
}

QLineEdit* FlowInitDialog::field(const char* name) const { return findChild<QLineEdit*>(QString::fromLatin1(name)); }

void FlowInitDialog::check() {
    QString note;
    bool ok = true;
    const QString production = production_->text().trimmed();
    const QString development = development_->text().trimmed();
    if (!branches_.contains(production)) {
        note = tr("There is no branch %1 to use for production.").arg(production);
        ok = false;
    } else if (development.isEmpty() || development == production || !gitflow::validName(development)) {
        note = tr("The development branch needs a name of its own.");
        ok = false;
    } else if (!branches_.contains(development)) {
        note = tr("%1 will be made from %2.").arg(development, production);
    }
    note_->setText(note);
    note_->setVisible(!note.isEmpty());
    buttons_->button(QDialogButtonBox::Ok)->setEnabled(ok);
}

gitflow::Config FlowInitDialog::config() const {
    gitflow::Config c;
    c.production = production_->text().trimmed();
    c.development = development_->text().trimmed();
    c.feature = feature_->text().trimmed();
    c.release = release_->text().trimmed();
    c.hotfix = hotfix_->text().trimmed();
    c.support = support_->text().trimmed();
    c.versionTag = versionTag_->text().trimmed();
    c.initialized = true;
    return c;
}

FlowStartDialog::FlowStartDialog(const gitflow::Config& config, gitflow::Kind kind, const QString& proposal, const QStringList& branches,
                                 QWidget* parent)
    : QDialog(parent), config_(config), kind_(kind), branches_(branches) {
    setObjectName(QStringLiteral("gitFlowStart"));
    setWindowTitle(tr("Start %1").arg(kindName(kind)));
    auto* layout = new QVBoxLayout(this);
    auto* intro = new QLabel(kind == gitflow::Kind::Hotfix ? tr("A hotfix branch starts from %1.").arg(config.production)
                                                           : tr("A %1 branch starts from %2.").arg(kindName(kind).toLower(), config.development),
                             this);
    intro->setWordWrap(true);
    layout->addWidget(intro);
    auto* row = new QHBoxLayout;
    auto* prefix = new QLabel(gitflow::prefix(config, kind), this);
    row->addWidget(prefix);
    name_ = new QLineEdit(proposal, this);
    name_->setObjectName(QStringLiteral("gitFlowName"));
    name_->setPlaceholderText(kind == gitflow::Kind::Feature ? tr("name") : tr("version"));
    name_->setMinimumWidth(260);
    prefix->setBuddy(name_);
    row->addWidget(name_, 1);
    layout->addLayout(row);
    note_ = noteLabel(this);
    layout->addWidget(note_);
    buttons_ = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons_->button(QDialogButtonBox::Ok)->setText(tr("&Start"));
    layout->addWidget(buttons_);
    connect(buttons_, &QDialogButtonBox::accepted, this, [this] {
        if (canStart()) accept();
    });
    connect(buttons_, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(name_, &QLineEdit::textChanged, this, &FlowStartDialog::check);
    name_->selectAll();
    check();
}

QString FlowStartDialog::name() const { return name_->text().trimmed(); }

bool FlowStartDialog::canStart() const {
    return gitflow::validName(name()) && !branches_.contains(gitflow::prefix(config_, kind_) + name());
}

void FlowStartDialog::check() {
    QString note;
    if (!name().isEmpty() && !gitflow::validName(name())) note = tr("git does not take that name for a branch.");
    else if (branches_.contains(gitflow::prefix(config_, kind_) + name())) note = tr("That branch exists already.");
    note_->setText(note);
    note_->setVisible(!note.isEmpty());
    buttons_->button(QDialogButtonBox::Ok)->setEnabled(canStart());
}

FlowFinishDialog::FlowFinishDialog(const gitflow::Config& config, gitflow::Kind kind, const QString& name, const QString& remote,
                                   bool remoteBranch, QWidget* parent)
    : QDialog(parent), remote_(remote), remoteBranch_(remoteBranch) {
    setObjectName(QStringLiteral("gitFlowFinish"));
    setWindowTitle(tr("Finish %1 %2").arg(kindName(kind), name));
    auto* layout = new QVBoxLayout(this);
    const QString branch = gitflow::prefix(config, kind) + name;
    auto* intro = new QLabel(kind == gitflow::Kind::Feature
                                 ? tr("%1 is merged into %2.").arg(branch, config.development)
                                 : tr("%1 is merged into %2, tagged %3, and merged into %4.")
                                       .arg(branch, config.production, config.versionTag + name, config.development),
                             this);
    intro->setWordWrap(true);
    layout->addWidget(intro);
    auto* form = new QFormLayout;
    if (kind == gitflow::Kind::Feature) {
        merge_ = new QComboBox(this);
        merge_->setObjectName(QStringLiteral("gitFlowMerge"));
        merge_->addItem(tr("Merge commit (--no-ff)"));
        merge_->addItem(tr("Rebase, then merge commit"));
        merge_->addItem(tr("Squash into one commit"));
        form->addRow(tr("&How:"), merge_);
    } else {
        tagMessage_ = new QLineEdit(tr("Version %1").arg(name), this);
        tagMessage_->setObjectName(QStringLiteral("gitFlowTagMessage"));
        form->addRow(tr("&Tag message:"), tagMessage_);
    }
    layout->addLayout(form);
    keep_ = new QCheckBox(tr("&Keep the branch"), this);
    keep_->setObjectName(QStringLiteral("gitFlowKeep"));
    layout->addWidget(keep_);
    push_ = new QCheckBox(remote.isEmpty() ? tr("&Push when done (the repository has no remote)") : tr("&Push to %1 when done").arg(remote),
                          this);
    push_->setObjectName(QStringLiteral("gitFlowPush"));
    push_->setEnabled(!remote.isEmpty());
    layout->addWidget(push_);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("&Finish"));
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
}

gitflow::FinishOptions FlowFinishDialog::options() const {
    gitflow::FinishOptions o;
    if (merge_) o.featureMerge = gitflow::FinishOptions::Merge(merge_->currentIndex());
    if (tagMessage_) o.tagMessage = tagMessage_->text().trimmed();
    o.keepBranch = keep_->isChecked();
    o.push = push_->isChecked() && !remote_.isEmpty();
    o.remote = remote_;
    o.remoteBranch = remoteBranch_;
    return o;
}

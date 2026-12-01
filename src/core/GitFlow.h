// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// GT-20..GT-22: git-flow as Tower does it, worked out here without running anything: the
// configuration (the same keys as the `git flow` tool, AVH edition: gitflow.branch.master,
// gitflow.branch.develop, gitflow.prefix.feature…, so a repository set up in a terminal works
// here and the other way round), which kind of branch a name is, the next version, and the git
// commands that start and finish a feature, release or hotfix. GitRepository runs them.

#pragma once

#include <QByteArrayView>
#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace plumacode::gitflow {

struct Config {
    QString production = QStringLiteral("main");
    QString development = QStringLiteral("develop");
    QString feature = QStringLiteral("feature/");
    QString release = QStringLiteral("release/");
    QString hotfix = QStringLiteral("hotfix/");
    QString support = QStringLiteral("support/");
    QString versionTag;  // before a version in its tag ("v" makes "v1.2.0")
    bool initialized = false;  // both branches are set

    bool operator==(const Config&) const = default;
};

// Reads `git config --get-regexp ^gitflow\.` ("key value" lines).
Config parseConfig(QByteArrayView out);
// The `git config` commands that write `config`.
QList<QStringList> configCommands(const Config& config);

enum class Kind { Feature, Release, Hotfix };
QString prefix(const Config& config, Kind kind);
// The branch a kind starts from: development for features and releases, production for hotfixes.
QString base(const Config& config, Kind kind);

// What `branch` is: a feature, release or hotfix (and its name without the prefix), or nothing.
struct FlowBranch {
    Kind kind = Kind::Feature;
    QString name;
};
std::optional<FlowBranch> classify(const Config& config, const QString& branch);

// GT-21: the version a new release (the minor number up) or hotfix (the patch number up) would
// have, from the version tags ("v1.4.2" with versionTag "v"). "1.0.0" when there are none.
QString nextVersion(const QStringList& tags, const QString& versionTag, Kind kind);

// A name git accepts for a branch after the prefix: no spaces, "..", "~^:?*[\", nor ending
// with "/" or ".lock"…
bool validName(const QString& name);

// One git command of a start or finish.
struct Step {
    QStringList arguments;
    bool remote = false;  // talks to a remote (a push)
    bool merge = false;   // a merge or rebase: it may stop with conflicts
};

QList<Step> startSteps(const Config& config, Kind kind, const QString& name);

struct FinishOptions {
    enum class Merge { NoFastForward, Rebase, Squash };
    Merge featureMerge = Merge::NoFastForward;  // features only
    bool keepBranch = false;
    bool push = false;          // the branches merged into (and the tag) sent to `remote`
    QString remote = QStringLiteral("origin");
    bool remoteBranch = false;  // the branch is on `remote` too: deleted there (unless kept)
    QString tagMessage;         // releases and hotfixes; empty: "Version <name>"
};
// GT-22: a feature merged into development; a release or hotfix merged into production,
// tagged, and merged into development; then the branch deleted, and with `push` everything
// sent.
QList<Step> finishSteps(const Config& config, Kind kind, const QString& name, const FinishOptions& options);

}  // namespace plumacode::gitflow

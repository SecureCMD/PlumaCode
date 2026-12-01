// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "core/GitFlow.h"

#include <QRegularExpression>
#include <QVersionNumber>

namespace plumacode::gitflow {

Config parseConfig(QByteArrayView out) {
    Config c;
    bool production = false;
    bool development = false;
    for (const QString& line : QString::fromUtf8(out).split(u'\n', Qt::SkipEmptyParts)) {
        const qsizetype space = line.indexOf(u' ');
        const QString key = (space < 0 ? line : line.left(space)).toLower();
        const QString value = space < 0 ? QString() : line.sliced(space + 1).trimmed();
        if (key == u"gitflow.branch.master" || key == u"gitflow.branch.main") {
            c.production = value;
            production = !value.isEmpty();
        } else if (key == u"gitflow.branch.develop") {
            c.development = value;
            development = !value.isEmpty();
        } else if (key == u"gitflow.prefix.feature") c.feature = value;
        else if (key == u"gitflow.prefix.release") c.release = value;
        else if (key == u"gitflow.prefix.hotfix") c.hotfix = value;
        else if (key == u"gitflow.prefix.support") c.support = value;
        else if (key == u"gitflow.prefix.versiontag") c.versionTag = value;
    }
    c.initialized = production && development;
    return c;
}

QList<QStringList> configCommands(const Config& c) {
    auto set = [](const char* key, const QString& value) {
        return QStringList{QStringLiteral("config"), QString::fromLatin1(key), value};
    };
    return {set("gitflow.branch.master", c.production), set("gitflow.branch.develop", c.development),
            set("gitflow.prefix.feature", c.feature),   set("gitflow.prefix.release", c.release),
            set("gitflow.prefix.hotfix", c.hotfix),     set("gitflow.prefix.support", c.support),
            set("gitflow.prefix.versiontag", c.versionTag)};
}

QString prefix(const Config& c, Kind kind) {
    switch (kind) {
    case Kind::Feature: return c.feature;
    case Kind::Release: return c.release;
    case Kind::Hotfix: return c.hotfix;
    }
    return {};
}

QString base(const Config& c, Kind kind) { return kind == Kind::Hotfix ? c.production : c.development; }

std::optional<FlowBranch> classify(const Config& c, const QString& branch) {
    if (!c.initialized) return std::nullopt;
    for (Kind kind : {Kind::Feature, Kind::Release, Kind::Hotfix}) {
        const QString p = prefix(c, kind);
        if (!p.isEmpty() && branch.startsWith(p) && branch.size() > p.size()) return FlowBranch{kind, branch.sliced(p.size())};
    }
    return std::nullopt;
}

QString nextVersion(const QStringList& tags, const QString& versionTag, Kind kind) {
    QVersionNumber latest;
    for (const QString& tag : tags) {
        if (!tag.startsWith(versionTag)) continue;
        qsizetype suffix = 0;
        const QVersionNumber v = QVersionNumber::fromString(QStringView(tag).sliced(versionTag.size()), &suffix);
        // Only whole versions ("1.2" or "1.2.3"), not "1.2-beta" nor "build-7".
        if (v.isNull() || suffix != tag.size() - versionTag.size()) continue;
        if (v > latest) latest = v;
    }
    if (latest.isNull()) return QStringLiteral("1.0.0");
    const int major = latest.majorVersion();
    const int minor = latest.minorVersion();
    const int patch = latest.microVersion();
    if (kind == Kind::Hotfix) return QStringLiteral("%1.%2.%3").arg(major).arg(minor).arg(patch + 1);
    return QStringLiteral("%1.%2.0").arg(major).arg(minor + 1);
}

bool validName(const QString& name) {
    static const QRegularExpression bad(QStringLiteral(R"([\s~^:?*\[\\]|\.\.|@\{|//)"));
    if (name.isEmpty() || name.contains(bad)) return false;
    if (name.startsWith(u'/') || name.endsWith(u'/') || name.endsWith(u'.') || name.endsWith(QLatin1String(".lock"))) return false;
    if (name.startsWith(u'-') || name == u"@") return false;
    for (const QString& part : name.split(u'/'))
        if (part.startsWith(u'.')) return false;
    for (QChar ch : name)
        if (ch.unicode() < 0x20 || ch.unicode() == 0x7f) return false;
    return true;
}

QList<Step> startSteps(const Config& c, Kind kind, const QString& name) {
    return {{{QStringLiteral("switch"), QStringLiteral("-c"), prefix(c, kind) + name, base(c, kind)}, false, false}};
}

QList<Step> finishSteps(const Config& c, Kind kind, const QString& name, const FinishOptions& o) {
    const QString branch = prefix(c, kind) + name;
    QList<Step> steps;
    auto run = [&steps](QStringList args, bool merge = false, bool remote = false) { steps.append({std::move(args), remote, merge}); };
    auto mergeInto = [&](const QString& target) {
        run({QStringLiteral("switch"), target});
        run({QStringLiteral("merge"), QStringLiteral("--no-ff"), QStringLiteral("--no-edit"), branch}, true);
    };
    QStringList pushed;
    QString tag;
    bool squashed = false;
    if (kind == Kind::Feature) {
        if (o.featureMerge == FinishOptions::Merge::Rebase) {
            // Its commits on top of development first; then the merge keeps them together.
            run({QStringLiteral("rebase"), c.development, branch}, true);
            mergeInto(c.development);
        } else if (o.featureMerge == FinishOptions::Merge::Squash) {
            run({QStringLiteral("switch"), c.development});
            run({QStringLiteral("merge"), QStringLiteral("--squash"), branch}, true);
            run({QStringLiteral("commit"), QStringLiteral("--no-edit"), QStringLiteral("-m"), QStringLiteral("Merge %1 into %2").arg(branch, c.development)});
            squashed = true;
        } else {
            mergeInto(c.development);
        }
        pushed << c.development;
    } else {
        mergeInto(c.production);
        tag = c.versionTag + name;
        const QString message = o.tagMessage.isEmpty() ? QStringLiteral("Version %1").arg(name) : o.tagMessage;
        run({QStringLiteral("tag"), QStringLiteral("-a"), tag, QStringLiteral("-m"), message});
        mergeInto(c.development);
        pushed << c.production << c.development;
    }
    if (!o.keepBranch) run({QStringLiteral("branch"), squashed ? QStringLiteral("-D") : QStringLiteral("-d"), branch});
    if (o.push) {
        QStringList args{QStringLiteral("push"), QStringLiteral("--progress"), o.remote};
        args << pushed;
        if (!tag.isEmpty()) args << QStringLiteral("refs/tags/") + tag;
        run(args, false, true);
        if (o.remoteBranch && !o.keepBranch) run({QStringLiteral("push"), o.remote, QStringLiteral("--delete"), branch}, false, true);
    }
    return steps;
}

}  // namespace plumacode::gitflow

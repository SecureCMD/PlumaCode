// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// GT-20..GT-22: git-flow worked out without git: the configuration read and written with the
// `git flow` tool's keys, branches recognised, the next version, names, and the commands that
// start and finish features, releases and hotfixes.

#include <QTest>

#include "core/GitFlow.h"

using namespace plumacode::gitflow;
using namespace Qt::StringLiterals;

namespace {

QStringList commands(const QList<Step>& steps) {
    QStringList out;
    for (const Step& s : steps) out << s.arguments.join(u' ');
    return out;
}

}  // namespace

class TestGitFlowPlan : public QObject {
    Q_OBJECT

private slots:
    void config() {
        const Config c = parseConfig("gitflow.branch.master master\ngitflow.branch.develop dev\n"
                                     "gitflow.prefix.feature feat/\ngitflow.prefix.release release/\n"
                                     "gitflow.prefix.hotfix hotfix/\ngitflow.prefix.support support/\n"
                                     "gitflow.prefix.versiontag v\n"_ba);
        QVERIFY(c.initialized);
        QCOMPARE(c.production, u"master"_s);
        QCOMPARE(c.development, u"dev"_s);
        QCOMPARE(c.feature, u"feat/"_s);
        QCOMPARE(c.versionTag, u"v"_s);
        // An empty version prefix (AVH writes the key with nothing).
        QCOMPARE(parseConfig("gitflow.branch.master main\ngitflow.branch.develop develop\ngitflow.prefix.versiontag\n"_ba).versionTag,
                 QString());
        QVERIFY(!parseConfig("gitflow.branch.develop develop\n"_ba).initialized);
        QVERIFY(!parseConfig(""_ba).initialized);
        // Written and read back: the same.
        QStringList lines;
        for (const QStringList& cmd : configCommands(c)) lines << cmd[1] + u' ' + cmd[2];
        Config back = parseConfig(lines.join(u'\n').toUtf8());
        QCOMPARE(back, c);
    }

    void classifyBranches() {
        Config c;
        c.initialized = true;
        QCOMPARE(classify(c, u"feature/tabs"_s)->name, u"tabs"_s);
        QCOMPARE(classify(c, u"release/1.2.0"_s)->kind, Kind::Release);
        QCOMPARE(classify(c, u"hotfix/1.1.1"_s)->kind, Kind::Hotfix);
        QVERIFY(!classify(c, u"develop"_s));
        QVERIFY(!classify(c, u"feature/"_s));
        c.initialized = false;
        QVERIFY(!classify(c, u"feature/tabs"_s));
    }

    void versions() {
        const QStringList tags{u"v1.2.0"_s, u"v1.10.3"_s, u"v1.9.9"_s, u"v2.0-beta"_s, u"build-7"_s, u"1.99.0"_s};
        QCOMPARE(nextVersion(tags, u"v"_s, Kind::Release), u"1.11.0"_s);
        QCOMPARE(nextVersion(tags, u"v"_s, Kind::Hotfix), u"1.10.4"_s);
        QCOMPARE(nextVersion(tags, QString(), Kind::Release), u"1.100.0"_s);
        QCOMPARE(nextVersion({}, u"v"_s, Kind::Release), u"1.0.0"_s);
        QCOMPARE(nextVersion({u"v3"_s}, u"v"_s, Kind::Hotfix), u"3.0.1"_s);
    }

    void names() {
        QVERIFY(validName(u"tabs"_s));
        QVERIFY(validName(u"JIRA-12/new-tabs"_s));
        QVERIFY(validName(u"1.2.0"_s));
        for (const QString& bad : {u""_s, u"a b"_s, u"a..b"_s, u"a~1"_s, u"x:y"_s, u"x/"_s, u"/x"_s, u"x.lock"_s, u".x"_s, u"a//b"_s,
                                   u"-x"_s, u"what?"_s})
            QVERIFY2(!validName(bad), qPrintable(bad));
    }

    void start() {
        Config c;
        QCOMPARE(commands(startSteps(c, Kind::Feature, u"tabs"_s)), QStringList{u"switch -c feature/tabs develop"_s});
        QCOMPARE(commands(startSteps(c, Kind::Hotfix, u"1.0.1"_s)), QStringList{u"switch -c hotfix/1.0.1 main"_s});
    }

    void finishFeature() {
        Config c;
        FinishOptions o;
        QCOMPARE(commands(finishSteps(c, Kind::Feature, u"tabs"_s, o)),
                 (QStringList{u"switch develop"_s, u"merge --no-ff --no-edit feature/tabs"_s, u"branch -d feature/tabs"_s}));
        o.featureMerge = FinishOptions::Merge::Rebase;
        o.push = true;
        o.remoteBranch = true;
        const QList<Step> steps = finishSteps(c, Kind::Feature, u"tabs"_s, o);
        QCOMPARE(commands(steps), (QStringList{u"rebase develop feature/tabs"_s, u"switch develop"_s, u"merge --no-ff --no-edit feature/tabs"_s,
                                               u"branch -d feature/tabs"_s, u"push --progress origin develop"_s,
                                               u"push origin --delete feature/tabs"_s}));
        QVERIFY(steps[0].merge);
        QVERIFY(steps[4].remote);
        o = {};
        o.featureMerge = FinishOptions::Merge::Squash;
        o.keepBranch = true;
        QCOMPARE(commands(finishSteps(c, Kind::Feature, u"tabs"_s, o)),
                 (QStringList{u"switch develop"_s, u"merge --squash feature/tabs"_s, u"commit --no-edit -m Merge feature/tabs into develop"_s}));
    }

    void finishRelease() {
        Config c;
        c.versionTag = u"v"_s;
        FinishOptions o;
        o.push = true;
        o.tagMessage = u"Spring"_s;
        QCOMPARE(commands(finishSteps(c, Kind::Release, u"1.2.0"_s, o)),
                 (QStringList{u"switch main"_s, u"merge --no-ff --no-edit release/1.2.0"_s, u"tag -a v1.2.0 -m Spring"_s,
                              u"switch develop"_s, u"merge --no-ff --no-edit release/1.2.0"_s, u"branch -d release/1.2.0"_s,
                              u"push --progress origin main develop refs/tags/v1.2.0"_s}));
        o = {};
        QCOMPARE(finishSteps(c, Kind::Hotfix, u"1.1.1"_s, o)[2].arguments,
                 (QStringList{u"tag"_s, u"-a"_s, u"v1.1.1"_s, u"-m"_s, u"Version 1.1.1"_s}));
    }
};

QTEST_GUILESS_MAIN(TestGitFlowPlan)
#include "tst_gitflowplan.moc"

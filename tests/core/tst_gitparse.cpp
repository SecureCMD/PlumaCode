// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// GT-02, GT-07: git's output read into the repository window's structures, and the words that
// change between two lines.

#include <QTest>

#include "core/GitParse.h"
#include "core/WordDiff.h"

using namespace plumacode;
using namespace plumacode::gitparse;
using namespace Qt::StringLiterals;

class TestGitParse : public QObject {
    Q_OBJECT

private slots:
    void status() {
        const QByteArray out =
            "# branch.oid 1b6186e6b5400bc8e932ca98cdfede31bbfef117\0"
            "# branch.head feature/tabs\0"
            "# branch.upstream origin/feature/tabs\0"
            "# branch.ab +2 -1\0"
            "1 A. N... 000000 100644 100644 0000000000000000000000000000000000000000 bdc955b7 bin.dat\0"
            "2 R. N... 100644 100644 100644 78981922 78981922 R100 g.txt\0f one.txt\0"
            "1 .M N... 100644 100644 100644 35e695e8 35e695e8 \xc3\xb1 a.txt\0"
            "u UU N... 100644 100644 100644 100644 aaaa bbbb cccc both.txt\0"
            "1 .M S.M. 160000 160000 160000 dddd dddd lib/sub\0"
            "? new file.txt\0"_ba;
        const auto status = parseStatus(out);
        QVERIFY(status);
        QCOMPARE(status->oid, QStringLiteral("1b6186e6b5400bc8e932ca98cdfede31bbfef117"));
        QCOMPARE(status->branch, QStringLiteral("feature/tabs"));
        QCOMPARE(status->upstream, QStringLiteral("origin/feature/tabs"));
        QCOMPARE(status->ahead, 2);
        QCOMPARE(status->behind, 1);
        QCOMPARE(status->files.size(), 6);
        QCOMPARE(status->files[0].path, QStringLiteral("bin.dat"));
        QCOMPARE(status->files[0].letter(), 'A');
        QVERIFY(status->files[0].hasStaged() && !status->files[0].hasUnstaged());
        QCOMPARE(status->files[1].path, QStringLiteral("g.txt"));
        QCOMPARE(status->files[1].originalPath, QStringLiteral("f one.txt"));
        QCOMPARE(status->files[1].similarity, 100);
        QCOMPARE(status->files[1].letter(), 'R');
        QCOMPARE(status->files[2].path, QStringLiteral("ñ a.txt"));
        QCOMPARE(status->files[2].letter(), 'M');
        QVERIFY(!status->files[2].hasStaged() && status->files[2].hasUnstaged());
        QVERIFY(status->files[3].conflicted);
        QCOMPARE(status->files[3].letter(), 'C');
        QVERIFY(status->files[4].submodule);
        QCOMPARE(status->files[4].path, QStringLiteral("lib/sub"));
        QVERIFY(status->files[5].untracked);
        QCOMPARE(status->files[5].path, QStringLiteral("new file.txt"));
        QCOMPARE(status->files[5].letter(), 'U');
    }

    void statusBeforeFirstCommitAndDetached() {
        auto status = parseStatus("# branch.oid (initial)\0# branch.head main\0"_ba);
        QVERIFY(status);
        QVERIFY(status->oid.isEmpty());
        QCOMPARE(status->branch, QStringLiteral("main"));
        status = parseStatus("# branch.oid abc\0# branch.head (detached)\0"_ba);
        QVERIFY(status && status->branch.isEmpty());
        QVERIFY(parseStatus(""_ba));
        QVERIFY(!parseStatus("fatal: not a git repository"));
    }

    void refs() {
        const QByteArray out =
            "refs/heads/develop\0aaa\0\0*\0origin/develop\0ahead 2, behind 3\0" "1700000000\0\0Merge things\n"
            "refs/heads/feature/x\0bbb\0\0 \0origin/feature/x\0gone\0" "1700000001\0\0Work\n"
            "refs/heads/main\0ccc\0\0 \0\0\0" "1700000002\0\0Release\n"
            "refs/remotes/origin/HEAD\0ccc\0\0 \0\0\0" "1700000002\0\0Release\n"
            "refs/remotes/origin/main\0ccc\0\0 \0\0\0" "1700000002\0\0Release\n"
            "refs/tags/v1.0\0tagobj\0ccc\0 \0\0\0\0" "1700000003\0Release\n"_ba;
        const QList<Ref> refs = parseRefs(out);
        QCOMPARE(refs.size(), 5);
        QCOMPARE(refs[0].name, QStringLiteral("develop"));
        QVERIFY(refs[0].head);
        QCOMPARE(refs[0].upstream, QStringLiteral("origin/develop"));
        QCOMPARE(refs[0].ahead, 2);
        QCOMPARE(refs[0].behind, 3);
        QCOMPARE(refs[0].date, 1700000000);
        QCOMPARE(refs[0].subject, QStringLiteral("Merge things"));
        QVERIFY(refs[1].upstreamGone);
        QVERIFY(!refs[1].head);
        QCOMPARE(refs[2].upstream, QString());
        QCOMPARE(refs[3].kind, Ref::Kind::Remote);
        QCOMPARE(refs[3].name, QStringLiteral("origin/main"));
        QCOMPARE(refs[3].remote, QStringLiteral("origin"));
        QCOMPARE(refs[4].kind, Ref::Kind::Tag);
        QCOMPARE(refs[4].oid, QStringLiteral("ccc"));  // the commit, not the tag object
        QCOMPARE(refs[4].date, 1700000003);
    }

    void stashes() {
        const QList<Stash> list = parseStashes("stash@{0}\x1f" "1700000000\x1fWIP on main: abc x\0\nstash@{1}\x1f" "1600000000\x1fOn dev: mine\0"_ba);
        QCOMPARE(list.size(), 2);
        QCOMPARE(list[0].index, 0);
        QCOMPARE(list[0].message, QStringLiteral("WIP on main: abc x"));
        QCOMPARE(list[1].index, 1);
        QCOMPARE(list[1].date, 1600000000);
    }

    void unquote() {
        QCOMPARE(unquotePath("plain name.txt"), QStringLiteral("plain name.txt"));
        QCOMPARE(unquotePath("\"tab\\there\""), QStringLiteral("tab\there"));
        QCOMPARE(unquotePath("\"\\303\\261.txt\""), QStringLiteral("ñ.txt"));
        QCOMPARE(unquotePath("\"q\\\"b\\\\\""), QStringLiteral("q\"b\\"));
    }

    void diff() {
        const QByteArray out =
            "diff --git a/src/a.cpp b/src/a.cpp\n"
            "index 1111111..2222222 100644\n"
            "--- a/src/a.cpp\n"
            "+++ b/src/a.cpp\n"
            "@@ -1,4 +1,5 @@ int main()\n"
            " one\n"
            "-two\n"
            "+TWO\n"
            "+2b\n"
            " three\n"
            "\n"  // a context line whose space an editor dropped
            "@@ -10 +11 @@\n"
            "-last\n"
            "\\ No newline at end of file\n"
            "+last\n"
            "diff --git a/new file.txt b/new file.txt\n"
            "new file mode 100644\n"
            "index 0000000..3333333\n"
            "--- /dev/null\n"
            "+++ b/new file.txt\t\n"
            "@@ -0,0 +1 @@\n"
            "+hi\n"
            "diff --git a/gone.txt b/gone.txt\n"
            "deleted file mode 100644\n"
            "index 4444444..0000000\n"
            "--- a/gone.txt\n"
            "+++ /dev/null\n"
            "@@ -1 +0,0 @@\n"
            "-bye\n"
            "diff --git a/old name.txt b/new name.txt\n"
            "similarity index 100%\n"
            "rename from old name.txt\n"
            "rename to new name.txt\n"
            "diff --git a/img.png b/img.png\n"
            "index 5555555..6666666 100644\n"
            "Binary files a/img.png and b/img.png differ\n"
            "diff --git a/run.sh b/run.sh\n"
            "old mode 100644\n"
            "new mode 100755\n"
            "diff --git a/b.bin b/b.bin\n"
            "new file mode 100644\n"
            "index 0000000..7777777\n"
            "Binary files /dev/null and b/b.bin differ\n"_ba;
        const QList<FileDiff> files = parseDiff(out);
        QCOMPARE(files.size(), 7);

        const FileDiff& a = files[0];
        QCOMPARE(a.path(), QStringLiteral("src/a.cpp"));
        QCOMPARE(a.hunks.size(), 2);
        const Hunk& h = a.hunks[0];
        QCOMPARE(h.oldStart, 1);
        QCOMPARE(h.oldCount, 4);
        QCOMPARE(h.newStart, 1);
        QCOMPARE(h.newCount, 5);
        QCOMPARE(h.section, QByteArray("int main()"));
        QCOMPARE(h.lines.size(), 6);
        QCOMPARE(h.lines[1].kind, DiffLine::Kind::Removed);
        QCOMPARE(h.lines[1].oldLine, 2);
        QCOMPARE(h.lines[1].newLine, 0);
        QCOMPARE(h.lines[2].kind, DiffLine::Kind::Added);
        QCOMPARE(h.lines[2].newLine, 2);
        QCOMPARE(h.lines[2].text, QByteArray("TWO"));
        QCOMPARE(h.lines[4].oldLine, 3);
        QCOMPARE(h.lines[4].newLine, 4);
        QCOMPARE(h.lines[5].text, QByteArray());
        QCOMPARE(h.lines[5].oldLine, 4);
        const Hunk& h2 = a.hunks[1];
        QCOMPARE(h2.oldStart, 10);
        QCOMPARE(h2.oldCount, 1);
        QCOMPARE(h2.lines.size(), 2);
        QVERIFY(h2.lines[0].noNewline);
        QVERIFY(!h2.lines[1].noNewline);

        QVERIFY(files[1].added());
        QCOMPARE(files[1].newPath, QStringLiteral("new file.txt"));
        QCOMPARE(files[1].newMode, QStringLiteral("100644"));
        QCOMPARE(files[1].hunks[0].lines[0].newLine, 1);

        QVERIFY(files[2].deleted());
        QCOMPARE(files[2].oldPath, QStringLiteral("gone.txt"));

        QVERIFY(files[3].renamed);
        QCOMPARE(files[3].oldPath, QStringLiteral("old name.txt"));
        QCOMPARE(files[3].newPath, QStringLiteral("new name.txt"));
        QCOMPARE(files[3].similarity, 100);
        QVERIFY(files[3].hunks.isEmpty());

        QVERIFY(files[4].binary);
        QCOMPARE(files[4].path(), QStringLiteral("img.png"));
        QVERIFY(!files[4].added() && !files[4].deleted());

        QCOMPARE(files[5].path(), QStringLiteral("run.sh"));
        QCOMPARE(files[5].newMode, QStringLiteral("100755"));

        QVERIFY(files[6].binary);
        QVERIFY(files[6].added());
        QCOMPARE(files[6].newPath, QStringLiteral("b.bin"));
    }

    void words() {
        auto changes = worddiff::compare("int count = 0;", "int total = 10;");
        QCOMPARE(changes.removed, (QList<worddiff::Range>{{4, 5}, {12, 1}}));
        QCOMPARE(changes.added, (QList<worddiff::Range>{{4, 5}, {12, 2}}));
        changes = worddiff::compare("same", "same");
        QVERIFY(changes.removed.isEmpty() && changes.added.isEmpty());
        // Nothing in common worth showing: the line's colour says enough.
        changes = worddiff::compare("completely different", "nothing alike here at all");
        QVERIFY(changes.removed.isEmpty() && changes.added.isEmpty());
        // UTF-8 stays whole.
        changes = worddiff::compare("año = 1", "años = 1");
        QCOMPARE(changes.removed, (QList<worddiff::Range>{{0, 4}}));
        QCOMPARE(changes.added, (QList<worddiff::Range>{{0, 5}}));
    }

    // GT-11: a hunk, or some of its lines, as a patch for `git apply`.
    void patchOfLines() {
        const QList<FileDiff> d = parseDiff("diff --git a/f.txt b/f.txt\n"
                                            "--- a/f.txt\n"
                                            "+++ b/f.txt\n"
                                            "@@ -1,4 +1,4 @@ ctx\n"
                                            " one\n"
                                            "-two\n"
                                            "-three\n"
                                            "+TWO\n"
                                            "+THREE\n"
                                            " four\n"
                                            "@@ -10,2 +10,3 @@\n"
                                            " ten\n"
                                            "+ten and a half\n"
                                            " eleven\n"_ba);
        QCOMPARE(d.size(), 1);
        // The whole of the second hunk, forward: as it was.
        QCOMPARE(buildPatch(d[0], {{1, {}}}, false), "diff --git a/f.txt b/f.txt\n--- a/f.txt\n+++ b/f.txt\n"
                                                     "@@ -10,2 +10,3 @@\n ten\n+ten and a half\n eleven\n"_ba);
        // Only "-two" and "+TWO", forward: "three" stays, "+THREE" is left out.
        QCOMPARE(buildPatch(d[0], {{0, {1, 3}}}, false), "diff --git a/f.txt b/f.txt\n--- a/f.txt\n+++ b/f.txt\n"
                                                         "@@ -1,4 +1,4 @@\n one\n-two\n three\n+TWO\n four\n"_ba);
        // The same lines, reverse: "-three" is gone (left out), "+THREE" stays as context.
        QCOMPARE(buildPatch(d[0], {{0, {1, 3}}}, true), "diff --git a/f.txt b/f.txt\n--- a/f.txt\n+++ b/f.txt\n"
                                                        "@@ -1,4 +1,4 @@\n one\n-two\n+TWO\n THREE\n four\n"_ba);
        // Two hunks, the first one adding one line less than it did: the second's new side moves.
        QCOMPARE(buildPatch(d[0], {{0, {1, 2, 3}}, {1, {}}}, false),
                 "diff --git a/f.txt b/f.txt\n--- a/f.txt\n+++ b/f.txt\n"
                 "@@ -1,4 +1,3 @@\n one\n-two\n-three\n+TWO\n four\n"
                 "@@ -10,2 +9,3 @@\n ten\n+ten and a half\n eleven\n"_ba);
        // Context only: nothing to apply.
        QVERIFY(buildPatch(d[0], {{0, {0, 5}}}, false).isEmpty());
    }

    void patchOfNewFile() {
        const QList<FileDiff> d = parseDiff("diff --git a/n b/n\n"
                                            "new file mode 100755\n"
                                            "--- /dev/null\n"
                                            "+++ b/n\n"
                                            "@@ -0,0 +1,3 @@\n"
                                            "+a\n"
                                            "+b\n"
                                            "+c\n"
                                            "\\ No newline at end of file\n"_ba);
        QVERIFY(d[0].added());
        // Part of it staged: still a new file.
        QCOMPARE(buildPatch(d[0], {{0, {0, 2}}}, false), "diff --git a/n b/n\nnew file mode 100755\n--- /dev/null\n+++ b/n\n"
                                                         "@@ -0,0 +1,2 @@\n+a\n+c\n\\ No newline at end of file\n"_ba);
        // Part of it unstaged: the file stays, with the rest.
        QCOMPARE(buildPatch(d[0], {{0, {1}}}, true), "diff --git a/n b/n\n--- a/n\n+++ b/n\n"
                                                     "@@ -1,2 +1,3 @@\n a\n+b\n c\n\\ No newline at end of file\n"_ba);
        // All of it unstaged: the file goes.
        QVERIFY(buildPatch(d[0], {{0, {}}}, true).startsWith("diff --git a/n b/n\nnew file mode 100755\n--- /dev/null\n"_ba));
    }

    void quotedPaths() {
        QCOMPARE(quotePath(u"a b/ñ.txt"_s), "a b/ñ.txt"_ba);
        QCOMPARE(quotePath(u"tab\there"_s), "\"tab\\there\""_ba);
        QCOMPARE(unquotePath(quotePath(u"q\"uo\\te"_s)), u"q\"uo\\te"_s);
    }

    // GT-42, GT-43.
    void blame() {
        const QByteArray a(40, 'a');
        const QByteArray b(40, 'b');
        const QByteArray out = a + " 1 1 2\nauthor Ana\nauthor-mail <a@x>\nauthor-time 1700000000\nsummary First\nfilename f.txt\n\tone\n"
                             + a + " 2 2\n\ttwo\n"
                             + b + " 5 3 1\nauthor Bo\nauthor-time 1700000500\nsummary Second\nprevious " + a + " f.txt\nfilename old name.txt\n\tthree\n";
        const QList<BlameLine> lines = parseBlame(out);
        QCOMPARE(lines.size(), 3);
        QCOMPARE(lines[0].author, u"Ana"_s);
        QCOMPARE(lines[0].authorEmail, u"a@x"_s);
        QCOMPARE(lines[1].summary, u"First"_s);  // the headers from the first time
        QCOMPARE(lines[1].text, "two"_ba);
        QCOMPARE(lines[2].line, 3);
        QCOMPARE(lines[2].originalLine, 5);
        QCOMPARE(lines[2].originalPath, u"old name.txt"_s);
        QCOMPARE(lines[2].date, 1700000500);
        QVERIFY(!lines[0].uncommitted());
    }

    void submodulesAndWorktrees() {
        const QByteArray sha(40, 'c');
        const QList<Submodule> m = parseSubmodules(" " + sha + " lib/one (v1.0)\n+" + sha + " lib/two\n-" + sha + " lib/three\n");
        QCOMPARE(m.size(), 3);
        QCOMPARE(m[0].path, u"lib/one"_s);
        QCOMPARE(m[0].describe, u"(v1.0)"_s);
        QCOMPARE(m[1].state, '+');
        QCOMPARE(m[2].state, '-');
        const QList<Worktree> w = parseWorktrees("worktree /src/app\nHEAD " + sha + "\nbranch refs/heads/main\n\n"
                                                 "worktree /src/app-fix\nHEAD " + sha + "\ndetached\nlocked\n\n");
        QCOMPARE(w.size(), 2);
        QCOMPARE(w[0].branch, u"main"_s);
        QVERIFY(w[1].branch.isEmpty());
        QVERIFY(w[1].locked);
    }
};

QTEST_GUILESS_MAIN(TestGitParse)
#include "tst_gitparse.moc"

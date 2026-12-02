// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// .gitignore syntax (B-03, B-05): globs as git's wildmatch and the rules of gitignore(5),
// with the examples of git's documentation.

#include <QTest>

#include "search/GitIgnore.h"

using plumacode::GitIgnore;
using plumacode::IgnoreRules;
using plumacode::wildmatch;

namespace {

bool ignored(const GitIgnore& rules, const char* path, bool isDir = false) {
    return rules.match(QString::fromUtf8(path), isDir) == GitIgnore::Match::Ignored;
}

}  // namespace

class TestGitIgnore : public QObject {
    Q_OBJECT

private slots:
    void wildmatch_data() {
        QTest::addColumn<QString>("pattern");
        QTest::addColumn<QString>("text");
        QTest::addColumn<bool>("pathname");
        QTest::addColumn<bool>("expected");
        auto row = [](const char* p, const char* t, bool pathname, bool expected) {
            QTest::addRow("%s ~ %s%s", p, t, pathname ? "" : " (no pathname)")
                << QString::fromUtf8(p) << QString::fromUtf8(t) << pathname << expected;
        };
        // From git's t/t3070-wildmatch.sh.
        row("foo", "foo", true, true);
        row("bar", "foo", true, false);
        row("", "", true, true);
        row("???", "foo", true, true);
        row("??", "foo", true, false);
        row("*", "foo", true, true);
        row("f*", "foo", true, true);
        row("*f", "foo", true, false);
        row("*foo*", "foo", true, true);
        row("*ob*a*r*", "foobar", true, true);
        row("*ab", "aaaaaaabababab", true, true);
        row("foo\\*", "foo*", true, true);
        row("foo\\*bar", "foobar", true, false);
        row("f\\\\oo", "f\\oo", true, true);
        row("*[al]?", "ball", true, true);
        row("[ten]", "ten", true, false);
        row("**[!te]", "ten", true, true);
        row("**[!ten]", "ten", true, false);
        row("t[a-g]n", "ten", true, true);
        row("t[!a-g]n", "ten", true, false);
        row("t[!a-g]n", "ton", true, true);
        row("t[^a-g]n", "ton", true, true);
        row("a[]]b", "a]b", true, true);
        row("a[]-]b", "a-b", true, true);
        row("a[]-]b", "a]b", true, true);
        row("a[]-]b", "aab", true, false);
        row("a[]a-]b", "aab", true, true);
        row("]", "]", true, true);
        row("foo*bar", "foo/baz/bar", true, false);
        row("foo**bar", "foo/baz/bar", true, false);
        row("foo**bar", "foobazbar", true, true);
        row("foo/**/bar", "foo/baz/bar", true, true);
        row("foo/**/**/bar", "foo/baz/bar", true, true);
        row("foo/**/bar", "foo/b/a/z/bar", true, true);
        row("foo/**/bar", "foo/bar", true, true);
        row("foo/**/**/bar", "foo/b/a/z/bar", true, true);
        row("foo?bar", "foo/bar", true, false);
        row("foo[/]bar", "foo/bar", true, false);
        row("f[^eiu][^eiu][^eiu][^eiu][^eiu]r", "foo/bar", true, false);
        row("f[^eiu][^eiu][^eiu][^eiu][^eiu]r", "foo-bar", true, true);
        row("**/foo", "foo", true, true);
        row("**/foo", "XXX/foo", true, true);
        row("**/foo", "bar/baz/foo", true, true);
        row("*/foo", "bar/baz/foo", true, false);
        row("**/bar*", "foo/bar/baz", true, false);
        row("**/bar/*", "deep/foo/bar/baz", true, true);
        row("**/bar/*", "deep/foo/bar/baz/", true, false);
        row("**/bar/**", "deep/foo/bar/baz/", true, true);
        row("**/bar/*", "deep/foo/bar", true, false);
        row("**/bar/**", "deep/foo/bar/", true, true);
        row("**/bar**", "foo/bar/baz", true, false);
        row("*/bar/**", "foo/bar/baz/x", true, true);
        row("*/bar/**", "deep/foo/bar/baz/x", true, false);
        row("**/bar/*/*", "deep/foo/bar/baz/x", true, true);
        row("a/**", "a", true, false);
        row("a/**", "a/b/c", true, true);
        row("-*-*-*-*-*-*-12-*-*-*-m-*-*-*", "-adobe-courier-bold-o-normal--12-120-75-75-m-70-iso8859-1", true, true);
        row("-*-*-*-*-*-*-12-*-*-*-m-*-*-*", "-adobe-courier-bold-o-normal--12-120-75-75-X-70-iso8859-1", true, false);
        row("XXX/*/*/*/*/*/*/12/*/*/*/m/*/*/*", "XXX/adobe/courier/bold/o/normal//12/120/75/75/m/70/iso8859/1", true, true);
        row("**/*a*b*g*n*t", "abcd/abcdefg/abcdefghijk/abcdefghijklmnop.txt", true, true);
        row("**/*a*b*g*n*t", "abcd/abcdefg/abcdefghijk/abcdefghijklmnop.txtz", true, false);
        row("[", "[", true, false);  // an unclosed class matches nothing
        // Without pathname, * and ? match "/" too.
        row("foo*bar", "foo/baz/bar", false, true);
        row("foo?bar", "foo/bar", false, true);
        // A character is a UTF-8 sequence, not a byte.
        row("caf?", "café", true, true);
        row("caf?", "cafe\xcc\x81", true, false);  // e + combining accent: two characters
        row("?.txt", "😀.txt", true, true);
        row("[á-é]x", "éx", true, true);
        row("[!é]x", "éx", true, false);
        row("ñ*", "ñandú", true, true);
    }

    void wildmatch() {
        QFETCH(QString, pattern);
        QFETCH(QString, text);
        QFETCH(bool, pathname);
        QFETCH(bool, expected);
        QCOMPARE(::wildmatch(pattern, text, pathname), expected);
    }

    // The examples of gitignore(5).
    void documentationExamples() {
        const GitIgnore hello(u"hello.*");
        QVERIFY(ignored(hello, "hello.c"));
        QVERIFY(ignored(hello, "src/hello.h"));
        QVERIFY(!ignored(hello, "hello"));

        const GitIgnore anchored(u"/foo");  // only at the root
        QVERIFY(ignored(anchored, "foo"));
        QVERIFY(!ignored(anchored, "a/foo"));

        const GitIgnore dir(u"foo/");  // folders only, at any depth
        QVERIFY(ignored(dir, "foo", true));
        QVERIFY(ignored(dir, "a/foo", true));
        QVERIFY(!ignored(dir, "foo", false));

        const GitIgnore middle(u"doc/frotz/");  // a slash in the middle anchors it
        QVERIFY(ignored(middle, "doc/frotz", true));
        QVERIFY(!ignored(middle, "a/doc/frotz", true));

        const GitIgnore star(u"foo/*");  // "*" does not cross folders
        QVERIFY(ignored(star, "foo/test.json"));
        QVERIFY(ignored(star, "foo/bar", true));
        QVERIFY(!ignored(star, "foo/bar/hello.c"));

        const GitIgnore inside(u"abc/**");
        QVERIFY(ignored(inside, "abc/x"));
        QVERIFY(ignored(inside, "abc/x/y.c"));
        QVERIFY(!ignored(inside, "abc", true));

        const GitIgnore between(u"a/**/b");
        QVERIFY(ignored(between, "a/b"));
        QVERIFY(ignored(between, "a/x/b"));
        QVERIFY(ignored(between, "a/x/y/b"));

        const GitIgnore anywhere(u"**/foo/bar");
        QVERIFY(ignored(anywhere, "foo/bar"));
        QVERIFY(ignored(anywhere, "x/y/foo/bar"));
    }

    void syntax() {
        // Comments, blank lines, CRLF.
        const GitIgnore comments(u"# a comment\r\n\r\n*.log\r\n");
        QVERIFY(ignored(comments, "x.log"));
        QVERIFY(!ignored(comments, "# a comment"));
        // Negation: the last rule that matches decides.
        const GitIgnore negated(u"*.log\n!keep.log");
        QVERIFY(ignored(negated, "x.log"));
        QCOMPARE(negated.match(u"keep.log", false), GitIgnore::Match::Included);
        QCOMPARE(negated.match(u"x.txt", false), GitIgnore::Match::None);
        // Escapes.
        const GitIgnore escaped(u"\\#hash\n\\!bang\nspace\\ ");
        QVERIFY(ignored(escaped, "#hash"));
        QVERIFY(ignored(escaped, "!bang"));
        QVERIFY(ignored(escaped, "space "));
        // Trailing spaces go.
        const GitIgnore trailing(u"build   ");
        QVERIFY(ignored(trailing, "build", true));
    }

    // A .gitignore in a subfolder applies below it, relative to it.
    void nestedFiles() {
        const GitIgnore sub(u"*.tmp\n/gen", QStringLiteral("sub/"));
        QVERIFY(ignored(sub, "sub/x.tmp"));
        QVERIFY(ignored(sub, "sub/a/x.tmp"));
        QVERIFY(ignored(sub, "sub/gen", true));
        QVERIFY(!ignored(sub, "sub/a/gen", true));
        QVERIFY(!ignored(sub, "x.tmp"));
        QVERIFY(!ignored(sub, "other/x.tmp"));

        // A deeper file wins over the root's.
        const GitIgnore root(u"*.txt");
        const GitIgnore keep(u"!keep.txt", QStringLiteral("docs/"));
        IgnoreRules rules;
        rules.add(&root);
        rules.add(&keep);
        QVERIFY(rules.isIgnored(u"notes.txt", false));
        QVERIFY(rules.isIgnored(u"keep.txt", false));
        QVERIFY(!rules.isIgnored(u"docs/keep.txt", false));
        QVERIFY(rules.isIgnored(u"docs/other.txt", false));
        rules.removeLast();
        QVERIFY(rules.isIgnored(u"docs/keep.txt", false));
    }
};

QTEST_GUILESS_MAIN(TestGitIgnore)
#include "tst_gitignore.moc"

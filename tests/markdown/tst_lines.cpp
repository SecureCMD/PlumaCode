// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// What the live preview draws for each line (MdLines), straight from the parser.

#include <QTest>

#include "core/SyntaxHighlighter.h"
#include "markdown/MdLines.h"

using plumamd::Align;
using plumamd::LineInfo;
using plumamd::LineKind;

namespace {

std::vector<LineInfo> describe(const QString& markdown, bool frontMatter = true) {
    const QStringList lines = markdown.split(u'\n');
    const plumamd::LineProvider provider = [&lines](int i) { return lines.at(i); };
    plumamd::ParseOptions options;
    options.frontMatter = frontMatter;
    const plumamd::CutPredicate cut = [](int) { return true; };
    std::vector<plumamd::Chunk> chunks;
    plumamd::References refs;
    for (int line = 0; line < lines.size(); line += chunks.back().lineCount()) {
        chunks.push_back(plumamd::parseChunk(provider, line, int(lines.size()), cut, options));
        plumamd::addDefinitions(refs, chunks.back().definitions);
    }
    std::vector<LineInfo> infos;
    for (const plumamd::Chunk& chunk : chunks) {
        const size_t base = infos.size();
        infos.resize(base + size_t(chunk.lineCount()));
        for (int l = 0; l < chunk.lineCount(); ++l)
            plumamd::describeLines(chunk, l, refs, options,
                                   [&](int local, LineInfo&& info) { infos[base + size_t(local)] = std::move(info); });
    }
    return infos;
}

bool hidden(const LineInfo& info, int from, int to) {
    for (int i = from; i < to; ++i)
        if (!(info.roles.at(i) & plumamd::RoleMarker)) return false;
    return true;
}

}  // namespace

class TestLines : public QObject {
    Q_OBJECT

private slots:
    void nestedBulletLists();
    void orderedLists();
    void taskInsideAList();
    void listInsideAQuote();
    void codeBlockSyntax();
    void unknownLanguageHasNoSyntax();
    void tableCellsAndAlignment();
    void frontMatter();
    void unclosedFrontMatterIsMarkdown();
    void frontMatterOnlyWhenEnabled();
};

void TestLines::nestedBulletLists() {
    const auto l = describe(QStringLiteral("- one\n  - two\n    - three\n  continued\n- four"));
    QCOMPARE(l[0].listDepth, 1);
    QCOMPARE(l[1].listDepth, 2);
    QCOMPARE(l[2].listDepth, 3);
    QCOMPARE(l[2].listMarker, 4);
    QCOMPARE(l[2].listMarkerLength, 1);
    QVERIFY(!l[2].orderedList);
    QCOMPARE(l[2].prefixEnd, 6);  // "    - " is container syntax
    QVERIFY(hidden(l[2], 0, 6));
    QVERIFY(!(l[2].roles.at(6) & plumamd::RoleMarker));
    QCOMPARE(l[3].listDepth, 3);   // lazy continuation of the open paragraph ("three")
    QCOMPARE(l[3].listMarker, -1); // no marker on a continuation line
    QCOMPARE(l[4].listDepth, 1);
}

void TestLines::orderedLists() {
    const auto l = describe(QStringLiteral("1. one\n10) ten"));
    QVERIFY(l[0].orderedList);
    QCOMPARE(l[0].listMarker, 0);
    QCOMPARE(l[0].listMarkerLength, 2);  // "1."
    QVERIFY(l[1].orderedList);           // ")" starts a new list
    QCOMPARE(l[1].listMarkerLength, 3);  // "10)"
}

void TestLines::taskInsideAList() {
    const auto l = describe(QStringLiteral("- a\n  - [x] done"));
    QVERIFY(l[1].task);
    QVERIFY(l[1].taskChecked);
    QCOMPARE(l[1].taskBoxStart, 4);
    QCOMPARE(l[1].listDepth, 2);
    QVERIFY(hidden(l[1], 0, 8));  // "  - [x] "
}

void TestLines::listInsideAQuote() {
    const auto l = describe(QStringLiteral("> - item\n> - other"));
    QCOMPARE(l[0].quoteDepth, 1);
    QCOMPARE(l[0].listDepth, 1);
    QCOMPARE(l[0].listMarker, 2);
    QCOMPARE(l[0].prefixEnd, 4);
    QVERIFY(hidden(l[0], 0, 4));
}

void TestLines::codeBlockSyntax() {
    const auto l = describe(QStringLiteral("```cpp\nint x = 1; // c\n```"));
    QCOMPARE(l[0].kind, LineKind::FenceMarker);
    QVERIFY(l[0].syntax.isEmpty());
    QCOMPARE(l[1].kind, LineKind::Code);
    QCOMPARE(l[1].syntax.size(), l[1].roles.size());
    QCOMPARE(plumacode::Token(l[1].syntax.at(0)), plumacode::Token::Keyword);  // int
    QCOMPARE(plumacode::Token(l[1].syntax.at(8)), plumacode::Token::Number);   // 1
    QCOMPARE(plumacode::Token(l[1].syntax.at(11)), plumacode::Token::Comment); // //
}

void TestLines::unknownLanguageHasNoSyntax() {
    const auto l = describe(QStringLiteral("```nosuchlanguage\nx\n```\n\n    indented"));
    QVERIFY(l[1].syntax.isEmpty());
    QCOMPARE(l[4].kind, LineKind::Code);
    QVERIFY(l[4].syntax.isEmpty());
}

void TestLines::tableCellsAndAlignment() {
    const auto l = describe(QStringLiteral("| a | b | c |\n|:--|:-:|--:|\n| **x** | y |"));
    QCOMPARE(l[0].kind, LineKind::TableRow);
    QVERIFY(l[0].tableHeader);
    QCOMPARE(l[0].cells.size(), 3);
    QCOMPARE(l[0].cells[0].align, Align::Left);
    QCOMPARE(l[0].cells[1].align, Align::Center);
    QCOMPARE(l[0].cells[2].align, Align::Right);
    QCOMPARE(l[1].kind, LineKind::TableSeparator);
    QCOMPARE(l[2].cells.size(), 2);  // missing cells are not invented
    QCOMPARE(l[2].cells[0].begin, 2);
    QCOMPARE(l[2].cells[0].end, 7);
    QVERIFY(l[2].roles.at(4) & plumamd::RoleBold);
}

void TestLines::frontMatter() {
    const auto l = describe(QStringLiteral("---\ntitle: x\n---\n# H"));
    for (int i = 0; i < 3; ++i) QCOMPARE(l[size_t(i)].kind, LineKind::FrontMatter);
    QVERIFY(l[0].blockStart);
    QVERIFY(l[2].blockEnd);
    QVERIFY(hidden(l[0], 0, 3));
    QCOMPARE(plumacode::Token(l[1].syntax.at(0)), plumacode::Token::Keyword);  // the key
    QCOMPARE(l[3].kind, LineKind::Heading);
}

void TestLines::unclosedFrontMatterIsMarkdown() {
    const auto l = describe(QStringLiteral("---\ntitle: x"));
    QCOMPARE(l[0].kind, LineKind::Rule);
    QCOMPARE(l[1].kind, LineKind::Paragraph);
}

void TestLines::frontMatterOnlyWhenEnabled() {
    const auto l = describe(QStringLiteral("---\ntitle: x\n---"), false);
    QCOMPARE(l[0].kind, LineKind::Rule);
    QCOMPARE(l[1].kind, LineKind::Heading);  // "title: x" + "---" is a setext heading in CommonMark
}

QTEST_APPLESS_MAIN(TestLines)
#include "tst_lines.moc"

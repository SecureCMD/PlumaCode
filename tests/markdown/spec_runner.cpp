// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Runs the examples of a CommonMark-style spec file (CommonMark spec.txt or the GFM spec)
// through plumamd::parse + plumamd::toHtml and compares the output with the expected HTML.
//
//   plumamd-spec spec.txt [--gfm] [--extensions table,tasklist,...] [--min-pass 95]
//                [--example N] [--verbose]

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QMap>

#include <algorithm>
#include <cstdio>

#include "markdown/MdHtml.h"
#include "markdown/MdLines.h"
#include "markdown/MdParser.h"

namespace {

struct Example {
    int number = 0;
    QString section;
    QString extension;  // "" for core examples
    QString markdown;
    QString html;
};

QList<Example> readSpec(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    const QStringList lines = QString::fromUtf8(file.readAll()).split(u'\n');
    const QString fence(32, u'`');
    QList<Example> examples;
    QString section;
    int state = 0;  // 0 = prose, 1 = markdown, 2 = html
    Example current;
    for (const QString& line : lines) {
        if (state == 0) {
            if (line.startsWith(fence + QStringLiteral(" example"))) {
                current = Example{};
                current.number = int(examples.size()) + 1;
                current.section = section;
                current.extension = line.mid(fence.size() + 8).trimmed();
                if (current.extension == u"disabled") current.extension = QStringLiteral("tasklist");
                state = 1;
            } else if (line.startsWith(u'#')) {
                section = line.section(u' ', 1).trimmed();
            }
        } else if (state == 1) {
            if (line == u".")
                state = 2;
            else
                current.markdown += line + u'\n';
        } else {
            if (line == fence) {
                current.markdown.replace(u'→', u'\t');
                current.html.replace(u'→', u'\t');
                examples.append(current);
                state = 0;
            } else {
                current.html += line + u'\n';
            }
        }
    }
    return examples;
}

// Checks the source positions of every node reachable from the root. Returns a description of
// the first problem, or an empty string.
QString checkPositions(const plumamd::Tree& tree) {
    using plumamd::Node;
    using plumamd::NodeType;
    const int size = int(tree.source.size());
    QString problem;
    auto check = [&](bool ok, int index, const char* what) {
        if (ok || !problem.isEmpty()) return;
        const Node& n = tree[index];
        problem = QStringLiteral("node %1 (type %2) [%3,%4): %5")
                      .arg(index)
                      .arg(int(n.type))
                      .arg(n.begin)
                      .arg(n.end)
                      .arg(QLatin1StringView(what));
    };
    plumamd::Walker walker(tree, tree.root());
    int index;
    bool entering;
    while (walker.next(index, entering)) {
        if (!entering) continue;
        const Node& n = tree[index];
        check(0 <= n.begin && n.begin <= n.end && n.end <= size, index, "range outside the source");
        if (n.parent >= 0) {
            const Node& p = tree[n.parent];
            check(p.begin <= n.begin && n.end <= p.end, index, "not inside its parent");
        }
        if (n.prev >= 0) check(tree[n.prev].end <= n.begin, index, "overlaps its previous sibling");
        if (n.type == NodeType::Text && n.end - n.begin == n.literal.size())
            check(QStringView(tree.source).sliced(n.begin, n.end - n.begin) == n.literal, index,
                  "text does not match the source");
        if (n.type == NodeType::Code)
            check(n.begin <= n.contentBegin && n.contentBegin <= n.contentEnd && n.contentEnd <= n.end, index,
                  "code content outside the span");
        if (n.type == NodeType::Paragraph || n.type == NodeType::Heading || n.type == NodeType::TableCell)
            check(n.begin <= n.contentBegin && n.contentBegin <= n.contentEnd && n.contentEnd <= n.end, index,
                  "content range outside the block");
        if (plumamd::isBlock(n.type) && n.type != NodeType::Document)
            check(n.firstLine <= n.lastLine, index, "line range reversed");
    }
    return problem;
}

// Parses `input` the way the editor does (chunks of at least `minLines` lines, inline content
// leaf by leaf with the references of the whole document) and renders it to HTML. Must be
// identical to toHtml(parse(input)).
QString chunkedHtml(const QString& input, bool gfm, int minLines) {
    QStringList lines;
    for (qsizetype i = 0, n = input.size(); i < n;) {
        qsizetype e = i;
        while (e < n && input[e] != u'\n' && input[e] != u'\r') ++e;
        lines.append(input.mid(i, e - i));
        i = (e + 1 < n && input[e] == u'\r' && input[e + 1] == u'\n') ? e + 2 : e + 1;
    }
    const plumamd::LineProvider provider = [&lines](int i) { return lines.at(i); };
    std::vector<plumamd::Chunk> chunks;
    plumamd::References refs;
    for (int line = 0; line < lines.size();) {
        const plumamd::CutPredicate cut = [line, minLines](int next) { return next - line >= minLines; };
        chunks.push_back(plumamd::parseChunk(provider, line, int(lines.size()), cut, {gfm}));
        plumamd::addDefinitions(refs, chunks.back().definitions);
        line += chunks.back().lineCount();
    }
    QString html;
    for (const plumamd::Chunk& chunk : chunks) {
        plumamd::Tree tree = chunk.tree;
        plumamd::Walker walker(chunk.tree, 0);
        int node;
        bool entering;
        while (walker.next(node, entering)) {
            const plumamd::NodeType t = chunk.tree[node].type;
            if (entering && (t == plumamd::NodeType::Paragraph || t == plumamd::NodeType::Heading ||
                             t == plumamd::NodeType::TableCell))
                plumamd::parseLeafInlines(chunk, node, refs, {gfm}, tree, node);
        }
        html += plumamd::toHtml(tree, {gfm});
    }
    return html;
}

// Per-line descriptions (what the editor draws) with chunks of at least `minLines` lines. Must
// not depend on how the document was cut into chunks.
std::vector<plumamd::LineInfo> describeAll(const QString& input, bool gfm, int minLines) {
    const QStringList lines = input.split(u'\n');
    const plumamd::LineProvider provider = [&lines](int i) { return lines.at(i); };
    std::vector<plumamd::Chunk> chunks;
    plumamd::References refs;
    const plumamd::ParseOptions options{gfm, true};  // the editor also parses front matter
    for (int line = 0; line < lines.size();) {
        const plumamd::CutPredicate cut = [line, minLines](int next) { return next - line >= minLines; };
        chunks.push_back(plumamd::parseChunk(provider, line, int(lines.size()), cut, options));
        plumamd::addDefinitions(refs, chunks.back().definitions);
        line += chunks.back().lineCount();
    }
    std::vector<plumamd::LineInfo> infos;
    for (const plumamd::Chunk& chunk : chunks) {
        const size_t base = infos.size();
        infos.resize(base + size_t(chunk.lineCount()));
        for (int l = 0; l < chunk.lineCount(); ++l)
            plumamd::describeLines(chunk, l, refs, options,
                                   [&](int local, plumamd::LineInfo&& info) { infos[base + size_t(local)] = std::move(info); });
    }
    return infos;
}

// Inputs that make naive Markdown parsers quadratic or overflow the stack (most of them from
// cmark's test/pathological_tests.py). Each one must parse in well under a second.
int runPathological() {
    struct Case {
        QString name;
        QString input;
    };
    auto rep = [](const char* s, int n) { return QString::fromLatin1(s).repeated(n); };
    QList<Case> cases = {
        {"nested strong emph", rep("*a **a ", 65000) + u'b' + rep(" a** a*", 65000)},
        {"many emph closers with no openers", rep("a_ ", 65000)},
        {"many emph openers with no closers", rep("_a ", 65000)},
        {"many link closers with no openers", rep("a]", 65000)},
        {"many link openers with no closers", rep("[a", 65000)},
        {"mismatched openers and closers", rep("*a_ ", 50000)},
        {"openers and closers multiple of 3", QStringLiteral("a**b") + rep("c* ", 50000)},
        {"link openers and emph closers", rep("[ a_", 50000)},
        {"pattern [ (]( repeated", rep("[ (](", 80000)},
        {"nested brackets", rep("[", 50000) + u'a' + rep("]", 50000)},
        {"nested block quotes", rep("> ", 50000) + u'a'},
        {"unclosed links A", rep("[a](<b", 30000)},
        {"unclosed links B", rep("[a](b", 30000)},
        {"unclosed <!--", QStringLiteral("</") + rep("<!--", 300000)},
        {"unclosed <?", rep("<?", 300000)},
        {"unclosed <![CDATA[", rep("<![CDATA[", 100000)},
        {"many tildes", rep("~a ", 65000) + rep("~~a ", 65000)},
        {"many www autolinks", rep("www.a.bc ", 50000)},
        {"many email autolinks", rep("a@b.cd ", 50000)},
        {"wide table", u'|' + rep("a|", 10000) + QStringLiteral("\n|") + rep("-|", 10000) + u'\n' + rep("a\n", 10000)},
    };
    QString lists;
    for (int i = 0; i < 1000; ++i) lists += QString(2 * i, u' ') + QStringLiteral("* a\n");
    cases.append({QStringLiteral("deeply nested lists"), lists});
    QString ticks;
    for (int i = 1; i < 5000; ++i) ticks += u'e' + QString(i, u'`');
    cases.append({QStringLiteral("backticks"), ticks});
    QString refs;
    for (int i = 0; i < 50000; ++i) refs += QStringLiteral("[%1]: /u%1\n").arg(i);
    for (int i = 0; i < 50000; ++i) refs += QStringLiteral("[%1] ").arg(i);
    cases.append({QStringLiteral("many references"), refs});

    bool ok = true;
    for (const Case& c : cases) {
        QElapsedTimer t;
        t.start();
        const plumamd::Tree tree = plumamd::parse(c.input);
        const double ms = t.nsecsElapsed() / 1e6;
        const bool pass = ms < 1000;
        ok = ok && pass;
        std::printf("%s  %-36s %8.1f ms  %8zu nodes  (%lld chars)\n", pass ? "PASS" : "FAIL", qPrintable(c.name), ms,
                    tree.nodes.size(), qlonglong(c.input.size()));
    }
    std::printf("%s\n", ok ? "PATHOLOGICAL PASSED" : "PATHOLOGICAL FAILED");
    return ok ? 0 : 1;
}

// Random Markdown-like inputs: the parser must not crash and positions must stay consistent.
int runFuzz(int iterations) {
    static const char* const kPieces[] = {
        "*", "**", "_", "__", "~", "~~", "`", "```", "~~~", "[", "]", "(", ")", "![", "<", ">", "&amp;", "&#",
        "\\", "\n", "\n\n", "\t", "  ", "    ", "#", "## ", "- ", "+ ", "1. ", "2) ", "> ", "| ", "|", "---",
        "===", ":-:", "[ ] ", "[x] ", "http://a.b", "www.x.y", "a@b.cd", "<!--", "-->", "<div>", "</div>",
        "<a href=\"x\">", "[foo]: /url \"t\"\n", "[foo]", "\"", "'", "a", "b", "word ", "é", "\u00a0", "\r\n",
        "\xf0\x9f\x98\x80"};
    constexpr int kCount = int(sizeof(kPieces) / sizeof(kPieces[0]));
    quint64 state = 20261105;
    auto next = [&state] {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return state;
    };
    for (int i = 0; i < iterations; ++i) {
        QString input;
        const int pieces = int(next() % 60);
        for (int k = 0; k < pieces; ++k) input += QString::fromUtf8(kPieces[next() % kCount]);
        if (next() % 8 == 0 && !input.isEmpty()) input[int(next() % input.size())] = QChar(0xD800);  // lone surrogate
        for (bool gfm : {false, true}) {
            const plumamd::Tree tree = plumamd::parse(input, {gfm});
            QString problem = checkPositions(tree);
            const QString html = plumamd::toHtml(tree, {gfm});
            for (int minLines : {1, 3}) {
                if (problem.isEmpty() && chunkedHtml(input, gfm, minLines) != html)
                    problem = QStringLiteral("chunked parse (min %1 lines) differs from the full parse").arg(minLines);
            }
            if (problem.isEmpty() && describeAll(input, gfm, 1) != describeAll(input, gfm, 1000))
                problem = QStringLiteral("line descriptions depend on the chunking");
            if (!problem.isEmpty()) {
                QString escaped = input;
                escaped.replace(u'\n', QStringLiteral("\\n")).replace(u'\t', QStringLiteral("\\t"));
                std::printf("FUZZ FAILED at iteration %d (gfm=%d): %s\ninput: \"%s\"\n", i, int(gfm),
                            qPrintable(problem), qPrintable(escaped));
                return 1;
            }
        }
    }
    std::printf("%d random inputs parsed, positions consistent\nFUZZ PASSED\n", iterations);
    return 0;
}

// Parses ~1 MB of Markdown (the spec text repeated) and reports the time.
int runBench(const QString& specPath) {
    QFile file(specPath);
    if (!file.open(QIODevice::ReadOnly)) return 1;
    const QString spec = QString::fromUtf8(file.readAll());
    QString big;
    while (big.size() < 1'000'000) big += spec;
    double best = 1e9;
    size_t nodes = 0;
    for (int i = 0; i < 5; ++i) {
        QElapsedTimer t;
        t.start();
        const plumamd::Tree tree = plumamd::parse(big);
        best = std::min(best, t.nsecsElapsed() / 1e6);
        nodes = tree.nodes.size();
    }
    std::printf("parse %lld chars: %.1f ms (best of 5), %zu nodes, %zu bytes per node\n", qlonglong(big.size()), best,
                nodes, sizeof(plumamd::Node));

    // Block structure only, in editor chunks (what opening a file costs).
    const QStringList lines = big.split(u'\n');
    const plumamd::LineProvider provider = [&lines](int i) { return lines.at(i); };
    best = 1e9;
    const int rounds = qEnvironmentVariableIntValue("PLUMAMD_BENCH_ROUNDS") > 0 ? qEnvironmentVariableIntValue("PLUMAMD_BENCH_ROUNDS") : 5;
    for (int r = 0; r < rounds; ++r) {
        QElapsedTimer t;
        t.start();
        size_t chunks = 0;
        for (int line = 0; line < lines.size(); ++chunks) {
            const plumamd::CutPredicate cut = [line](int next) { return next - line >= 64; };
            line += plumamd::parseChunk(provider, line, int(lines.size()), cut).lineCount();
        }
        best = std::min(best, t.nsecsElapsed() / 1e6);
        if (r == 0) std::printf("chunks: %zu\n", chunks);
    }
    std::printf("block parse in chunks: %.1f ms (best of %d)\n", best, rounds);
    return 0;
}

}  // namespace

int main(int argc, char* argv[]) {
    QCoreApplication app(argc, argv);
    QCommandLineParser cli;
    cli.addHelpOption();
    cli.addPositionalArgument(QStringLiteral("spec"), QStringLiteral("Spec file (spec.txt)."));
    cli.addOption({QStringLiteral("gfm"), QStringLiteral("Enable the GFM extensions.")});
    cli.addOption({QStringLiteral("extensions"),
                   QStringLiteral("Only run examples of these extensions (comma separated)."), QStringLiteral("list")});
    cli.addOption({QStringLiteral("min-pass"), QStringLiteral("Minimum pass rate in percent."), QStringLiteral("pct")});
    cli.addOption({QStringLiteral("example"), QStringLiteral("Run a single example."), QStringLiteral("n")});
    cli.addOption({QStringLiteral("verbose"), QStringLiteral("Print every failure.")});
    cli.addOption({QStringLiteral("pathological"), QStringLiteral("Run the pathological input checks.")});
    cli.addOption({QStringLiteral("bench"), QStringLiteral("Time parsing ~1 MB built from the spec file.")});
    cli.addOption({QStringLiteral("fuzz"), QStringLiteral("Parse N random inputs."), QStringLiteral("n")});
    cli.process(app);
    if (cli.isSet(QStringLiteral("pathological"))) return runPathological();
    if (cli.isSet(QStringLiteral("fuzz"))) return runFuzz(cli.value(QStringLiteral("fuzz")).toInt());
    if (cli.positionalArguments().isEmpty()) cli.showHelp(1);
    if (cli.isSet(QStringLiteral("bench"))) return runBench(cli.positionalArguments().first());

    const QList<Example> all = readSpec(cli.positionalArguments().first());
    if (all.isEmpty()) {
        std::fprintf(stderr, "No examples found in %s\n", qPrintable(cli.positionalArguments().first()));
        return 1;
    }
    const QStringList extensions = cli.value(QStringLiteral("extensions")).split(u',', Qt::SkipEmptyParts);
    const int only = cli.value(QStringLiteral("example")).toInt();
    const bool gfm = cli.isSet(QStringLiteral("gfm"));
    const bool verbose = cli.isSet(QStringLiteral("verbose")) || only > 0;

    int passed = 0;
    int total = 0;
    int positionFailures = 0;
    QMap<QString, QPair<int, int>> bySection;  // section -> (passed, total)
    QElapsedTimer timer;
    timer.start();
    for (const Example& ex : all) {
        if (only > 0 && ex.number != only) continue;
        if (!extensions.isEmpty() && !extensions.contains(ex.extension)) continue;
        const plumamd::Tree tree = plumamd::parse(ex.markdown, {gfm});
        const QString html = plumamd::toHtml(tree, {gfm});
        const QString positions = checkPositions(tree);
        if (!positions.isEmpty()) {
            ++positionFailures;
            if (verbose || positionFailures <= 10)
                std::printf("POSITIONS example %d (%s): %s\n", ex.number, qPrintable(ex.section), qPrintable(positions));
        }
        if (chunkedHtml(ex.markdown, gfm, 1) != html) {
            ++positionFailures;
            std::printf("CHUNKS example %d (%s): chunked parse differs from the full parse\n", ex.number,
                        qPrintable(ex.section));
        }
        const bool ok = html == ex.html;
        ++total;
        auto& s = bySection[ex.section];
        ++s.second;
        if (ok) {
            ++passed;
            ++s.first;
        } else if (verbose) {
            std::printf("FAIL example %d (%s)\n--- markdown\n%s--- expected\n%s--- actual\n%s\n", ex.number,
                        qPrintable(ex.section), qPrintable(ex.markdown), qPrintable(ex.html), qPrintable(html));
        }
    }
    const double ms = timer.nsecsElapsed() / 1e6;

    for (auto it = bySection.cbegin(); it != bySection.cend(); ++it) {
        if (it.value().first != it.value().second)
            std::printf("  %-40s %3d / %3d\n", qPrintable(it.key()), it.value().first, it.value().second);
    }
    const double rate = total > 0 ? 100.0 * passed / total : 0;
    std::printf("passed %d / %d (%.1f %%) in %.1f ms\n", passed, total, rate, ms);
    const double minPass = cli.isSet(QStringLiteral("min-pass")) ? cli.value(QStringLiteral("min-pass")).toDouble() : 100;
    if (positionFailures > 0) std::printf("%d examples with wrong positions or chunking\n", positionFailures);
    if (rate + 1e-9 < minPass || positionFailures > 0) {
        std::printf("SPEC FAILED (minimum %.1f %%)\n", minPass);
        return 1;
    }
    std::printf("SPEC PASSED\n");
    return 0;
}

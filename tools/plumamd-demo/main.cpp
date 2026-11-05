// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD
//
// plumamd-demo: standalone app to develop and test the native Markdown live-preview engine.
//
//   plumamd-demo [file.md]                 interactive; Ctrl/Cmd+E toggles source mode
//   plumamd-demo --selftest                behaviour checks, prints PASS/FAIL, exit code 0/1
//   plumamd-demo --bench                   performance checks against the MD-NF targets
//   plumamd-demo --screenshot out.png [--source] [--cursor-line N] [file.md]

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QInputMethodEvent>
#include <QLinearGradient>
#include <QPainter>
#include <QPixmap>
#include <QRandomGenerator>
#include <QScrollBar>
#include <QShortcut>
#include <QStandardPaths>
#include <QTextBlock>
#include <QTimer>

#include <cstdio>

#include <algorithm>
#include <vector>

#include "markdown/MarkdownView.h"
#include "markdown/MdLayout.h"

using plumamd::MarkdownView;

namespace {

const char* const kSample = R"md(# PlumaCode live preview

Edit **directly** on the rendered document. Markers like `**`, `#` and *italics* only
show up on the line where the cursor is. Press **Ctrl/Cmd+E** to switch to source.

## Formatting

Plain text with **bold**, *italic*, ~~strikethrough~~, `inline code` and a
[link to the repository](https://github.com/SecureCMD/PlumaCode).

> Quotes get a bar on the left and a softer colour.

- First bullet
- Second bullet with **bold**

## Tasks

- [ ] Click the box to toggle it
- [x] Already done
- [ ] Undo restores it (Ctrl/Cmd+Z)

## Table

| Feature | Status | Notes |
|---|---|---|
| Headings | Done | Variable line heights |
| Hidden markers | Done | Outside the active line |
| Tables | Prototype | Click to edit as source |

## Image

![Sample image](images/sample.png)

---

## Code

```cpp
int main() {
    return 0;
}
```

Accents and IME: ñ, á, ü, 日本語, emoji 🎉.
)md";

QString writeSample() {
    const QString dir = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
                            .filePath(QStringLiteral("plumamd-demo"));
    QDir().mkpath(dir + QStringLiteral("/images"));

    QImage img(640, 220, QImage::Format_ARGB32_Premultiplied);
    QPainter p(&img);
    QLinearGradient g(0, 0, 640, 220);
    g.setColorAt(0, QColor(0x3B, 0x82, 0xF6));
    g.setColorAt(1, QColor(0x8B, 0x5C, 0xF6));
    p.fillRect(img.rect(), g);
    p.setPen(Qt::white);
    QFont f = p.font();
    f.setPointSize(36);
    f.setBold(true);
    p.setFont(f);
    p.drawText(img.rect(), Qt::AlignCenter, QStringLiteral("PlumaCode"));
    p.end();
    img.save(dir + QStringLiteral("/images/sample.png"));

    const QString path = dir + QStringLiteral("/sample.md");
    QFile file(path);
    if (file.open(QIODevice::WriteOnly)) file.write(kSample);
    return path;
}

// ---------------------------------------------------------------------------------------------
// Self-test

int failures = 0;

void check(bool ok, const QString& what) {
    std::printf("%s  %s\n", ok ? "PASS" : "FAIL", qPrintable(what));
    if (!ok) ++failures;
}

void paintNowForTest(MarkdownView& view) {
    QPixmap target(view.viewport()->size());
    view.viewport()->render(&target);
}

void placeCursor(MarkdownView& view, int position) {
    QTextCursor c = view.textCursor();
    c.setPosition(position);
    view.setTextCursor(c);
    QApplication::processEvents();
}

int runSelfTest(MarkdownView& view) {
    QTextDocument* doc = view.document();
    const QString original = doc->toPlainText();

    // 0. After opening, the cache matches the document and the first line is a heading.
    {
        QString why;
        const bool consistent = view.mdLayout()->verifyConsistency(&why) == 0;
        if (!consistent) std::printf("      %s\n", qPrintable(why));
        check(consistent && view.mdLayout()->lineInfo(0)->kind == plumamd::LineKind::Heading,
              QStringLiteral("after open: layout cache is consistent and line 0 is a heading"));
    }

    // 1. Fidelity: moving the cursor and switching modes never changes the text.
    for (QTextBlock b = doc->begin(); b.isValid(); b = b.next()) placeCursor(view, b.position());
    view.setSourceMode(true);
    view.setSourceMode(false);
    check(doc->toPlainText() == original, QStringLiteral("fidelity: cursor moves and mode switches keep the text byte-identical"));

    // 2. Hit-test round trip: the cursor rectangle maps back to the same position's block.
    int mismatches = 0;
    int tested = 0;
    for (QTextBlock b = doc->begin(); b.isValid(); b = b.next()) {
        const int pos = b.position() + std::min(2, b.length() - 1);
        placeCursor(view, pos);
        view.ensureCursorVisible();
        QApplication::processEvents();
        const QRect r = view.cursorRect();
        const QPointF docPoint = QPointF(r.center()) + QPointF(view.horizontalScrollBar()->value(),
                                                               view.verticalScrollBar()->value());
        const int hit = view.mdLayout()->hitTest(docPoint, Qt::FuzzyHit);
        ++tested;
        if (doc->findBlock(hit).blockNumber() != b.blockNumber()) {
            ++mismatches;
            std::printf("      block %d: cursor rect %d,%d hit block %d\n", b.blockNumber(), r.x(),
                        r.y(), doc->findBlock(hit).blockNumber());
        }
    }
    check(mismatches == 0, QStringLiteral("hit-test round trip on %1 blocks (%2 mismatches)").arg(tested).arg(mismatches));

    // 3. Down-arrow navigation visits every block in order (tables included) without sticking.
    placeCursor(view, 0);
    int last = 0;
    bool monotonic = true;
    for (int step = 0; step < doc->blockCount() * 3; ++step) {
        view.moveCursor(QTextCursor::Down);
        QApplication::processEvents();
        const int n = view.textCursor().blockNumber();
        if (n < last) monotonic = false;
        last = n;
    }
    check(monotonic && last == doc->blockCount() - 1,
          QStringLiteral("Down arrow reaches the last block monotonically (reached %1 of %2)").arg(last).arg(doc->blockCount() - 1));

    // 4. Checkbox toggle edits exactly one character and is undoable.
    int taskBlock = -1;
    for (QTextBlock b = doc->begin(); b.isValid(); b = b.next()) {
        if (b.text().startsWith(QLatin1String("- [ ]"))) { taskBlock = b.blockNumber(); break; }
    }
    placeCursor(view, 0);
    const QString before = doc->toPlainText();
    view.toggleTask(taskBlock);
    const QString after = doc->toPlainText();
    int diff = 0;
    for (qsizetype i = 0; i < std::min(before.size(), after.size()); ++i) diff += before.at(i) != after.at(i);
    check(taskBlock >= 0 && before.size() == after.size() && diff == 1,
          QStringLiteral("checkbox toggle changes exactly one character"));
    doc->undo();
    check(doc->toPlainText() == before, QStringLiteral("undo restores the checkbox"));

    // 5. IME: a composed accent (preedit "´" then commit "á") lands in the text.
    placeCursor(view, doc->lastBlock().position());
    {
        QInputMethodEvent preedit(QStringLiteral("´"), {});
        QApplication::sendEvent(&view, &preedit);
        QInputMethodEvent commit;
        commit.setCommitString(QStringLiteral("á"));
        QApplication::sendEvent(&view, &commit);
    }
    check(doc->lastBlock().text().startsWith(QStringLiteral("á")), QStringLiteral("IME composition commits 'á'"));
    doc->undo();

    // 6. Typing in the middle relays out and stays consistent.
    placeCursor(view, doc->findBlockByNumber(2).position());
    view.insertPlainText(QStringLiteral("Typed **live** text\n"));
    check(doc->toPlainText().contains(QStringLiteral("Typed **live** text")), QStringLiteral("typing inserts raw Markdown"));
    doc->undo();
    check(doc->toPlainText() == original, QStringLiteral("undo after typing restores the original text"));

    // 7. Structural edits keep the layout in sync with the document.
    placeCursor(view, doc->findBlockByNumber(5).position());
    view.insertPlainText(QStringLiteral("```\ninside a new fence\n"));
    const plumamd::LineInfo* fenced = view.mdLayout()->lineInfo(6);
    check(fenced != nullptr && fenced->kind == plumamd::LineKind::Code,
          QStringLiteral("typing ``` re-classifies the following lines as code"));
    doc->undo();
    const plumamd::LineInfo* restored = view.mdLayout()->lineInfo(5);
    check(restored != nullptr && restored->kind == plumamd::LineKind::Heading && doc->toPlainText() == original,
          QStringLiteral("undo restores the classification and the text"));

    // 8. Enter at the start of a laid-out heading moves its text to another QTextBlock.
    {
        QTextBlock heading = doc->findBlockByNumber(5);  // "## Formatting"
        placeCursor(view, doc->lastBlock().position());
        paintNowForTest(view);
        QTextCursor c(heading);
        c.insertText(QStringLiteral("\n"));
        paintNowForTest(view);
        QString why;
        check(view.mdLayout()->verifyConsistency(&why) == 0, QStringLiteral("Enter at the start of a laid-out heading keeps the layout consistent %1").arg(why));
        doc->undo();
    }

    // 9. Random edits (fixed seed): the layout cache stays consistent after every operation.
    // Returns the number of the first inconsistent operation, or -1.
    auto randomEdits = [&view, doc](quint32 seed, int operations, const QStringList& snippets) {
        QRandomGenerator rng(seed);
        for (int op = 0; op < operations; ++op) {
            QTextCursor c(doc);
            const int len = doc->characterCount() - 1;
            c.setPosition(static_cast<int>(rng.bounded(len + 1)));
            const int kind = static_cast<int>(rng.bounded(5));
            const int pos = c.position();
            if (kind == 1 && rng.bounded(2) == 0) c.movePosition(QTextCursor::StartOfBlock);  // Enter at line start
            switch (kind) {
            case 0:
            case 1: c.insertText(snippets.at(static_cast<int>(rng.bounded(snippets.size())))); break;
            case 2: c.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor, static_cast<int>(rng.bounded(1, 20))); c.removeSelectedText(); break;
            case 3: doc->undo(); break;
            case 4: doc->redo(); break;
            }
            view.setTextCursor(c);  // also moves the active range
            if (op % 7 == 0) paintNowForTest(view);
            QApplication::processEvents();
            QString why;
            if (view.mdLayout()->verifyConsistency(&why) != 0) {
                std::printf("      op %d (kind %d at %d): %s\n", op, kind, pos, qPrintable(why));
                return op;
            }
        }
        return -1;
    };
    {
        const QStringList snippets{QStringLiteral("x"), QStringLiteral("\n"), QStringLiteral("```"),
                                   QStringLiteral("# "), QStringLiteral("| a | b |"), QStringLiteral("|---|---|"),
                                   QStringLiteral("- [ ] "), QStringLiteral("**b**"), QStringLiteral("\n\n")};
        const int failure = randomEdits(20261104, 300, snippets);
        check(failure < 0, failure < 0 ? QStringLiteral("300 random edits keep the layout cache consistent")
                                       : QStringLiteral("layout cache inconsistent after random edit #%1").arg(failure));
    }
    // A document of several parse chunks, with edits that change the block structure far away
    // (fences, quotes, lists, link reference definitions).
    {
        const QString base = doc->toPlainText();
        QString big;
        for (int i = 0; i < 10; ++i) big += base + QStringLiteral("\n[ref%1]: https://example.com/%1\n\n").arg(i);
        view.setPlainText(big);
        QApplication::processEvents();
        const QStringList snippets{
            QStringLiteral("x"),         QStringLiteral("\n"),           QStringLiteral("```"),
            QStringLiteral("~~~\n"),     QStringLiteral("> "),            QStringLiteral("- "),
            QStringLiteral("1. "),       QStringLiteral("    "),          QStringLiteral("\n\n"),
            QStringLiteral("[ref3]"),    QStringLiteral("[ref3]: /new\n"), QStringLiteral("<div>\n"),
            QStringLiteral("\n---\n"),   QStringLiteral("===\n"),        QStringLiteral("| a | b |\n|---|---|\n"),
            QStringLiteral("*em* "),     QStringLiteral("`")};
        const int failure = randomEdits(20261105, 600, snippets);
        check(failure < 0, failure < 0 ? QStringLiteral("600 structural edits on a multi-chunk document stay consistent")
                                       : QStringLiteral("multi-chunk layout inconsistent after edit #%1").arg(failure));
        view.setPlainText(original);
    }

    std::printf("%s (%d failures)\n", failures == 0 ? "ALL PASSED" : "FAILED", failures);
    return failures == 0 ? 0 : 1;
}

// ---------------------------------------------------------------------------------------------
// Benchmark (MD-NF-2, MD-NF-3, MD-NF-4)

struct Samples {
    std::vector<double> ms;
    void add(double v) { ms.push_back(v); }
    double percentile(double p) {
        std::sort(ms.begin(), ms.end());
        return ms.empty() ? 0 : ms[static_cast<size_t>(p * (ms.size() - 1))];
    }
};

double elapsedMs(const QElapsedTimer& t) {
    return t.nsecsElapsed() / 1e6;
}

// Paints the viewport into an offscreen pixmap. Unlike repaint(), this always runs the full
// paint path, even when the window is occluded and the platform skips exposing it.
void paintNow(MarkdownView& view) {
    static QPixmap target;
    if (target.size() != view.viewport()->size()) target = QPixmap(view.viewport()->size());
    view.viewport()->render(&target);
}

int runBench(MarkdownView& view) {
    QTextDocument* doc = view.document();
    const QString sample = doc->toPlainText();
    QString big;
    while (big.size() < 1'000'000) big += sample + QLatin1Char('\n');

    bool ok = true;
    // Slow CI machines (e.g. GitHub's Windows VMs) can scale the targets with
    // PLUMAMD_BENCH_FACTOR; the reported targets are the requirements, unscaled.
    const double factor = std::max(1.0, qEnvironmentVariable("PLUMAMD_BENCH_FACTOR", QStringLiteral("1")).toDouble());
    if (factor > 1) std::printf("INFO  targets scaled by PLUMAMD_BENCH_FACTOR=%.2f\n", factor);
    auto report = [&ok, factor](const char* name, double value, double target) {
        const bool pass = value < target * factor;
        ok = ok && pass;
        std::printf("%s  %-44s %8.2f ms   (target < %.0f ms)\n", pass ? "PASS" : "FAIL", name, value, target);
    };

    // Open: build the document and paint the first screen.
    QElapsedTimer t;
    t.start();
    view.setPlainText(big);
    const double buildMs = elapsedMs(t);
    const double layoutChangeMs = view.mdLayout()->stats().lastChangeMicros / 1000.0;
    paintNow(view);
    const double openMs = elapsedMs(t);
    std::printf("INFO  open breakdown: setPlainText %.1f ms (of which MdLayout %.1f ms), first paint %.1f ms\n",
                buildMs, layoutChangeMs, openMs - buildMs);
    std::printf("INFO  document: %lld KB, %d blocks\n",
                static_cast<long long>(big.toUtf8().size() / 1024), doc->blockCount());

    // Find a plain paragraph near the middle of the document and put the cursor there.
    QTextBlock target = doc->findBlockByNumber(doc->blockCount() / 2);
    while (target.isValid() && !target.text().startsWith(QLatin1String("Plain text with"))) target = target.next();
    QTextCursor cursor(target);
    cursor.movePosition(QTextCursor::EndOfBlock);
    view.setTextCursor(cursor);
    view.ensureCursorVisible();
    QApplication::processEvents();
    paintNow(view);

    Samples keys;
    for (int i = 0; i < 100; ++i) {
        t.restart();
        view.insertPlainText(QStringLiteral("x"));
        paintNow(view);
        keys.add(elapsedMs(t));
        if (keys.ms.back() > 16) {
            std::printf("INFO  slow keystroke #%d: %.2f ms (MdLayout::documentChanged %.2f ms)\n", i,
                        keys.ms.back(), view.mdLayout()->stats().lastChangeMicros / 1000.0);
        }
    }
    Samples enters;
    for (int i = 0; i < 30; ++i) {
        t.restart();
        view.insertPlainText(QStringLiteral("\n"));
        paintNow(view);
        enters.add(elapsedMs(t));
    }
    Samples arrows;
    for (int i = 0; i < 60; ++i) {
        t.restart();
        view.moveCursor(i < 30 ? QTextCursor::Up : QTextCursor::Down);
        paintNow(view);
        arrows.add(elapsedMs(t));
    }

    // Worst case: opening a fence re-classifies everything below it.
    QTextCursor fenceCursor = view.textCursor();
    fenceCursor.movePosition(QTextCursor::StartOfBlock);
    view.setTextCursor(fenceCursor);
    t.restart();
    view.insertPlainText(QStringLiteral("```\n"));
    paintNow(view);
    const double fenceMs = elapsedMs(t);
    doc->undo();

    Samples toggles;
    for (int i = 0; i < 4; ++i) {
        t.restart();
        view.setSourceMode(!view.sourceMode());
        paintNow(view);
        toggles.add(elapsedMs(t));
    }

    Samples scrolls;
    for (int i = 1; i <= 10; ++i) {
        t.restart();
        view.verticalScrollBar()->setValue(view.verticalScrollBar()->maximum() * i / 11);
        paintNow(view);
        scrolls.add(elapsedMs(t));
    }

    report("open 1 MB and paint (MD-NF-2)", openMs, 150);
    // Our own share of opening (parsing into chunks, per-line bookkeeping). On slow machines the
    // total is dominated by Qt building the QTextDocument; this keeps plumamd's part in check.
    report("open 1 MB: MdLayout share", layoutChangeMs, 30);
    report("keystroke p95 (MD-NF-4)", keys.percentile(0.95), 16);
    std::printf("INFO  keystroke median %.2f ms, max %.2f ms; slowest:", keys.percentile(0.5), keys.percentile(1.0));
    for (size_t k = keys.ms.size() - std::min<size_t>(5, keys.ms.size()); k < keys.ms.size(); ++k) std::printf(" %.2f", keys.ms[k]);
    std::printf("\n");
    report("Enter (new line) p95", enters.percentile(0.95), 16);
    report("arrow Up/Down p95", arrows.percentile(0.95), 16);
    report("mode switch max (MD-NF-3)", toggles.percentile(1.0), 50);
    report("jump-scroll to unseen region p95", scrolls.percentile(0.95), 50);
    std::printf("INFO  typing ``` above %d blocks: %.2f ms\n", doc->blockCount() - target.blockNumber(), fenceMs);
    std::printf("%s\n", ok ? "BENCH PASSED" : "BENCH FAILED");
    return ok ? 0 : 1;
}

}  // namespace

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addOption({QStringLiteral("selftest"), QStringLiteral("Run automatic checks and exit.")});
    parser.addOption({QStringLiteral("bench"), QStringLiteral("Run performance checks and exit.")});
    parser.addOption({QStringLiteral("screenshot"), QStringLiteral("Save a screenshot and exit."), QStringLiteral("png")});
    parser.addOption({QStringLiteral("source"), QStringLiteral("Start in source mode.")});
    parser.addOption({QStringLiteral("dump-lines"), QStringLiteral("Print the description of every line and exit.")});
    parser.addOption({QStringLiteral("cursor-line"), QStringLiteral("Put the cursor on this line (0-based)."), QStringLiteral("n")});
    parser.addPositionalArgument(QStringLiteral("file"), QStringLiteral("Markdown file to open."));
    parser.process(app);

    const QString path = parser.positionalArguments().value(0, writeSample());

    MarkdownView view;
    view.resize(900, 1000);
    if (!view.openFile(path)) {
        std::fprintf(stderr, "Cannot open %s\n", qPrintable(path));
        return 1;
    }
    auto updateTitle = [&view, path] {
        view.setWindowTitle(QStringLiteral("%1 — %2 — last edit %3 µs")
                                .arg(QFileInfo(path).fileName(),
                                     view.sourceMode() ? QStringLiteral("Source") : QStringLiteral("Live preview"))
                                .arg(view.mdLayout()->stats().lastChangeMicros));
    };
    auto* toggle = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_E), &view);
    QObject::connect(toggle, &QShortcut::activated, &view, [&view, updateTitle] {
        view.setSourceMode(!view.sourceMode());
        updateTitle();
    });
    QObject::connect(view.document(), &QTextDocument::contentsChanged, &view, updateTitle);

    if (parser.isSet(QStringLiteral("source"))) view.setSourceMode(true);
    view.show();
    updateTitle();

    if (parser.isSet(QStringLiteral("dump-lines"))) {
        // kind, then one character per text character: '.' text, 'm' marker, 'b' bold, 'i' italic,
        // 'c' code, 's' strike, 'l' link, 'f' faint (definition); upper case = marker too.
        static const char* const kKinds[] = {"blank", "para", "heading", "fence", "code", "html",
                                             "rule", "row", "sep", "def"};
        QTextDocument* doc = view.document();
        for (QTextBlock b = doc->begin(); b.isValid(); b = b.next()) {
            const plumamd::LineInfo* info = view.mdLayout()->lineInfo(b.blockNumber());
            QString roles;
            for (quint8 r : info->roles) {
                QChar c = u'.';
                if (r & plumamd::RoleBold) c = u'b';
                else if (r & plumamd::RoleItalic) c = u'i';
                else if (r & plumamd::RoleCode) c = u'c';
                else if (r & plumamd::RoleStrike) c = u's';
                else if (r & plumamd::RoleLink) c = u'l';
                else if (r & plumamd::RoleMeta) c = u'f';
                if (r & plumamd::RoleMarker) c = c == u'.' ? u'm' : c.toUpper();
                roles += c;
            }
            std::printf("%3d %-7s q%d l%d%s%s | %s\n   %*s | %s\n", b.blockNumber(), kKinds[int(info->kind)],
                        info->quoteDepth, info->listDepth, info->task ? (info->taskChecked ? " [x]" : " [ ]") : "",
                        info->imagePath.isEmpty() ? "" : " img", qPrintable(b.text()), 14, "", qPrintable(roles));
        }
        return 0;
    }
    if (parser.isSet(QStringLiteral("selftest"))) {
        QTimer::singleShot(0, &view, [&view] { QApplication::exit(runSelfTest(view)); });
    } else if (parser.isSet(QStringLiteral("bench"))) {
        QTimer::singleShot(0, &view, [&view] { QApplication::exit(runBench(view)); });
    } else if (parser.isSet(QStringLiteral("screenshot"))) {
        const QString out = parser.value(QStringLiteral("screenshot"));
        const int line = parser.value(QStringLiteral("cursor-line")).toInt();
        QTimer::singleShot(0, &view, [&view, out, line] {
            if (line > 0) {
                QTextCursor c(view.document()->findBlockByNumber(line));
                view.setTextCursor(c);
            } else {
                // Cursor at the very end so no block of interest is active.
                view.moveCursor(QTextCursor::End);
                QApplication::processEvents();
                view.verticalScrollBar()->setValue(0);
            }
            QApplication::processEvents();
            view.grab().save(out);
            QApplication::quit();
        });
    }
    return QApplication::exec();
}

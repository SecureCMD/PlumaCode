// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// plumamd-demo: standalone app to develop and test the native Markdown live-preview engine.
//
//   plumamd-demo [file.md] [--theme light|dark|theme.jsonc]   interactive; Ctrl/Cmd+E toggles
//                                                             source mode, Ctrl/Cmd+S saves
//   plumamd-demo --bench                   performance checks against the MD-NF targets
//   plumamd-demo --dump-lines [file.md]    prints how every line is classified
//   plumamd-demo --screenshot out.png [--source] [--cursor-line N] [--theme T] [file.md]
// Behaviour tests live in tests/ (tst_layout, tst_editing, tst_fidelity…).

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
    MarkdownView::prepareFontsInBackground();
    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addOption({QStringLiteral("bench"), QStringLiteral("Run performance checks and exit.")});
    parser.addOption({QStringLiteral("screenshot"), QStringLiteral("Save a screenshot and exit."), QStringLiteral("png")});
    parser.addOption({QStringLiteral("source"), QStringLiteral("Start in source mode.")});
    parser.addOption({QStringLiteral("theme"), QStringLiteral("Theme: light, dark or a .jsonc file."), QStringLiteral("theme")});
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
    // Save (byte-exact: encoding, BOM and line endings are kept; see tests/markdown/tst_fidelity).
    auto* save = new QShortcut(QKeySequence::Save, &view);
    QObject::connect(save, &QShortcut::activated, &view, [&view, path] {
        QString error;
        if (!view.saveFile(path, &error)) std::fprintf(stderr, "Cannot save %s: %s\n", qPrintable(path), qPrintable(error));
    });
    auto* toggle = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_E), &view);
    QObject::connect(toggle, &QShortcut::activated, &view, [&view, updateTitle] {
        view.setSourceMode(!view.sourceMode());
        updateTitle();
    });
    QObject::connect(view.document(), &QTextDocument::contentsChanged, &view, updateTitle);

    if (parser.isSet(QStringLiteral("theme"))) {
        const QString name = parser.value(QStringLiteral("theme"));
        if (name == u"light" || name == u"dark") {
            view.setTheme(plumacode::Theme::builtin(name == u"dark"));
        } else {
            QString error;
            const auto theme = plumacode::Theme::load(name, &error);
            if (!theme) {
                std::fprintf(stderr, "Cannot load theme %s: %s\n", qPrintable(name), qPrintable(error));
                return 1;
            }
            view.setTheme(*theme);
        }
    }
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
    if (parser.isSet(QStringLiteral("bench"))) {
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
            // Images load in the background: wait for them so that they appear in the capture.
            view.mdLayout()->imageStore()->waitForIdle();
            QApplication::processEvents();
            QApplication::processEvents();
            view.grab().save(out);
            QApplication::quit();
        });
    }
    return QApplication::exec();
}

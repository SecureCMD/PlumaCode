// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// A window used at random: new documents, typing, files of every kind opened (text, Markdown, a
// PDF, an image, bytes), split and joined groups, tabs closed and moved between groups, the hex
// editor and the previews switched, files rewritten on disk, the event loop let run (timers,
// workers), and then the window closed and destroyed as the application does it. Whatever the
// order, nothing may be used once it is gone (the window's timers once its groups are deleted).

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QPointer>
#include <QStandardPaths>
#include <QTemporaryDir>

#include "FuzzInput.h"
#include "app/SettingsStore.h"
#include "editor/EditorView.h"
#include "ui/CommandRegistry.h"
#include "ui/DocumentTab.h"
#include "ui/MainWindow.h"

namespace {

// Never a dialog: the fuzzer has nobody to answer it.
class Window : public MainWindow {
protected:
    Answer askToSave(DocumentTab*) override { return Answer::Discard; }
    HugeFileAnswer askToOpenHuge(const QString&, qint64, qint64, qint64) override { return HugeFileAnswer::Cancel; }
    bool askSaveAsUtf8(DocumentTab*, const QString&) override { return false; }
    QString askSavePath(DocumentTab*) override { return {}; }
    QStringList askOpenPaths() override { return {}; }
    QString askOpenFolder() override { return {}; }
    QString askNewFile(const QString&) override { return {}; }
    void showError(const QString&, const QString&) override {}
    void openExternal(const QUrl&) override {}
};

// Commands that need no answer from anybody (no dialogs, no other processes).
const char* const kCommands[] = {
    "new_file", "close_file", "toggle_hex", "toggle_image_preview", "toggle_markdown_preview",
    "toggle_large_view", "toggle_word_wrap", "toggle_whitespace", "zoom_in", "zoom_out", "reset_zoom",
    "layout_single", "layout_columns", "layout_three_columns", "layout_rows", "layout_grid",
    "layout_column_and_rows", "split_right", "split_down", "split_left", "split_up", "grow_group",
    "shrink_group", "equalize_groups", "toggle_maximize_group", "close_group", "next_tab", "prev_tab",
    "toggle_side_bar", "toggle_outline", "show_find", "find_next", "find_prev", "show_replace",
    "toggle_overwrite", "markdown_preview_side", "toggle_hex_inspector", "toggle_markdown_appearance",
    "math_copy_result", "math_replace_with_result", "next_zone", "prev_zone", "show_recent_documents",
    "show_recent_documents_back",
};

QByteArray pdf()
{
    // Two pages of text, the second turned.
    QList<QByteArray> objects = {
        "<< /Type /Catalog /Pages 2 0 R >>",
        "<< /Type /Pages /Kids [4 0 R 6 0 R] /Count 2 >>",
        "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>",
        "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Contents 5 0 R /Resources << /Font << /F1 3 0 R >> >> >>",
        "<< /Length 44 >>\nstream\nBT /F1 24 Tf 72 700 Td (Hello PlumaCode) Tj ET\nendstream",
        "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Rotate 90 /Contents 7 0 R /Resources << /Font << /F1 3 0 R >> >> >>",
        "<< /Length 40 >>\nstream\nBT /F1 24 Tf 72 700 Td (Page 2 says hi) Tj ET\nendstream",
    };
    QByteArray out = "%PDF-1.7\n";
    QList<qsizetype> offsets;
    for (int i = 0; i < objects.size(); ++i) {
        offsets << out.size();
        out += QByteArray::number(i + 1) + " 0 obj\n" + objects[i] + "\nendobj\n";
    }
    const qsizetype xref = out.size();
    out += "xref\n0 " + QByteArray::number(objects.size() + 1) + "\n0000000000 65535 f \n";
    for (qsizetype o : offsets) out += QByteArray::number(o).rightJustified(10, '0') + " 00000 n \n";
    out += "trailer\n<< /Size " + QByteArray::number(objects.size() + 1) + " /Root 1 0 R >>\nstartxref\n" + QByteArray::number(xref) + "\n%%EOF\n";
    return out;
}

QApplication* app()
{
    static QApplication* instance = [] {
        qputenv("QT_QPA_PLATFORM", "offscreen");
        QStandardPaths::setTestModeEnabled(true);
        SettingsStore::setUserPathForTesting(QDir::tempPath() + QStringLiteral("/plumacode-fuzz-window/settings.jsonc"));
        static int argc = 1;
        static char name[] = "fuzz_window";
        static char* argv[] = {name, nullptr};
        return new QApplication(argc, argv);
    }();
    return instance;
}

void pump(int ms)
{
    QElapsedTimer t;
    t.start();
    do {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);  // as the event loop does
    } while (t.elapsed() < ms);
}

bool write(const QString& path, const QByteArray& bytes)
{
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
    if (size > 512) return 0;  // a few dozen steps
    app();
    static QTemporaryDir dir;
    static const QStringList files = [] {
        const QStringList names = {QStringLiteral("a.txt"), QStringLiteral("b.md"), QStringLiteral("c.pdf"),
                                   QStringLiteral("d.json"), QStringLiteral("e.bin"), QStringLiteral("f.png")};
        QStringList paths;
        for (const QString& n : names) paths << dir.filePath(n);
        return paths;
    }();
    // Fresh files for every run: one may have been rewritten.
    write(files[0], "hello\nworld 1+2=\n");
    write(files[1], "# Title\n\n- a list\n- [ ] a task\n\n| a | b |\n|---|---|\n| 1 | 2 |\n");
    write(files[2], pdf());
    write(files[3], "{\"a\": [1, 2, {\"b\": null}]}\n");
    write(files[4], QByteArray("\x00\x01\x02\xff\xfe binary", 12));
    write(files[5], QByteArray::fromHex("89504e470d0a1a0a0000000d49484452000000010000000108060000001f15c4890000000d4944415478da63f8ffff3f0005fe02fea7d6a4"
                                        "8f0000000049454e44ae426082"));

    FuzzInput in(data, size);
    QPointer<Window> w = new Window;
    w->setAttribute(Qt::WA_DeleteOnClose);  // as WindowManager makes them
    w->resize(1000, 700);
    if (in.flag()) w->show();
    const int commands = int(sizeof kCommands / sizeof *kCommands);
    for (int step = 0; step < 64 && !in.empty() && w; ++step) {
        const uint8_t op = in.byte();
        switch (op % 10) {
        case 0:
        case 1:
        case 2:
            if (QAction* a = w->commands().action(QString::fromLatin1(kCommands[in.byte() % commands]))) a->trigger();
            break;
        case 3: w->openFile(files[in.byte() % files.size()]); break;
        case 4:
            if (DocumentTab* tab = w->currentDocument(); tab && !tab->isHexView() && !tab->isImagePreview())
                tab->editor()->setContent(in.field());
            break;
        case 5:
            if (DocumentTab* tab = w->currentDocument()) w->closeTab(tab);
            break;
        case 6: pump(in.byte() % 40); break;
        case 7: {
            // Rewritten on disk while open (a LaTeX build, git checkout).
            const QString& path = files[in.byte() % files.size()];
            QByteArray bytes = in.field();
            if (path.endsWith(QStringLiteral(".pdf")) && in.flag()) bytes = pdf();
            write(path, bytes);
            break;
        }
        case 8:
            if (in.flag()) QFile::remove(files[in.byte() % files.size()]);
            break;
        case 9:
            // Closed as the user does it, then the event loop goes on for a while (the
            // deferred delete, and any timer still due).
            w->close();
            pump(in.byte() % 50);
            break;
        }
    }
    if (w) {
        w->close();
        pump(5);
    }
    if (w) delete w.data();
    QCoreApplication::processEvents();
    return 0;
}

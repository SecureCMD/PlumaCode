// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// PDF-01: a PDF is whatever the file says, and the tab shows it whole: the pages (Canvas), the side
// panel (every tab of the Inspector, the page's text in each mode), selection across pages and its
// text, find, zoom, night pages, layers. The view is often destroyed while its workers (fonts,
// find, the renderer's threads) are still busy: their results must not reach a view that is gone.
// The engine itself is fuzzed in LaminaPDF; this is what PlumaCode does with what it returns.

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QStandardPaths>

#include "FuzzInput.h"
#include "app/SettingsStore.h"
#include "pdf/PdfCanvas.h"
#include "pdf/PdfDocument.h"
#include "pdf/PdfInspector.h"
#include "pdf/PdfView.h"

using namespace plumacode::pdf;

namespace {

class Quiet : public View {
protected:
    bool confirmOpen(const QString&) override { return false; }
};

QApplication* app()
{
    static QApplication* instance = [] {
        qputenv("QT_QPA_PLATFORM", "offscreen");
        QStandardPaths::setTestModeEnabled(true);
        SettingsStore::setUserPathForTesting(QDir::tempPath() + QStringLiteral("/plumacode-fuzz-pdf/settings.jsonc"));
        static int argc = 1;
        static char name[] = "fuzz_pdf";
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

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
    if (size < 16 || size > 512 * 1024) return 0;
    app();
    // The last 8 bytes steer what is done; the rest is the file.
    FuzzInput steer(data + size - 8, 8);
    const QByteArray bytes(reinterpret_cast<const char*>(data), qsizetype(size - 8));

    auto* view = new Quiet;
    view->resize(700 + steer.byte(), 500 + steer.byte());
    const uint8_t what = steer.byte();
    if (what & 1) static_cast<QWidget*>(view)->show();  // View::show(doc) hides it
    view->setData(bytes, QStringLiteral("fuzz.pdf"));
    if (view->isValid()) {
        Canvas* canvas = view->canvas();
        Inspector* inspector = view->inspector();
        const int pages = canvas->document()->pageCount();
        FUZZ_ASSERT(pages >= 0);
        for (const QString& tab : inspector->tabTitles()) (void)inspector->rows(tab);
        for (int p = 0; p < std::min(pages, 4); ++p) {
            inspector->setPage(p);
            (void)inspector->pageText();
            const PageBox& box = canvas->document()->box(p);
            const QSizeF shown = box.shownSize();
            FUZZ_ASSERT(!(shown.width() < 0) && !(shown.height() < 0));
        }
        // A selection from one page to another, either way, and its text.
        const int a = steer.byte() % std::max(1, pages), b = steer.byte() % std::max(1, pages);
        const double x = steer.byte() * 3.0, y = steer.byte() * 4.0;
        canvas->selectBetween(a, {x, y}, b, {y, x});
        (void)canvas->selectedText();
        canvas->selectAllOnPage();
        (void)canvas->selectedText();
        (void)canvas->viewportPoint(b, {x, y});
        (void)view->summary();
        if (what & 2) canvas->setNight(true);
        if (what & 4) canvas->setOverlay(true);
        if (what & 8) canvas->setZoom(0.1 + (what >> 4));
        if (what & 16) canvas->setFit(Canvas::Fit::Page);
        if (what & 32) canvas->goToPage(b, y);
        if (what & 64) view->find(QStringLiteral("e"));
        if (what & 128) view->setInspectorVisible(false);
        if (what & 1) pump(what & 64 ? 30 : 10);
        if (what & 64) view->findNext(what & 2);
    }
    // Gone while the workers may still be at it.
    delete view;
    QCoreApplication::processEvents();
    return 0;
}

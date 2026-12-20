// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// PDF documents in a tab, drawn by LaminaPDF (PDF-01): a .pdf opens in the preview, its pages are
// drawn, find, links and the outline go to their pages, the point under the pointer reads in PDF
// units whatever the page's rotation, the side panel tells what is in the file (fonts and the
// substituted ones, the page's text), the hex editor is one click away, and a file rewritten on
// disk is shown again at the same place.

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QMouseEvent>
#include <QScrollBar>
#include <QTemporaryDir>
#include <QTest>

#include "app/SettingsStore.h"
#include "editor/EditorView.h"
#include "pdf/PdfCanvas.h"
#include "pdf/PdfDocument.h"
#include "pdf/PdfInspector.h"
#include "pdf/PdfView.h"
#include "ui/DocumentTab.h"
#include "ui/MainWindow.h"
#include "ui/StatusBar.h"

using namespace plumacode::pdf;

namespace {

class Window : public MainWindow {
protected:
    Answer askToSave(DocumentTab*) override { return Answer::Discard; }
};

// A small PDF written by hand: pages of text in Helvetica (not embedded, so drawn with a
// substitute), the first with a link to the second, an outline, and a second page turned 90°.
QByteArray samplePdf(const QString& firstLine = QStringLiteral("Hello PlumaCode"), int pages = 2)
{
    QList<QByteArray> objects;
    auto add = [&](const QByteArray& body) {
        objects << body;
        return int(objects.size());
    };
    const int catalog = add({}), pagesObj = add({}), font = add("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>");
    QList<int> pageIds;
    for (int i = 0; i < pages; ++i) {
        const QByteArray text = i == 0 ? firstLine.toLatin1() : QByteArray("Page ") + QByteArray::number(i + 1) + " says hello";
        const QByteArray stream = "BT /F1 24 Tf 72 700 Td (" + text + ") Tj ET";
        const int content = add("<< /Length " + QByteArray::number(stream.size()) + " >>\nstream\n" + stream + "\nendstream");
        pageIds << add({});
        QByteArray page = "<< /Type /Page /Parent " + QByteArray::number(pagesObj) + " 0 R /MediaBox [0 0 612 792] /Contents " +
                          QByteArray::number(content) + " 0 R /Resources << /Font << /F1 " + QByteArray::number(font) + " 0 R >> >>";
        if (i == 1) page += " /Rotate 90";
        objects[pageIds.last() - 1] = page + " >>";
    }
    // A link on page 1 (around its text) to page 2.
    if (pages > 1) {
        const int link = add("<< /Type /Annot /Subtype /Link /Rect [72 690 400 730] /Border [0 0 0] /Dest [" +
                             QByteArray::number(pageIds[1]) + " 0 R /XYZ 0 792 0] >>");
        objects[pageIds[0] - 1].chop(2);
        objects[pageIds[0] - 1] += " /Annots [" + QByteArray::number(link) + " 0 R] >>";
    }
    // An outline: one item per page.
    const int outline = add({});
    QList<int> items;
    for (int i = 0; i < pages; ++i) items << add({});
    for (int i = 0; i < pages; ++i) {
        QByteArray item = "<< /Title (Chapter " + QByteArray::number(i + 1) + ") /Parent " + QByteArray::number(outline) + " 0 R /Dest [" +
                          QByteArray::number(pageIds[i]) + " 0 R /Fit]";
        if (i > 0) item += " /Prev " + QByteArray::number(items[i - 1]) + " 0 R";
        if (i + 1 < pages) item += " /Next " + QByteArray::number(items[i + 1]) + " 0 R";
        objects[items[i] - 1] = item + " >>";
    }
    objects[outline - 1] = "<< /Type /Outlines /First " + QByteArray::number(items.first()) + " 0 R /Last " +
                           QByteArray::number(items.last()) + " 0 R /Count " + QByteArray::number(pages) + " >>";
    QByteArray kids;
    for (int id : pageIds) kids += QByteArray::number(id) + " 0 R ";
    objects[pagesObj - 1] = "<< /Type /Pages /Kids [" + kids + "] /Count " + QByteArray::number(pages) + " >>";
    objects[catalog - 1] = "<< /Type /Catalog /Pages " + QByteArray::number(pagesObj) + " 0 R /Outlines " +
                           QByteArray::number(outline) + " 0 R >>";

    QByteArray pdf = "%PDF-1.7\n%\xE2\xE3\xCF\xD3\n";
    QList<qsizetype> offsets;
    for (int i = 0; i < objects.size(); ++i) {
        offsets << pdf.size();
        pdf += QByteArray::number(i + 1) + " 0 obj\n" + objects[i] + "\nendobj\n";
    }
    const qsizetype xref = pdf.size();
    pdf += "xref\n0 " + QByteArray::number(objects.size() + 1) + "\n0000000000 65535 f \n";
    for (qsizetype o : offsets) pdf += QByteArray::number(o).rightJustified(10, '0') + " 00000 n \n";
    pdf += "trailer\n<< /Size " + QByteArray::number(objects.size() + 1) + " /Root 1 0 R >>\nstartxref\n" + QByteArray::number(xref) + "\n%%EOF\n";
    return pdf;
}

bool writeFile(const QString& path, const QByteArray& bytes)
{
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
}

}  // namespace

class TestPdfView : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        QVERIFY(dir_.isValid());
        settings_ = dir_.filePath(QStringLiteral("config/settings.jsonc"));
        QFile::remove(settings_);
        SettingsStore::setUserPathForTesting(settings_);
    }

    // Rotation and the crop box: a point read on the page as shown is the point of PDF user space.
    void coordinates()
    {
        const PageBox box{10, 20, 610, 820, 0};  // 600 × 800, origin moved by the crop box
        QCOMPARE(box.shownSize(), QSizeF(600, 800));
        QCOMPARE(box.toPageUnits({0, 0}), QPointF(10, 820));    // top-left: x0, y1
        QCOMPARE(box.toPageUnits({600, 800}), QPointF(610, 20));
        for (const int rotate : {90, 180, 270}) {
            const PageBox r{10, 20, 610, 820, rotate};
            QCOMPARE(r.shownSize(), rotate == 180 ? QSizeF(600, 800) : QSizeF(800, 600));
            for (const QPointF p : {QPointF(0, 0), QPointF(123.5, 456.25), QPointF(r.shownSize().width(), r.shownSize().height())})
                QCOMPARE(r.toShown(r.toPageUnits(p)), p);
        }
        // Turned 90° clockwise, the shown top-left is the page's bottom-left.
        QCOMPARE((PageBox{0, 0, 612, 792, 90}.toPageUnits({0, 0})), QPointF(0, 0));
    }

    void opensInTheTab()
    {
        const QString path = dir_.filePath(QStringLiteral("sample.pdf"));
        QVERIFY(writeFile(path, samplePdf()));
        Window w;
        w.resize(1200, 900);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(w.openFile(path));
        DocumentTab* tab = w.currentDocument();
        QVERIFY(tab->isPdf());
        View* pdf = tab->pdfView();
        QVERIFY(pdf);
        QVERIFY2(pdf->isValid(), qPrintable(pdf->error()));
        QCOMPARE(pdf->canvas()->document()->pageCount(), 2);
        QVERIFY(!pdf->canvas()->document()->repaired());  // the sample is a well-formed file
        QCOMPARE(w.statusBarWidget()->languageText(), QStringLiteral("PDF Document"));  // not its bytes' "Hexadecimal"
        QTRY_VERIFY(w.statusBarWidget()->positionText().startsWith(QStringLiteral("Page 1 of 2")));
        // The tiles come, until the screen is sharp.
        QTRY_VERIFY_WITH_TIMEOUT(pdf->canvas()->complete() && pdf->canvas()->drawnTiles() > 0, 10000);
        // Drawn: something dark (the text) on the white page.
        const QImage shot = pdf->canvas()->viewport()->grab().toImage();
        // PLUMACODE_PDF_SHOT=out.png [PLUMACODE_PDF_FILE=any.pdf]: a picture of the window, to look at.
        if (qEnvironmentVariableIsSet("PLUMACODE_PDF_SHOT")) {
            if (qEnvironmentVariableIsSet("PLUMACODE_PDF_FILE")) {
                QVERIFY(w.openFile(qEnvironmentVariable("PLUMACODE_PDF_FILE")));
                View* other = w.currentDocument()->pdfView();
                QVERIFY(other && other->isValid());
                other->inspector()->setCurrentIndex(other->inspector()->tabTitles().indexOf(QStringLiteral("Fonts")));
                other->canvas()->setOverlay(true);
                QTRY_VERIFY_WITH_TIMEOUT(other->canvas()->complete(), 10000);
                QTest::qWait(500);
            }
            w.grab().save(qEnvironmentVariable("PLUMACODE_PDF_SHOT"));
            if (qEnvironmentVariableIsSet("PLUMACODE_PDF_FILE")) return;
        }
        int dark = 0;
        for (int y = 0; y < shot.height(); y += 2)
            for (int x = 0; x < shot.width(); x += 2) dark += qGray(shot.pixel(x, y)) < 80;
        QVERIFY2(dark > 20, qPrintable(QString::number(dark)));

        // Its source (the PDF syntax, verbatim) and back.
        QVERIFY(tab->toggleImagePreview());
        QVERIFY(!tab->pdfView());
        QVERIFY(tab->editor()->content().startsWith("%PDF-1.7"));
        QVERIFY(tab->toggleImagePreview());
        QVERIFY(tab->pdfView());
    }

    // A selection goes on from one page to the next ones: dragged from a page's text to a later
    // page (out of sight: the pages scroll), it holds every page's text between, and copies it.
    void selectsAcrossPages()
    {
        const QString path = dir_.filePath(QStringLiteral("pages.pdf"));
        QVERIFY(writeFile(path, samplePdf(QStringLiteral("Hello PlumaCode"), 4)));
        Window w;
        w.resize(1000, 800);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(w.openFile(path));
        View* pdf = w.currentDocument()->pdfView();
        QVERIFY(pdf && pdf->isValid());
        Canvas* canvas = pdf->canvas();
        canvas->selectBetween(0, {80, 710}, 2, {500, 710});
        QString text = canvas->selectedText();
        QVERIFY2(text.startsWith(QStringLiteral("Hello PlumaCode")), qPrintable(text));
        QVERIFY2(text.contains(QStringLiteral("Page 2 says hello")), qPrintable(text));
        QVERIFY2(text.contains(QStringLiteral("Page 3 says hello")), qPrintable(text));
        QVERIFY2(!text.contains(QStringLiteral("Page 4")), qPrintable(text));
        // Backwards, from page 3 to the middle of page 1.
        canvas->selectBetween(2, {500, 710}, 0, {200, 710});
        text = canvas->selectedText();
        QVERIFY2(!text.startsWith(QStringLiteral("Hello")) && text.endsWith(QStringLiteral("Page 3 says hello")), qPrintable(text));

        // With the mouse: pressed on page 1's text, moved below the window, the pages scroll and the
        // selection grows.
        canvas->setFit(Canvas::Fit::Width);
        canvas->goToPage(0);
        QWidget* vp = canvas->viewport();
        const QPointF start = canvas->viewportPoint(0, {75, 710});
        QVERIFY(vp->rect().contains(start.toPoint()));
        auto send = [vp](QEvent::Type type, QPointF at, Qt::MouseButtons buttons) {
            QMouseEvent e(type, at, vp->mapToGlobal(at), Qt::LeftButton, buttons, Qt::NoModifier);
            QApplication::sendEvent(vp, &e);
        };
        const int top = canvas->verticalScrollBar()->value();
        send(QEvent::MouseButtonPress, start, Qt::LeftButton);
        send(QEvent::MouseMove, QPointF(start.x() + 200, vp->height() + 40), Qt::LeftButton);
        QTRY_VERIFY(canvas->verticalScrollBar()->value() > top + 200);
        QTRY_VERIFY(canvas->selectedText().contains(QStringLiteral("Page 2 says hello")));
        send(QEvent::MouseButtonRelease, QPointF(start.x() + 200, vp->height() + 40), Qt::NoButton);
        const int after = canvas->verticalScrollBar()->value();
        QTest::qWait(100);
        QCOMPARE(canvas->verticalScrollBar()->value(), after);  // released: no more scrolling
        QVERIFY(canvas->selectedText().startsWith(QStringLiteral("Hello PlumaCode")));
    }

    // Closed while its pages are being drawn: the renderer's threads read the side panel's layers,
    // so they stop before the panel goes (found by fuzz_window, a use after free under ASan).
    void destroyedWhileDrawing()
    {
        const QByteArray bytes = samplePdf(QStringLiteral("Hello PlumaCode"), 6);
        for (int i = 0; i < 20; ++i) {
            auto* view = new View;
            view->resize(800, 600);
            view->QWidget::show();
            view->setData(bytes, QStringLiteral("drawing.pdf"));
            QVERIFY(view->isValid());
            view->canvas()->setZoom(4);  // many tiles: the threads are busy
            QCoreApplication::processEvents();
            delete view;
        }
    }

    void findLinksAndOutline()
    {
        const QString path = dir_.filePath(QStringLiteral("nav.pdf"));
        QVERIFY(writeFile(path, samplePdf(QStringLiteral("Hello PlumaCode"), 5)));
        Window w;
        w.resize(1000, 800);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(w.openFile(path));
        View* pdf = w.currentDocument()->pdfView();
        QVERIFY(pdf && pdf->isValid());
        Canvas* canvas = pdf->canvas();
        // Find: every page says hello.
        pdf->find(QStringLiteral("hello"));
        QTRY_COMPARE(pdf->hitCount(), 5);
        pdf->findNext();
        pdf->findNext();
        QTRY_COMPARE(canvas->currentPage(), 2);
        pdf->find(QStringLiteral("nowhere to be found"));
        QTRY_COMPARE(pdf->hitCount(), 0);
        // The outline goes to its page.
        canvas->goToPage(0);
        QVERIFY(pdf->inspector()->tabTitles().contains(QStringLiteral("Outline")));
        QCOMPARE(pdf->inspector()->rows(QStringLiteral("Outline")).size(), 5);
        emit pdf->inspector()->navigate(Target{3, qQNaN(), {}});
        QTRY_COMPARE(canvas->currentPage(), 3);
        // The link on page 1 goes to page 2.
        canvas->setFit(Canvas::Fit::Width);
        canvas->goToPage(0);
        QTRY_COMPARE(canvas->currentPage(), 0);
        const QPoint click = canvas->viewportPoint(0, {200, 710}).toPoint();
        QTest::mouseMove(canvas->viewport(), click);
        QTRY_COMPARE(canvas->pointerPage(), 0);
        QVERIFY(std::abs(canvas->pointerPoint().y() - 710) < 2);
        QVERIFY(canvas->pointerText().startsWith(QStringLiteral("page 1: ")));
        QTest::mouseClick(canvas->viewport(), Qt::LeftButton, {}, click);
        QTRY_COMPARE(canvas->currentPage(), 1);
    }

    // What a developer looks for: the substituted font, the page's text, the document's facts.
    void inspector()
    {
        const QString path = dir_.filePath(QStringLiteral("facts.pdf"));
        QVERIFY(writeFile(path, samplePdf()));
        Window w;
        w.resize(1000, 800);
        QVERIFY(w.openFile(path));
        View* pdf = w.currentDocument()->pdfView();
        QVERIFY(pdf && pdf->isValid());
        Inspector* inspector = pdf->inspector();
        const QStringList tabs = inspector->tabTitles();
        QVERIFY(tabs.contains(QStringLiteral("Document")));
        QVERIFY(tabs.contains(QStringLiteral("Fonts")));
        QVERIFY(!tabs.contains(QStringLiteral("Layers")));       // none in this file
        QVERIFY(!tabs.contains(QStringLiteral("Attachments")));
        QTRY_VERIFY(!inspector->rows(QStringLiteral("Fonts")).isEmpty());
        const QString helvetica = inspector->rows(QStringLiteral("Fonts")).first();
        QVERIFY2(helvetica.startsWith(QStringLiteral("Helvetica | Type 1 | no |")), qPrintable(helvetica));
        QVERIFY2(helvetica.contains(QStringLiteral("Liberation")), qPrintable(helvetica));  // drawn with a substitute
        QVERIFY2(inspector->pageText().contains(QStringLiteral("Hello PlumaCode")), qPrintable(inspector->pageText()));
        const QString facts = inspector->rows(QStringLiteral("Document")).join(u'\n');
        QVERIFY2(facts.contains(QStringLiteral("PDF version | 1.7")), qPrintable(facts));
        QVERIFY(facts.contains(QStringLiteral("Rotation | 0°")));
    }

    // A build that rewrites the file: shown again, at the same page, once it has settled.
    void reloadsWhenRewritten()
    {
        const QString path = dir_.filePath(QStringLiteral("build.pdf"));
        QVERIFY(writeFile(path, samplePdf(QStringLiteral("First build"), 4)));
        Window w;
        w.resize(900, 700);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(w.openFile(path));
        View* pdf = w.currentDocument()->pdfView();
        QVERIFY(pdf && pdf->isValid());
        pdf->canvas()->goToPage(2);
        QTRY_COMPARE(pdf->canvas()->currentPage(), 2);
        const auto before = pdf->canvas()->document();
        QTest::qWait(1100);  // a new modification time
        QVERIFY(writeFile(path, samplePdf(QStringLiteral("Second build"), 4)));
        QTRY_VERIFY_WITH_TIMEOUT(pdf->canvas()->document() != before, 10000);
        QCOMPARE(pdf->canvas()->currentPage(), 2);
        QTRY_VERIFY(pdf->summary().startsWith(QStringLiteral("Page 3 of 4")));
    }

    // Not a PDF: said so, without a crash.
    void damaged()
    {
        const QString path = dir_.filePath(QStringLiteral("broken.pdf"));
        QVERIFY(writeFile(path, "%PDF-1.4\nthis is not really a PDF at all\n"));
        Window w;
        QVERIFY(w.openFile(path));
        View* pdf = w.currentDocument()->pdfView();
        QVERIFY(pdf);
        QVERIFY(!pdf->isValid());
        QVERIFY(!pdf->error().isEmpty());
    }

private:
    QTemporaryDir dir_;
    QString settings_;
};

QTEST_MAIN(TestPdfView)
#include "tst_pdfview.moc"

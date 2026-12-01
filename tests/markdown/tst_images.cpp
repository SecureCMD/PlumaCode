// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Images in the Markdown view: asynchronous loading, LRU budget, SVG, remote images only with
// permission (MD-07), and pasting images into the attachments folder (MD-10).

#include <QBuffer>
#include <QElapsedTimer>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QScrollBar>
#include <QSignalSpy>
#include <QTest>
#include <QTextBlock>

#include "BenchFactor.h"
#include "TestSupport.h"
#include "markdown/MdImages.h"
#include "markdown/MdLayout.h"

using namespace testsupport;
using plumamd::ImageStore;
using plumamd::MarkdownView;

namespace {

QImage gradient(int w, int h) {
    QImage img(w, h, QImage::Format_RGB32);
    QPainter p(&img);
    QLinearGradient g(0, 0, w, h);
    g.setColorAt(0, Qt::blue);
    g.setColorAt(1, Qt::red);
    p.fillRect(img.rect(), g);
    return img;
}

QByteArray png(const QImage& image) {
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return bytes;
}

const QByteArray kSvg = R"(<svg xmlns="http://www.w3.org/2000/svg" width="120" height="60"><rect width="120" height="60" fill="green"/></svg>)";

// Paste entry points without touching the system clipboard.
struct PasteView : MarkdownView {
    using MarkdownView::canInsertFromMimeData;
    using MarkdownView::insertFromMimeData;
};

// Waits until `url` leaves the Loading state.
ImageStore::State settle(ImageStore& store, const QString& url) {
    QElapsedTimer timer;
    timer.start();
    while (store.request(url).state == ImageStore::State::Loading && timer.elapsed() < 5000) QTest::qWait(5);
    return store.request(url).state;
}

}  // namespace

class TestImages : public QObject {
    Q_OBJECT

private slots:
    void init();
    void loadsAsynchronously();
    void resolvesRelativeAndAbsolutePaths();
    void missingFileFails();
    void svgIsRenderedSharp();
    void svgCssVariablesAndAppearance();
    void imagesChangedOnDiskAreReadAgain();
    void largeImagesAreDownscaled();
    void cacheStaysWithinBudget();
    void remoteImagesNeedPermission();
    void layoutDoesNotWaitForDecoding();
    void clickingTheRemotePlaceholderAllowsRemoteImages();
    void pastedBitmapIsSavedAndLinked();
    void pastedImageFilesAreCopied();
    void pasteWithoutADocumentFolderInsertsNothing();

private:
    QTemporaryDir dir_;
};

void TestImages::init() {
    QVERIFY(dir_.isValid());
}

void TestImages::loadsAsynchronously() {
    QVERIFY(writeFile(dir_.filePath(QStringLiteral("a.png")), png(gradient(200, 100))));
    ImageStore store;
    store.setBaseDirectory(dir_.path());
    QSignalSpy spy(&store, &ImageStore::changed);
    QCOMPARE(store.request(QStringLiteral("a.png")).state, ImageStore::State::Loading);
    QVERIFY(spy.wait(5000));
    QCOMPARE(spy.at(0).at(0).toString(), QStringLiteral("a.png"));
    const ImageStore::Entry& e = store.request(QStringLiteral("a.png"));
    QCOMPARE(e.state, ImageStore::State::Ready);
    QCOMPARE(e.image.deviceIndependentSize(), QSizeF(200, 100));
}

void TestImages::resolvesRelativeAndAbsolutePaths() {
    QDir(dir_.path()).mkpath(QStringLiteral("sub dir"));
    QVERIFY(writeFile(dir_.filePath(QStringLiteral("sub dir/b é.png")), png(gradient(10, 10))));
    ImageStore store;
    store.setBaseDirectory(dir_.path());
    QCOMPARE(settle(store, QStringLiteral("sub%20dir/b%20%C3%A9.png")), ImageStore::State::Ready);
    QCOMPARE(settle(store, QStringLiteral("sub dir/b é.png")), ImageStore::State::Ready);
    QCOMPARE(settle(store, dir_.filePath(QStringLiteral("sub dir/b é.png"))), ImageStore::State::Ready);
    QCOMPARE(settle(store, QUrl::fromLocalFile(dir_.filePath(QStringLiteral("sub dir/b é.png"))).toString()),
             ImageStore::State::Ready);
}

void TestImages::missingFileFails() {
    ImageStore store;
    store.setBaseDirectory(dir_.path());
    QCOMPARE(settle(store, QStringLiteral("nope.png")), ImageStore::State::Failed);
    QVERIFY(!store.request(QStringLiteral("nope.png")).error.isEmpty());
    QVERIFY(writeFile(dir_.filePath(QStringLiteral("broken.png")), "not an image"));
    QCOMPARE(settle(store, QStringLiteral("broken.png")), ImageStore::State::Failed);
}

void TestImages::svgIsRenderedSharp() {
    QVERIFY(writeFile(dir_.filePath(QStringLiteral("c.svg")), kSvg));
    ImageStore store;
    store.setBaseDirectory(dir_.path());
    QCOMPARE(settle(store, QStringLiteral("c.svg")), ImageStore::State::Ready);
    const QImage& image = store.request(QStringLiteral("c.svg")).image;
    QCOMPARE(image.deviceIndependentSize(), QSizeF(120, 60));  // drawn at its own size…
    QCOMPARE(image.width(), 240);                              // …with twice the pixels
    QCOMPARE(QColor(image.pixel(100, 50)), QColor(0, 128, 0));  // SVG "green"
}

// MD-19: an SVG coloured with custom properties and light/dark styles, as design tools write
// them, drawn as a browser would (Qt alone draws it black), in the preview's appearance.
void TestImages::svgCssVariablesAndAppearance() {
    const QByteArray themed =
        "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"40\" height=\"20\">"
        "<style>svg{--bg:#00ff00;--tint:rgba(0,0,255,.5)}"
        "@media (prefers-color-scheme:dark){svg{--bg:#0000ff}}"
        ".bg{fill:var(--bg)}.tint{fill:var(--tint)}</style>"
        "<rect class=\"bg\" width=\"40\" height=\"20\" stroke-width=\"0\"/>"
        "<rect class=\"tint\" x=\"30\" width=\"10\" height=\"20\"/>"
        "<clipPath id=\"c\"><rect width=\"10\" height=\"20\"/></clipPath></svg>";
    QVERIFY(writeFile(dir_.filePath(QStringLiteral("themed.svg")), themed));
    ImageStore store;
    store.setBaseDirectory(dir_.path());
    QCOMPARE(settle(store, QStringLiteral("themed.svg")), ImageStore::State::Ready);
    QImage image = store.request(QStringLiteral("themed.svg")).image;
    QCOMPARE(QColor(image.pixel(30, 20)), QColor(0, 255, 0));  // light; not black under the stray clip path
    QColor tint = QColor::fromRgba(image.pixel(70, 20));
    QVERIFY(tint.blue() > 100 && tint.green() > 100);  // half blue over green, not black
    // Dark: drawn again with the dark values.
    QSignalSpy changed(&store, &ImageStore::changed);
    store.setDark(true);
    QCOMPARE(changed.count(), 1);
    QCOMPARE(settle(store, QStringLiteral("themed.svg")), ImageStore::State::Ready);
    image = store.request(QStringLiteral("themed.svg")).image;
    QCOMPARE(QColor(image.pixel(30, 20)), QColor(0, 0, 255));
    // Images that look the same either way are kept.
    QVERIFY(writeFile(dir_.filePath(QStringLiteral("plain.svg")), kSvg));
    QCOMPARE(settle(store, QStringLiteral("plain.svg")), ImageStore::State::Ready);
    changed.clear();
    store.setDark(false);
    QCOMPARE(changed.count(), 1);
    QCOMPARE(store.request(QStringLiteral("plain.svg")).state, ImageStore::State::Ready);
}

// An image saved after it was linked, or edited while the document is open, shows as it is now.
void TestImages::imagesChangedOnDiskAreReadAgain() {
    ImageStore store;
    store.setBaseDirectory(dir_.path());
    QCOMPARE(settle(store, QStringLiteral("later.svg")), ImageStore::State::Failed);
    QVERIFY(writeFile(dir_.filePath(QStringLiteral("later.svg")), kSvg));
    QTRY_COMPARE_WITH_TIMEOUT(store.request(QStringLiteral("later.svg")).state, ImageStore::State::Ready, 5000);
    QCOMPARE(QColor(store.request(QStringLiteral("later.svg")).image.pixel(100, 50)), QColor(0, 128, 0));
    QByteArray red = kSvg;
    red.replace("green", "red");
    red.replace("width=\"120\"", "width=\"121\"");  // another size too, whatever the clock's resolution
    QVERIFY(writeFile(dir_.filePath(QStringLiteral("later.svg")), red));
    QTRY_COMPARE_WITH_TIMEOUT(QColor(store.request(QStringLiteral("later.svg")).image.pixel(100, 50)), QColor(255, 0, 0), 5000);
}

void TestImages::largeImagesAreDownscaled() {
    QVERIFY(writeFile(dir_.filePath(QStringLiteral("big.png")), png(gradient(4000, 1000))));
    ImageStore store;
    store.setBaseDirectory(dir_.path());
    QCOMPARE(settle(store, QStringLiteral("big.png")), ImageStore::State::Ready);
    const QImage& image = store.request(QStringLiteral("big.png")).image;
    QCOMPARE(image.width(), 1600);                                // decoded at most 1600 px wide
    QCOMPARE(image.deviceIndependentSize(), QSizeF(4000, 1000));  // but keeps its natural size
}

void TestImages::cacheStaysWithinBudget() {
    for (int i = 0; i < 4; ++i)
        QVERIFY(writeFile(dir_.filePath(QStringLiteral("img%1.png").arg(i)), png(gradient(512, 512))));
    ImageStore store;  // each image: 512 x 512 x 4 bytes = 1 MiB
    store.setBaseDirectory(dir_.path());
    store.setBudget(2 * 1024 * 1024 + 1000);
    for (int i = 0; i < 4; ++i) QCOMPARE(settle(store, QStringLiteral("img%1.png").arg(i)), ImageStore::State::Ready);
    QVERIFY(store.bytesUsed() <= store.budget());
    // The oldest ones were dropped and load again on request; the newest stays.
    QCOMPARE(store.request(QStringLiteral("img0.png")).state, ImageStore::State::Loading);
    QCOMPARE(store.request(QStringLiteral("img3.png")).state, ImageStore::State::Ready);
}

void TestImages::remoteImagesNeedPermission() {
    ImageStore store;
    int fetches = 0;
    store.setFetcher([&fetches](const QUrl&, std::function<void(QByteArray, QString)> done) {
        ++fetches;
        done(png(gradient(30, 20)), {});
    });
    QSignalSpy spy(&store, &ImageStore::changed);
    const QString url = QStringLiteral("https://example.com/x.png");
    QCOMPARE(store.request(url).state, ImageStore::State::Blocked);
    QCOMPARE(store.request(url).state, ImageStore::State::Blocked);
    QCOMPARE(fetches, 0);
    QCOMPARE(store.remoteRequests(), 0);

    store.setRemoteAllowed(true);
    QVERIFY(!spy.isEmpty());  // blocked images are announced so that views request them again
    QCOMPARE(settle(store, url), ImageStore::State::Ready);
    QCOMPARE(fetches, 1);
    QCOMPARE(store.request(url).image.deviceIndependentSize(), QSizeF(30, 20));
}

// "Works without blocking typing": layout and painting never decode images.
void TestImages::layoutDoesNotWaitForDecoding() {
    QVERIFY(writeFile(dir_.filePath(QStringLiteral("huge.png")), png(gradient(6000, 4000))));
    QVERIFY(writeFile(dir_.filePath(QStringLiteral("doc.md")), "# Title\n\n![huge](huge.png)\n\nText after.\n"));
    MarkdownView view;
    prepare(view);
    QVERIFY(view.openFile(dir_.filePath(QStringLiteral("doc.md"))));
    QElapsedTimer timer;
    timer.start();
    paintNow(view);
    const qint64 paintMs = timer.elapsed();
    const QTextBlock imageLine = view.document()->findBlockByNumber(2);
    const qreal before = view.mdLayout()->blockBoundingRect(imageLine).height();
    QCOMPARE(view.mdLayout()->imageStore()->request(QStringLiteral("huge.png")).state, ImageStore::State::Loading);
    QVERIFY2(paintMs < 100 * benchFactor(), qPrintable(QStringLiteral("first paint took %1 ms").arg(paintMs)));
    // Typing while the image decodes.
    placeCursor(view, view.document()->lastBlock().position());
    view.insertPlainText(QStringLiteral("typed"));
    paintNow(view);
    QTRY_VERIFY_WITH_TIMEOUT(view.mdLayout()->blockBoundingRect(imageLine).height() > before + 100, 10000);
    QString why;
    QVERIFY2(view.mdLayout()->verifyConsistency(&why) == 0, qPrintable(why));
}

void TestImages::clickingTheRemotePlaceholderAllowsRemoteImages() {
    QVERIFY(writeFile(dir_.filePath(QStringLiteral("remote.md")), "Intro\n\n![logo](https://example.com/logo.png)\n\nEnd\n"));
    MarkdownView view;
    prepare(view);
    int fetches = 0;
    view.mdLayout()->imageStore()->setFetcher([&fetches](const QUrl&, std::function<void(QByteArray, QString)> done) {
        ++fetches;
        done(png(gradient(300, 200)), {});
    });
    QVERIFY(view.openFile(dir_.filePath(QStringLiteral("remote.md"))));
    view.moveCursor(QTextCursor::End);
    paintNow(view);
    QCOMPARE(fetches, 0);
    const QTextBlock line = view.document()->findBlockByNumber(2);
    const QRectF rect = view.mdLayout()->blockBoundingRect(line);
    const QPointF point(rect.center().x(), rect.bottom() - 20);  // inside the placeholder box
    QVERIFY(view.mdLayout()->remoteImageAt(point));
    const QPoint viewportPoint = (point - QPointF(view.horizontalScrollBar()->value(), view.verticalScrollBar()->value())).toPoint();
    QTest::mouseClick(view.viewport(), Qt::LeftButton, {}, viewportPoint);
    // MD-07: in this document, or always.
    QMenu* menu = view.findChild<QMenu*>(QStringLiteral("remoteImagesMenu"));
    QVERIFY(menu);
    QCOMPARE(menu->actions().size(), 2);
    QCOMPARE(fetches, 0);
    menu->actions().first()->trigger();
    QTRY_COMPARE(fetches, 1);
    QTRY_VERIFY(view.mdLayout()->blockBoundingRect(line).height() > 200);
}

void TestImages::pastedBitmapIsSavedAndLinked() {
    QVERIFY(writeFile(dir_.filePath(QStringLiteral("notes.md")), "Before\n"));
    PasteView view;
    prepare(view);
    QVERIFY(view.openFile(dir_.filePath(QStringLiteral("notes.md"))));
    view.moveCursor(QTextCursor::End);
    QMimeData mime;
    mime.setImageData(gradient(64, 32));
    QVERIFY(view.canInsertFromMimeData(&mime));
    view.insertFromMimeData(&mime);
    const QString text = view.text();
    QVERIFY2(text.startsWith(QStringLiteral("Before\n![](attachments/pasted-image-")), qPrintable(text));
    QVERIFY(text.endsWith(QStringLiteral(".png)")));
    const QString link = text.section(u'(', 1).chopped(1);
    QImage saved(dir_.filePath(link));
    QCOMPARE(saved.size(), QSize(64, 32));
    view.document()->undo();
    QCOMPARE(view.text(), QStringLiteral("Before\n"));
}

void TestImages::pastedImageFilesAreCopied() {
    QTemporaryDir elsewhere;
    QVERIFY(writeFile(elsewhere.filePath(QStringLiteral("My photo (1).png")), png(gradient(8, 8))));
    QVERIFY(writeFile(dir_.filePath(QStringLiteral("notes.md")), ""));
    QVERIFY(writeFile(dir_.filePath(QStringLiteral("local.png")), png(gradient(8, 8))));
    PasteView view;
    prepare(view);
    QVERIFY(view.openFile(dir_.filePath(QStringLiteral("notes.md"))));
    QMimeData mime;
    mime.setUrls({QUrl::fromLocalFile(elsewhere.filePath(QStringLiteral("My photo (1).png"))),
                  QUrl::fromLocalFile(dir_.filePath(QStringLiteral("local.png")))});
    view.insertFromMimeData(&mime);
    // Copied into attachments (encoded so that spaces and parentheses keep the link valid);
    // a file already next to the document is linked in place.
    QCOMPARE(view.text(), QStringLiteral("![My photo (1)](attachments/My%20photo%20%281%29.png)\n![local](local.png)"));
    QVERIFY(QFileInfo::exists(dir_.filePath(QStringLiteral("attachments/My photo (1).png"))));
    // The links resolve to the images.
    ImageStore& store = *view.mdLayout()->imageStore();
    QCOMPARE(settle(store, QStringLiteral("attachments/My%20photo%20%281%29.png")), ImageStore::State::Ready);
}

void TestImages::pasteWithoutADocumentFolderInsertsNothing() {
    PasteView view;  // never opened or saved: no folder for attachments
    prepare(view);
    QMimeData mime;
    mime.setImageData(gradient(4, 4));
    view.insertFromMimeData(&mime);
    QCOMPARE(view.text(), QString());
}

QTEST_MAIN(TestImages)
#include "tst_images.moc"

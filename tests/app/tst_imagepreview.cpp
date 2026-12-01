// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// IM-01: image files in the preview: an SVG over its code, a PNG over the hex editor, Cmd/Ctrl+E
// between them, the preview following the text, the zoom, broken files and the setting.

#include <QAction>
#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QMenuBar>
#include <QTemporaryDir>
#include <QTest>
#include <QToolButton>

#include <Scintilla.h>

#include "app/SettingsStore.h"
#include "editor/EditorView.h"
#include "ui/DocumentTab.h"
#include "ui/HexEditor.h"
#include "ui/ImagePreview.h"
#include "ui/MainWindow.h"
#include "ui/StatusBar.h"

namespace {

bool writeFile(const QString& path, const QByteArray& bytes) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
}

QByteArray readFile(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

QAction* menuAction(QMainWindow* w, const QString& action) {
    for (QAction* m : w->menuBar()->actions()) {
        if (!m->menu()) continue;
        for (QAction* a : m->menu()->actions())
            if (a->text().remove(u'&') == action) return a;
    }
    return nullptr;
}

class Window : public MainWindow {
protected:
    Answer askToSave(DocumentTab*) override { return Answer::Discard; }
    void showError(const QString& title, const QString& text) override { errors << title + QStringLiteral(": ") + text; }

public:
    QStringList errors;
};

QByteArray svg(const char* fill) {
    return QByteArray("<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"40\" height=\"20\" viewBox=\"0 0 40 20\">\n"
                      "  <rect x=\"0\" y=\"0\" width=\"40\" height=\"20\" fill=\"") +
           fill + "\"/>\n</svg>\n";
}

QByteArray png(QSize size, QColor colour) {
    QImage image(size, QImage::Format_ARGB32);
    image.fill(colour);
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return bytes;
}

// As typing would: the document is modified.
void replaceText(DocumentTab* tab, const QByteArray& text) {
    tab->editor()->send(SCI_SELECTALL);
    tab->editor()->send(SCI_REPLACESEL, 0, reinterpret_cast<sptr_t>(text.constData()));
}

QColor centre(const ImagePreview* preview) {
    const QImage image = preview->render();
    return image.pixelColor(image.width() / 2, image.height() / 2);
}

}  // namespace

class TestImagePreview : public QObject {
    Q_OBJECT

private slots:
    void init() {
        QVERIFY(dir_.isValid());
        settings_ = dir_.filePath(QStringLiteral("config/settings.jsonc"));
        QFile::remove(settings_);
        SettingsStore::setUserPathForTesting(settings_);
    }

    void knowsWhichFilesAreImages() {
        QVERIFY(ImagePreview::canShow(QStringLiteral("/a/icon.svg")));
        QVERIFY(ImagePreview::canShow(QStringLiteral("/a/ICON.SVG")));
        QVERIFY(ImagePreview::canShow(QStringLiteral("/a/icon.svgz")));
        QVERIFY(ImagePreview::canShow(QStringLiteral("/a/photo.png")));
        QVERIFY(ImagePreview::canShow(QStringLiteral("/a/photo.jpg")));
        QVERIFY(!ImagePreview::canShow(QStringLiteral("/a/main.cpp")));
        QVERIFY(!ImagePreview::canShow(QStringLiteral("/a/icon.xpm")));  // text first
        QVERIFY(!ImagePreview::canShow(QStringLiteral("/a/svg")));
    }

    void svgOpensInThePreview() {
        Window w;
        w.show();
        const QString path = file(QStringLiteral("box.svg"), svg("#ff0000"));
        QVERIFY(w.openFile(path));
        DocumentTab* tab = w.currentDocument();
        QVERIFY(tab->isImage());
        QVERIFY(tab->isImagePreview());
        ImagePreview* preview = tab->imagePreview();
        QVERIFY(preview);
        QVERIFY(preview->isValid());
        QCOMPARE(preview->formatName(), QStringLiteral("SVG"));
        QCOMPARE(preview->imageSize(), QSize(40, 20));
        QCOMPARE(centre(preview), QColor(0xFF, 0x00, 0x00));
        QVERIFY(preview->isVisible());
        QVERIFY(!tab->editor()->isVisible());
        QVERIFY(!tab->textTarget());  // no find in an image
        QVERIFY(!tab->isModified());
        QCOMPARE(w.statusBarWidget()->languageText(), QStringLiteral("SVG Image"));
        QVERIFY(w.statusBarWidget()->positionText().startsWith(QStringLiteral("40 × 20 pixels")));
        // The text is in the code editor underneath, as it was.
        QCOMPARE(tab->content(), svg("#ff0000"));
    }

    void cmdEGoesToTheCodeAndBack() {
        Window w;
        w.show();
        const QString path = file(QStringLiteral("toggle.svg"), svg("#ff0000"));
        QVERIFY(w.openFile(path));
        DocumentTab* tab = w.currentDocument();
        // Cmd/Ctrl+E is Toggle Markdown Preview's key: on an image it does the same.
        QAction* markdown = menuAction(&w, QStringLiteral("Toggle Markdown Preview"));
        QAction* image = menuAction(&w, QStringLiteral("Toggle Image Preview"));
        QVERIFY(markdown && image);
        markdown->trigger();
        QVERIFY(!tab->isImagePreview());
        QVERIFY(tab->editor()->isVisible());
        QVERIFY(tab->textTarget());
        QCOMPARE(w.statusBarWidget()->markdownModeText(), QStringLiteral("Source"));
        // An edit, and back to the preview: it shows the edit, before saving.
        QByteArray text = tab->content();
        text.replace("#ff0000", "#0000ff");
        replaceText(tab, text);
        QVERIFY(tab->isModified());
        image->trigger();
        QVERIFY(tab->isImagePreview());
        QCOMPARE(w.statusBarWidget()->markdownModeText(), QStringLiteral("Preview"));
        QCOMPARE(centre(tab->imagePreview()), QColor(0x00, 0x00, 0xFF));
        // Saved from the preview, it is the text that is written.
        QVERIFY(w.save(tab));
        QCOMPARE(readFile(path), svg("#0000ff"));
    }

    void thePreviewFollowsTheText() {
        Window w;
        w.show();
        QVERIFY(w.openFile(file(QStringLiteral("live.svg"), svg("#ff0000"))));
        DocumentTab* tab = w.currentDocument();
        QVERIFY(tab->isImagePreview());
        // Changed while shown (Undo from the menu, another view): it is drawn again.
        QByteArray text = tab->content();
        text.replace("#ff0000", "#00ff00");
        replaceText(tab, text);
        QTRY_COMPARE(centre(tab->imagePreview()), QColor(0x00, 0xFF, 0x00));
    }

    void pngOpensOverTheHexEditor() {
        Window w;
        w.show();
        const QString path = file(QStringLiteral("dot.png"), png(QSize(300, 200), QColor(0x12, 0x34, 0x56)));
        QVERIFY(w.openFile(path));
        DocumentTab* tab = w.currentDocument();
        QVERIFY(tab->isImagePreview());
        QVERIFY(tab->isHexView());  // the bytes are in the hex editor underneath
        ImagePreview* preview = tab->imagePreview();
        QCOMPARE(preview->formatName(), QStringLiteral("PNG"));
        QCOMPARE(preview->imageSize(), QSize(300, 200));
        QCOMPARE(centre(preview), QColor(0x12, 0x34, 0x56));
        QCOMPARE(w.statusBarWidget()->languageText(), QStringLiteral("PNG Image"));
        QVERIFY(w.toggleImagePreview());
        QVERIFY(tab->hexEditor()->isVisible());
        QCOMPARE(w.statusBarWidget()->markdownModeText(), QStringLiteral("Hexadecimal"));
        QVERIFY(w.toggleImagePreview());
        QVERIFY(tab->isImagePreview());
        QVERIFY(!tab->hexEditor()->isVisible());
        QVERIFY(!tab->isModified());
    }

    void brokenFilesSaySo() {
        Window w;
        w.show();
        QVERIFY(w.openFile(file(QStringLiteral("broken.svg"), "<svg xmlns=\"http://www.w3.org/2000/svg\"><rect</svg")));
        DocumentTab* tab = w.currentDocument();
        QVERIFY(tab->isImagePreview());
        QVERIFY(!tab->imagePreview()->isValid());
        QVERIFY(tab->imagePreview()->error().contains(QStringLiteral("errors")));
        QVERIFY(w.toggleImagePreview());  // to the code, to fix it
        QVERIFY(tab->editor()->isVisible());

        QVERIFY(w.openFile(file(QStringLiteral("broken.png"), QByteArray("\x89PNG\r\n\x1a\n garbage", 17))));
        tab = w.currentDocument();
        QVERIFY(tab->isImagePreview());
        QVERIFY(!tab->imagePreview()->isValid());
        QVERIFY(!tab->imagePreview()->error().isEmpty());
    }

    // MD-19: CSS custom properties, light and dark: the dark ones on the dark backdrop.
    void svgWithLightAndDarkStyles() {
        Window w;
        w.show();
        const QByteArray themed =
            "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"40\" height=\"20\">"
            "<style>svg{--bg:#00ff00}@media (prefers-color-scheme:dark){svg{--bg:#0000ff}}.bg{fill:var(--bg)}</style>"
            "<rect class=\"bg\" width=\"40\" height=\"20\"/></svg>";
        QVERIFY(w.openFile(file(QStringLiteral("themed.svg"), themed)));
        ImagePreview* preview = w.currentDocument()->imagePreview();
        QCOMPARE(centre(preview), QColor(0x00, 0xFF, 0x00));
        preview->setBackdrop(ImagePreview::Backdrop::Dark);
        QCOMPARE(centre(preview), QColor(0x00, 0x00, 0xFF));
        preview->setBackdrop(ImagePreview::Backdrop::Light);
        QCOMPARE(centre(preview), QColor(0x00, 0xFF, 0x00));
    }

    void zoom() {
        Window w;
        w.resize(900, 700);
        w.show();
        QVERIFY(w.openFile(file(QStringLiteral("big.png"), png(QSize(3000, 2000), Qt::white))));
        ImagePreview* preview = w.currentDocument()->imagePreview();
        QVERIFY(preview);
        // A large image fits the window.
        QVERIFY(preview->fitsWindow());
        QVERIFY(preview->scale() < 1);
        QCOMPARE(preview->visibleArea().size().toSize(), QSize(3000, 2000));
        preview->actualSize();
        QCOMPARE(preview->scale(), 1.0);
        QVERIFY(!preview->fitsWindow());
        QVERIFY(preview->visibleArea().width() < 3000);
        preview->zoomIn();
        QCOMPARE(preview->scale(), 1.5);
        preview->zoomOut();
        preview->zoomOut();
        QCOMPARE(preview->scale(), 2.0 / 3);
        QVERIFY(w.statusBarWidget()->positionText().endsWith(QStringLiteral("67%")));
        preview->fitToWindow();
        QVERIFY(preview->fitsWindow());

        // A small one is not enlarged past its pixels to fit; an SVG is.
        QVERIFY(w.openFile(file(QStringLiteral("small.png"), png(QSize(16, 16), Qt::black))));
        QCOMPARE(w.currentDocument()->imagePreview()->scale(), 1.0);
        QVERIFY(w.openFile(file(QStringLiteral("small.svg"), svg("#ff0000"))));
        QVERIFY(w.currentDocument()->imagePreview()->scale() > 1);
    }

    void aReloadKeepsTheMode() {
        Window w;
        w.show();
        const QString path = file(QStringLiteral("reload.svg"), svg("#ff0000"));
        QVERIFY(w.openFile(path));
        DocumentTab* tab = w.currentDocument();
        writeFile(path, svg("#0000ff"));
        QCOMPARE(tab->reload(), DocumentTab::LoadResult::Ok);
        QVERIFY(tab->isImagePreview());
        QCOMPARE(centre(tab->imagePreview()), QColor(0x00, 0x00, 0xFF));
        QVERIFY(w.toggleImagePreview());
        QCOMPARE(tab->reload(), DocumentTab::LoadResult::Ok);
        QVERIFY(!tab->isImagePreview());  // in the code it stays in the code
    }

    void otherFilesAreNotImages() {
        Window w;
        w.show();
        QVERIFY(w.openFile(file(QStringLiteral("main.cpp"), "int main() {}\n")));
        QVERIFY(!w.currentDocument()->isImage());
        QVERIFY(!w.toggleImagePreview());
        QVERIFY(!w.currentDocument()->isImagePreview());
    }

    void theSettingOpensThemAsCode() {
        writeFile(settings_, "{ \"imagePreview\": false }\n");
        Window w;
        w.show();
        QVERIFY(w.openFile(file(QStringLiteral("code.svg"), svg("#ff0000"))));
        DocumentTab* tab = w.currentDocument();
        QVERIFY(!tab->isImagePreview());
        QVERIFY(tab->editor()->isVisible());
        QVERIFY(w.toggleImagePreview());  // still there when asked for
        QVERIFY(tab->isImagePreview());
        QVERIFY(w.openFile(file(QStringLiteral("code.png"), png(QSize(4, 4), Qt::red))));
        QVERIFY(w.currentDocument()->isHexView());
        QVERIFY(!w.currentDocument()->isImagePreview());
    }

private:
    QString file(const QString& name, const QByteArray& bytes) {
        const QString path = dir_.filePath(name);
        writeFile(path, bytes);
        return path;
    }

    QTemporaryDir dir_;
    QString settings_;
};

QTEST_MAIN(TestImagePreview)
#include "tst_imagepreview.moc"

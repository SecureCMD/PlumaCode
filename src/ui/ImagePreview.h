// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// IM-01: an image file shown as an image: an SVG drawn as vectors at any zoom, a PNG, JPEG,
// GIF, WebP… as its pixels (one by one when enlarged, so they can be counted). It fits the
// window until it is zoomed; a checkerboard, light or dark backdrop shows the transparency. The
// document stays in the code editor (SVG) or the hex editor underneath: the preview only
// shows its bytes, and follows them as they change.

#pragma once

#include <QByteArray>
#include <QColor>
#include <QImage>
#include <QPoint>
#include <QSize>
#include <QString>
#include <QWidget>

#include <memory>

class QLabel;
class QSvgRenderer;
class QToolButton;

class ImagePreview : public QWidget {
    Q_OBJECT

public:
    enum class Backdrop { Checkerboard, Light, Dark };

    explicit ImagePreview(QWidget* parent = nullptr);
    ~ImagePreview() override;

    // The file extensions the preview shows: svg and svgz, and those of the image formats Qt
    // reads here (png, jpg, gif, webp, bmp, ico…). Lower case, without the dot.
    static bool canShow(const QString& path);

    // Shows `bytes`, a file whose name ends in `suffix` (it chooses SVG or a raster format;
    // the bytes are read as what they are, whatever the name says). Keeps the zoom and the
    // scroll position when the size of the image does not change.
    void setData(const QByteArray& bytes, const QString& suffix);
    // While the bytes are not all here (a large file on a server).
    void setWaiting();
    void clear();

    bool isValid() const;
    // The image's size in pixels (an SVG's own size, or its viewBox's).
    QSize imageSize() const { return size_; }
    // "SVG", "PNG", "JPEG"…; empty if it could not be read.
    QString formatName() const { return format_; }
    // Why it is not shown, if it is not.
    QString error() const { return error_; }
    // 1: one pixel of the image per pixel of the screen.
    double scale() const { return scale_; }
    bool fitsWindow() const { return fit_; }
    // The status bar's text: "24 × 24 pixels — 400%".
    QString summary() const;

    void setScale(double scale);
    void zoomIn();
    void zoomOut();
    void fitToWindow();
    void actualSize();
    void setBackdrop(Backdrop backdrop);
    Backdrop backdrop() const { return backdrop_; }
    // The editor theme's colours, around the image and for the messages.
    void setColors(const QColor& background, const QColor& foreground);

    // Where the image is drawn (drops, the first paint).
    QWidget* canvasViewport() const;

    // The part of the image that is shown, in its own coordinates (tests).
    QRectF visibleArea() const;
    // The image as the preview draws it at 1:1 (tests).
    QImage render() const;

signals:
    // The zoom, the image or what it says changed: the status bar follows.
    void viewChanged();

protected:
    void keyPressEvent(QKeyEvent* event) override;

private:
    class Canvas;
    void updateBar();
    void zoomAround(double scale, QPointF at);
    double fitScale() const;

    Canvas* canvas_ = nullptr;
    QWidget* bar_ = nullptr;
    QToolButton* zoomOut_ = nullptr;
    QToolButton* zoomIn_ = nullptr;
    QToolButton* fitButton_ = nullptr;
    QToolButton* actual_ = nullptr;
    QToolButton* backdropButton_ = nullptr;
    QLabel* zoomLabel_ = nullptr;
    QLabel* info_ = nullptr;

    QByteArray data_;  // as given to setData()
    QString suffix_;
    std::unique_ptr<QSvgRenderer> svg_;
    QImage image_;
    QSize size_;
    QString format_;
    QString error_;
    qint64 bytes_ = 0;
    bool waiting_ = false;
    double scale_ = 1.0;
    bool fit_ = true;
    Backdrop backdrop_ = Backdrop::Checkerboard;
    QColor background_ = Qt::white;
    QColor foreground_ = Qt::black;
};

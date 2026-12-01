// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// HX-31: the bytes as an image, a tab of the hex editor's side panel: each byte a grey pixel, or
// three or four bytes an RGB or RGBA one, or each bit a black or white one, in rows of a width
// you choose, from an offset on. Tables, bitmaps without a header and code stand out by eye. A
// click goes to the byte; the caret is framed in the image.

#pragma once

#include <QImage>
#include <QTimer>
#include <QWidget>

class HexView;
class QComboBox;
class QLabel;
class QScrollArea;
class QSpinBox;

class HexPicture : public QWidget {
    Q_OBJECT

public:
    enum class Mode { Grey, Rgb, Rgba, Bits };

    explicit HexPicture(HexView* view, QWidget* parent = nullptr);

    void setMode(Mode mode);
    Mode mode() const;
    void setImageWidth(int pixels);
    int imageWidth() const;
    void setZoom(int zoom);
    // Where the image starts; the caret's row by default.
    void setStart(qint64 offset);
    qint64 start() const { return start_; }
    // Draws it again now, instead of after the pause that follows a change.
    void refresh();
    const QImage& image() const { return image_; }
    // The byte of a pixel of the image (not of the widget); -1 outside the bytes.
    qint64 offsetAt(int x, int y) const;
    QWidget* canvas() const { return canvas_; }

    // How many bytes a pixel takes (a bit, 1/8, counts as 1 for the stride: see offsetAt).
    static int bytesPerPixel(Mode mode);

private:
    void schedule();
    void canvasPress(QPoint at);

    HexView* view_ = nullptr;
    QComboBox* mode_ = nullptr;
    QSpinBox* width_ = nullptr;
    QSpinBox* zoom_ = nullptr;
    QLabel* info_ = nullptr;
    QScrollArea* scroll_ = nullptr;
    QWidget* canvas_ = nullptr;
    QImage image_;
    qint64 start_ = 0;
    QTimer timer_;

    friend class HexPictureCanvas;
};

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/HexPicture.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QVBoxLayout>

#include "ui/HexView.h"

namespace {

// At most this many pixels: 2048 × 2048 (16 MB of RGBA).
constexpr qint64 kMaxPixels = qint64(2048) * 2048;

}  // namespace

class HexPictureCanvas : public QWidget {
public:
    explicit HexPictureCanvas(HexPicture* picture) : QWidget(picture), picture_(picture) {
        setCursor(Qt::CrossCursor);
        setAttribute(Qt::WA_OpaquePaintEvent);
    }

    int zoom = 2;

    QSize sizeHint() const override { return picture_->image_.size() * zoom; }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.fillRect(rect(), palette().color(QPalette::Window));
        if (picture_->image_.isNull()) return;
        p.drawImage(QRect(QPoint(0, 0), picture_->image_.size() * zoom), picture_->image_);
        // The caret's pixel, framed.
        const qint64 caret = picture_->view_->caret() - picture_->start_;
        const int per = HexPicture::bytesPerPixel(picture_->mode());
        const int w = picture_->image_.width();
        if (caret >= 0 && w > 0) {
            const qint64 pixel = picture_->mode() == HexPicture::Mode::Bits ? caret * 8 : caret / per;
            const int x = int(pixel % w);
            const int y = int(pixel / w);
            if (y < picture_->image_.height()) {
                const int span = picture_->mode() == HexPicture::Mode::Bits ? 8 : 1;
                p.setPen(QPen(Qt::red, 1));
                p.setBrush(Qt::NoBrush);
                p.drawRect(x * zoom - 1, y * zoom - 1, std::min(span, w - x) * zoom + 1, zoom + 1);
            }
        }
    }
    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton) picture_->canvasPress(pixelAt(event->position().toPoint()));
    }
    void mouseMoveEvent(QMouseEvent* event) override {
        if (event->buttons() & Qt::LeftButton) picture_->canvasPress(pixelAt(event->position().toPoint()));
    }

private:
    // QPoint's division rounds: the pixel under a point is a floor.
    QPoint pixelAt(QPoint p) const {
        const int z = std::max(1, zoom);
        return {p.x() / z, p.y() / z};
    }
    HexPicture* picture_;
};

HexPicture::HexPicture(HexView* view, QWidget* parent) : QWidget(parent), view_(view) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 4, 4, 4);
    auto* row = new QHBoxLayout;
    mode_ = new QComboBox(this);
    mode_->setObjectName(QStringLiteral("hexPictureMode"));
    mode_->setAccessibleName(tr("Pixels"));
    mode_->addItem(tr("Grey, 1 byte"), int(Mode::Grey));
    mode_->addItem(tr("RGB, 3 bytes"), int(Mode::Rgb));
    mode_->addItem(tr("RGBA, 4 bytes"), int(Mode::Rgba));
    mode_->addItem(tr("1 bit"), int(Mode::Bits));
    row->addWidget(mode_);
    width_ = new QSpinBox(this);
    width_->setObjectName(QStringLiteral("hexPictureWidth"));
    width_->setAccessibleName(tr("Width"));
    width_->setRange(1, 2048);
    width_->setValue(128);
    width_->setSuffix(tr(" px"));
    row->addWidget(width_);
    zoom_ = new QSpinBox(this);
    zoom_->setAccessibleName(tr("Zoom"));
    zoom_->setRange(1, 16);
    zoom_->setValue(2);
    zoom_->setPrefix(QStringLiteral("×"));
    row->addWidget(zoom_);
    auto* fromCaret = new QPushButton(tr("From the Caret"), this);
    fromCaret->setToolTip(tr("Start the image at the caret (or the selection)."));
    row->addWidget(fromCaret);
    row->addStretch(1);
    layout->addLayout(row);
    scroll_ = new QScrollArea(this);
    auto* canvas = new HexPictureCanvas(this);
    canvas_ = canvas;
    scroll_->setWidget(canvas);
    scroll_->setWidgetResizable(false);
    layout->addWidget(scroll_, 1);
    info_ = new QLabel(this);
    info_->setWordWrap(true);
    layout->addWidget(info_);

    timer_.setSingleShot(true);
    timer_.setInterval(250);
    connect(&timer_, &QTimer::timeout, this, &HexPicture::refresh);
    connect(mode_, &QComboBox::currentIndexChanged, this, &HexPicture::refresh);
    connect(width_, &QSpinBox::valueChanged, this, &HexPicture::schedule);
    connect(zoom_, &QSpinBox::valueChanged, this, [canvas](int z) {
        canvas->zoom = z;
        canvas->resize(canvas->sizeHint());
        canvas->update();
    });
    connect(fromCaret, &QPushButton::clicked, this, [this] {
        const auto [s, e] = view_->selection();
        setStart(e > s ? s : view_->caret());
    });
    connect(view_, &HexView::contentChanged, this, &HexPicture::schedule);
    connect(view_, &HexView::bufferReset, this, [this] {
        start_ = 0;
        schedule();
    });
    connect(view_, &HexView::bufferCompleted, this, &HexPicture::schedule);
    connect(view_, &HexView::caretMoved, canvas, qOverload<>(&QWidget::update));
}

int HexPicture::bytesPerPixel(Mode mode) {
    switch (mode) {
    case Mode::Grey: return 1;
    case Mode::Rgb: return 3;
    case Mode::Rgba: return 4;
    case Mode::Bits: return 1;
    }
    return 1;
}

void HexPicture::setMode(Mode mode) {
    mode_->setCurrentIndex(mode_->findData(int(mode)));
}

HexPicture::Mode HexPicture::mode() const {
    return Mode(mode_->currentData().toInt());
}

void HexPicture::setImageWidth(int pixels) {
    width_->setValue(pixels);
    refresh();
}

int HexPicture::imageWidth() const {
    return width_->value();
}

void HexPicture::setZoom(int zoom) {
    zoom_->setValue(zoom);
}

void HexPicture::setStart(qint64 offset) {
    start_ = std::clamp<qint64>(offset, 0, view_->buffer().size());
    refresh();
}

void HexPicture::schedule() {
    if (isVisible()) timer_.start();
}

void HexPicture::refresh() {
    timer_.stop();
    const Mode m = mode();
    const int w = width_->value();
    const qint64 size = view_->buffer().size();
    start_ = std::clamp<qint64>(start_, 0, size);
    const qint64 available = size - start_;
    // Pixels in the bytes from start_, up to the limit.
    const qint64 pixels = std::min(kMaxPixels, m == Mode::Bits ? available * 8 : available / bytesPerPixel(m));
    const int h = int((pixels + w - 1) / w);
    if (pixels <= 0 || h <= 0) {
        image_ = QImage();
    } else {
        const qint64 used = m == Mode::Bits ? (pixels + 7) / 8 : pixels * bytesPerPixel(m);
        const QByteArray bytes = view_->buffer().read(start_, used);
        image_ = QImage(w, h, m == Mode::Rgba ? QImage::Format_ARGB32 : QImage::Format_RGB32);
        image_.fill(palette().color(QPalette::Window));
        const auto* b = reinterpret_cast<const uchar*>(bytes.constData());
        for (qint64 i = 0; i < pixels; ++i) {
            const int x = int(i % w);
            const int y = int(i / w);
            QRgb c = 0;
            switch (m) {
            case Mode::Grey: c = qRgb(b[i], b[i], b[i]); break;
            case Mode::Rgb: c = qRgb(b[3 * i], b[3 * i + 1], b[3 * i + 2]); break;
            case Mode::Rgba: c = qRgba(b[4 * i], b[4 * i + 1], b[4 * i + 2], b[4 * i + 3]); break;
            case Mode::Bits: c = (b[i / 8] & (0x80 >> (i % 8))) ? qRgb(255, 255, 255) : qRgb(0, 0, 0); break;
            }
            image_.setPixel(x, y, c);
        }
    }
    auto* canvas = static_cast<HexPictureCanvas*>(canvas_);
    canvas->zoom = zoom_->value();
    canvas->resize(canvas->sizeHint());
    canvas->update();
    const qint64 shown = image_.isNull() ? 0 : (m == Mode::Bits ? (pixels + 7) / 8 : pixels * bytesPerPixel(m));
    info_->setText(image_.isNull() ? tr("No bytes from 0x%1.").arg(view_->offsetText(start_))
                                   : tr("From 0x%1, %2 bytes, %3×%4 pixels.")
                                         .arg(view_->offsetText(start_), QLocale().toString(shown))
                                         .arg(image_.width())
                                         .arg(image_.height()) +
                                         (shown < available ? QLatin1Char(' ') + tr("The rest does not fit; From the Caret starts further on.") : QString()));
}

qint64 HexPicture::offsetAt(int x, int y) const {
    if (image_.isNull() || x < 0 || y < 0 || x >= image_.width() || y >= image_.height()) return -1;
    const qint64 pixel = qint64(y) * image_.width() + x;
    const qint64 offset = start_ + (mode() == Mode::Bits ? pixel / 8 : pixel * bytesPerPixel(mode()));
    return offset < view_->buffer().size() ? offset : -1;
}

void HexPicture::canvasPress(QPoint at) {
    const qint64 offset = offsetAt(at.x(), at.y());
    if (offset < 0) return;
    if (mode() == Mode::Rgb || mode() == Mode::Rgba) view_->select(offset, offset + bytesPerPixel(mode()));
    else view_->setCaret(offset);
}

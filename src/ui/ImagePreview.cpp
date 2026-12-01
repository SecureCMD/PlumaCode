// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/ImagePreview.h"

#include <QAbstractScrollArea>
#include <QBuffer>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QImageReader>
#include <QKeyEvent>
#include <QLabel>
#include <QLocale>
#include <QMouseEvent>
#include <QNativeGestureEvent>
#include <QPainter>
#include <QScrollBar>
#include <QSvgRenderer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>

#include "core/SvgCss.h"

#include <algorithm>
#include <cmath>

namespace {

constexpr double kMinScale = 1.0 / 64;
constexpr double kMaxScale = 64;
constexpr int kMargin = 16;  // around the image when it fits the window
constexpr int kCell = 8;     // the checkerboard's squares, in screen pixels

// The zoom steps: 1/64 … 1/2, 2/3, 1, 1.5, 2, 3, 4 … 64.
const QList<double>& steps() {
    static const QList<double> list = [] {
        QList<double> l;
        for (double s = kMinScale; s < 0.5; s *= 2) l.append(s);
        l << 0.5 << 2.0 / 3 << 1 << 1.5 << 2 << 3;
        for (double s = 4; s <= kMaxScale; s *= 2) {
            l.append(s);
            if (s * 1.5 < kMaxScale) l.append(s * 1.5);
        }
        std::sort(l.begin(), l.end());
        return l;
    }();
    return list;
}

QString percent(double scale) {
    const double p = scale * 100;
    return p >= 10 || p == std::round(p) ? QStringLiteral("%1%").arg(std::lround(p)) : QStringLiteral("%1%").arg(p, 0, 'f', 1);
}

QToolButton* barButton(QWidget* parent, const QString& text, const QString& tip) {
    auto* b = new QToolButton(parent);
    b->setText(text);
    b->setToolTip(tip);
    b->setAccessibleName(tip);
    b->setAutoRaise(true);
    b->setFocusPolicy(Qt::NoFocus);
    return b;
}

}  // namespace

// The image itself, with scroll bars when it does not fit.
class ImagePreview::Canvas : public QAbstractScrollArea {
public:
    explicit Canvas(ImagePreview* preview) : QAbstractScrollArea(preview), preview_(preview) {
        setFrameShape(QFrame::NoFrame);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        viewport()->setCursor(Qt::OpenHandCursor);
        setFocusPolicy(Qt::StrongFocus);
    }

    QSizeF content() const { return QSizeF(preview_->size_) * preview_->scale_; }

    // Where the image's top left corner is in the viewport.
    QPointF origin() const {
        const QSizeF c = content();
        const QSize v = viewport()->size();
        const double x = c.width() <= v.width() ? (v.width() - c.width()) / 2 : -horizontalScrollBar()->value();
        const double y = c.height() <= v.height() ? (v.height() - c.height()) / 2 : -verticalScrollBar()->value();
        return {std::round(x), std::round(y)};
    }

    void updateRanges() {
        const QSizeF c = content();
        const QSize v = viewport()->size();
        horizontalScrollBar()->setRange(0, std::max(0, int(std::ceil(c.width())) - v.width()));
        verticalScrollBar()->setRange(0, std::max(0, int(std::ceil(c.height())) - v.height()));
        horizontalScrollBar()->setPageStep(v.width());
        verticalScrollBar()->setPageStep(v.height());
        horizontalScrollBar()->setSingleStep(20);
        verticalScrollBar()->setSingleStep(20);
        viewport()->update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(viewport());
        p.fillRect(viewport()->rect(), preview_->background_);
        if (!preview_->isValid()) {
            QString text;
            if (preview_->waiting_) text = ImagePreview::tr("Reading the image…");
            else if (!preview_->error_.isEmpty()) text = preview_->error_;
            if (text.isEmpty()) return;
            p.setPen(preview_->foreground_);
            p.drawText(viewport()->rect().adjusted(kMargin, kMargin, -kMargin, -kMargin), Qt::AlignCenter | Qt::TextWordWrap, text);
            return;
        }
        const QRectF target(origin(), content());
        // The backdrop, behind the transparent parts.
        switch (preview_->backdrop_) {
        case Backdrop::Checkerboard: {
            p.save();
            p.setClipRect(target);
            p.fillRect(target, QColor(0xFF, 0xFF, 0xFF));
            const QColor dark(0xCC, 0xCC, 0xCC);
            const int x0 = int(std::floor(target.left())), y0 = int(std::floor(target.top()));
            const QRect visible = target.toAlignedRect().intersected(viewport()->rect());
            for (int y = visible.top() - (visible.top() - y0) % kCell; y <= visible.bottom(); y += kCell)
                for (int x = visible.left() - (visible.left() - x0) % kCell; x <= visible.right(); x += kCell)
                    if ((((x - x0) / kCell) + ((y - y0) / kCell)) % 2) p.fillRect(x, y, kCell, kCell, dark);
            p.restore();
            break;
        }
        case Backdrop::Light: p.fillRect(target, QColor(0xFF, 0xFF, 0xFF)); break;
        case Backdrop::Dark: p.fillRect(target, QColor(0x1E, 0x1E, 0x1E)); break;
        }
        if (preview_->svg_) {
            preview_->svg_->render(&p, target);
        } else {
            // Enlarged, the pixels stay squares; reduced, they are blended.
            p.setRenderHint(QPainter::SmoothPixmapTransform, preview_->scale_ < 1);
            p.drawImage(target, preview_->image_);
        }
    }

    void resizeEvent(QResizeEvent* event) override {
        QAbstractScrollArea::resizeEvent(event);
        if (preview_->fit_ && preview_->isValid()) {
            preview_->scale_ = preview_->fitScale();
            preview_->updateBar();
            emit preview_->viewChanged();
        }
        updateRanges();
    }

    void scrollContentsBy(int, int) override { viewport()->update(); }

    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() != Qt::LeftButton) return QAbstractScrollArea::mousePressEvent(event);
        dragFrom_ = event->position().toPoint();
        dragging_ = true;
        viewport()->setCursor(Qt::ClosedHandCursor);
    }
    void mouseMoveEvent(QMouseEvent* event) override {
        if (!dragging_) return QAbstractScrollArea::mouseMoveEvent(event);
        const QPoint delta = event->position().toPoint() - dragFrom_;
        dragFrom_ = event->position().toPoint();
        horizontalScrollBar()->setValue(horizontalScrollBar()->value() - delta.x());
        verticalScrollBar()->setValue(verticalScrollBar()->value() - delta.y());
    }
    void mouseReleaseEvent(QMouseEvent* event) override {
        if (!dragging_) return QAbstractScrollArea::mouseReleaseEvent(event);
        dragging_ = false;
        viewport()->setCursor(Qt::OpenHandCursor);
    }
    void mouseDoubleClickEvent(QMouseEvent* event) override {
        // A double click: 100% there, or back to fitting the window.
        if (event->button() != Qt::LeftButton) return;
        if (preview_->fit_ && preview_->scale_ != 1) preview_->zoomAround(1, event->position());
        else preview_->fitToWindow();
    }

    void wheelEvent(QWheelEvent* event) override {
        // Cmd (macOS) or Ctrl + wheel zooms where the pointer is; the wheel alone scrolls.
        if (event->modifiers() & (Qt::ControlModifier | Qt::MetaModifier)) {
            const int delta = event->angleDelta().y();
            if (delta == 0) return;
            const double factor = std::pow(1.0015, delta);
            preview_->zoomAround(preview_->scale_ * factor, event->position());
            event->accept();
            return;
        }
        QAbstractScrollArea::wheelEvent(event);
    }

    bool viewportEvent(QEvent* event) override {
        if (event->type() == QEvent::NativeGesture) {
            auto* gesture = static_cast<QNativeGestureEvent*>(event);
            if (gesture->gestureType() == Qt::ZoomNativeGesture) {
                preview_->zoomAround(preview_->scale_ * (1 + gesture->value()), gesture->position());
                return true;
            }
            if (gesture->gestureType() == Qt::SmartZoomNativeGesture) {
                if (preview_->fit_) preview_->zoomAround(1, gesture->position());
                else preview_->fitToWindow();
                return true;
            }
        }
        return QAbstractScrollArea::viewportEvent(event);
    }

private:
    ImagePreview* preview_;
    QPoint dragFrom_;
    bool dragging_ = false;
};

ImagePreview::ImagePreview(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    bar_ = new QWidget(this);
    auto* row = new QHBoxLayout(bar_);
    row->setContentsMargins(6, 2, 6, 2);
    row->setSpacing(2);
    zoomOut_ = barButton(bar_, QStringLiteral("−"), tr("Zoom Out"));
    zoomLabel_ = new QLabel(bar_);
    zoomLabel_->setMinimumWidth(zoomLabel_->fontMetrics().horizontalAdvance(QStringLiteral("6400%")) + 8);
    zoomLabel_->setAlignment(Qt::AlignCenter);
    zoomIn_ = barButton(bar_, QStringLiteral("+"), tr("Zoom In"));
    fitButton_ = barButton(bar_, tr("Fit"), tr("Fit in Window"));
    fitButton_->setCheckable(true);
    actual_ = barButton(bar_, QStringLiteral("1:1"), tr("Actual Size"));
    backdropButton_ = barButton(bar_, QString(), tr("Background"));
    info_ = new QLabel(bar_);
    info_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    row->addWidget(zoomOut_);
    row->addWidget(zoomLabel_);
    row->addWidget(zoomIn_);
    row->addSpacing(6);
    row->addWidget(fitButton_);
    row->addWidget(actual_);
    row->addSpacing(6);
    row->addWidget(backdropButton_);
    row->addStretch(1);
    row->addWidget(info_);
    layout->addWidget(bar_);

    canvas_ = new Canvas(this);
    layout->addWidget(canvas_, 1);
    setFocusProxy(canvas_);

    connect(zoomOut_, &QToolButton::clicked, this, &ImagePreview::zoomOut);
    connect(zoomIn_, &QToolButton::clicked, this, &ImagePreview::zoomIn);
    connect(fitButton_, &QToolButton::clicked, this, &ImagePreview::fitToWindow);
    connect(actual_, &QToolButton::clicked, this, &ImagePreview::actualSize);
    connect(backdropButton_, &QToolButton::clicked, this, [this] {
        setBackdrop(Backdrop((int(backdrop_) + 1) % 3));
    });
    updateBar();
}

ImagePreview::~ImagePreview() = default;

bool ImagePreview::canShow(const QString& path) {
    const QByteArray suffix = QFileInfo(path).suffix().toLower().toLatin1();
    if (suffix.isEmpty()) return false;
    if (suffix == "svg" || suffix == "svgz") return true;
    // Text formats Qt also reads as images are text first.
    if (suffix == "xpm" || suffix == "xbm" || suffix == "pbm" || suffix == "pgm" || suffix == "ppm") return false;
    static const QList<QByteArray> formats = QImageReader::supportedImageFormats();
    return formats.contains(suffix);
}

void ImagePreview::setData(const QByteArray& bytes, const QString& suffix) {
    data_ = bytes;
    suffix_ = suffix;
    const QSize before = size_;
    const bool wasValid = isValid();
    svg_.reset();
    image_ = QImage();
    size_ = {};
    format_.clear();
    error_.clear();
    waiting_ = false;
    bytes_ = bytes.size();

    const QString s = suffix.toLower();
    const bool looksSvg = s == u"svg" || s == u"svgz" ||
                          (bytes.left(512).contains("<svg") && !bytes.startsWith("\x89PNG"));
    if (looksSvg) {
        auto renderer = std::make_unique<QSvgRenderer>();
        renderer->setAspectRatioMode(Qt::KeepAspectRatio);
        // MD-19: custom properties and light/dark styles, which Qt does not read; the dark
        // ones on the dark backdrop.
        if (renderer->load(plumacode::svgcss::resolve(bytes, backdrop_ == Backdrop::Dark)) && renderer->isValid()) {
            QSize own = renderer->defaultSize();
            if (own.isEmpty()) own = renderer->viewBoxF().size().toSize();
            if (own.isEmpty()) own = QSize(512, 512);
            size_ = own;
            format_ = QStringLiteral("SVG");
            svg_ = std::move(renderer);
        } else {
            error_ = bytes.trimmed().isEmpty() ? tr("The SVG file is empty.")
                                               : tr("This SVG cannot be drawn: it has errors. Show the code (View → Toggle "
                                                    "Image Preview) to fix them.");
        }
    } else {
        QBuffer buffer;
        buffer.setData(bytes);
        buffer.open(QIODevice::ReadOnly);
        QImageReader reader(&buffer);
        reader.setAutoTransform(true);  // a photo's orientation (EXIF)
        const QByteArray format = reader.format();
        QImage image = reader.read();
        if (image.isNull()) {
            error_ = bytes.isEmpty() ? tr("The file is empty.") : tr("The image cannot be read: %1.").arg(reader.errorString());
        } else {
            image_ = std::move(image);
            size_ = image_.size();
            format_ = QString::fromLatin1(format).toUpper();
            if (format_ == u"JPG") format_ = QStringLiteral("JPEG");
        }
    }

    if (isValid()) {
        // Another image fits the window again; the same one, changed, keeps its zoom.
        if (!wasValid || size_ != before) fit_ = true;
        if (fit_) scale_ = fitScale();
    }
    canvas_->updateRanges();
    updateBar();
    emit viewChanged();
}

void ImagePreview::setWaiting() {
    clear();
    waiting_ = true;
    canvas_->viewport()->update();
}

void ImagePreview::clear() {
    svg_.reset();
    image_ = QImage();
    data_.clear();
    suffix_.clear();
    size_ = {};
    format_.clear();
    error_.clear();
    bytes_ = 0;
    waiting_ = false;
    fit_ = true;
    canvas_->updateRanges();
    updateBar();
}

QWidget* ImagePreview::canvasViewport() const {
    return canvas_->viewport();
}

bool ImagePreview::isValid() const {
    return svg_ != nullptr || !image_.isNull();
}

double ImagePreview::fitScale() const {
    if (size_.isEmpty()) return 1;
    const QSize v = canvas_->viewport()->size() - QSize(2 * kMargin, 2 * kMargin);
    if (v.width() <= 0 || v.height() <= 0) return 1;
    double s = std::min(double(v.width()) / size_.width(), double(v.height()) / size_.height());
    // A raster image is not enlarged past its pixels to fit; an SVG is drawn as large as fits.
    if (!svg_) s = std::min(s, 1.0);
    return std::clamp(s, kMinScale, kMaxScale);
}

void ImagePreview::setScale(double scale) {
    zoomAround(scale, QPointF(canvas_->viewport()->width() / 2.0, canvas_->viewport()->height() / 2.0));
}

void ImagePreview::zoomAround(double scale, QPointF at) {
    scale = std::clamp(scale, kMinScale, kMaxScale);
    if (!isValid()) return;
    // The point of the image under `at` stays there.
    const QPointF origin = canvas_->origin();
    const QPointF point = (at - origin) / scale_;
    fit_ = false;
    scale_ = scale;
    canvas_->updateRanges();
    canvas_->horizontalScrollBar()->setValue(int(std::round(point.x() * scale_ - at.x())));
    canvas_->verticalScrollBar()->setValue(int(std::round(point.y() * scale_ - at.y())));
    updateBar();
    emit viewChanged();
}

void ImagePreview::zoomIn() {
    for (double s : steps())
        if (s > scale_ * 1.0001) return setScale(s);
}

void ImagePreview::zoomOut() {
    const QList<double>& list = steps();
    for (auto it = list.crbegin(); it != list.crend(); ++it)
        if (*it < scale_ / 1.0001) return setScale(*it);
}

void ImagePreview::fitToWindow() {
    if (!isValid()) return;
    setScale(fitScale());
    fit_ = true;
    updateBar();
    emit viewChanged();
}

void ImagePreview::actualSize() {
    setScale(1);
}

void ImagePreview::setBackdrop(Backdrop backdrop) {
    const bool redraw = svg_ && plumacode::svgcss::dependsOnAppearance(data_) &&
                        (backdrop == Backdrop::Dark) != (backdrop_ == Backdrop::Dark);
    backdrop_ = backdrop;
    if (redraw) setData(data_, suffix_);
    updateBar();
    canvas_->viewport()->update();
}

void ImagePreview::setColors(const QColor& background, const QColor& foreground) {
    background_ = background;
    foreground_ = foreground;
    QPalette p = bar_->palette();
    p.setColor(QPalette::Window, background.darker(background.lightness() < 60 ? 70 : 104));
    p.setColor(QPalette::WindowText, foreground);
    p.setColor(QPalette::ButtonText, foreground);
    bar_->setAutoFillBackground(true);
    bar_->setPalette(p);
    canvas_->viewport()->update();
}

QString ImagePreview::summary() const {
    if (!isValid()) return waiting_ ? tr("Reading the image…") : tr("Image not shown");
    return tr("%1 × %2 pixels — %3").arg(size_.width()).arg(size_.height()).arg(percent(scale_));
}

QRectF ImagePreview::visibleArea() const {
    if (!isValid()) return {};
    const QRectF shown = QRectF(canvas_->origin(), canvas_->content()).intersected(QRectF(canvas_->viewport()->rect()));
    return QRectF((shown.topLeft() - canvas_->origin()) / scale_, shown.size() / scale_);
}

QImage ImagePreview::render() const {
    if (!isValid()) return {};
    if (!svg_) return image_;
    QImage out(size_, QImage::Format_ARGB32_Premultiplied);
    out.fill(Qt::transparent);
    QPainter p(&out);
    svg_->render(&p, QRectF(QPointF(0, 0), QSizeF(size_)));
    return out;
}

void ImagePreview::updateBar() {
    const bool valid = isValid();
    for (QWidget* w : {static_cast<QWidget*>(zoomOut_), static_cast<QWidget*>(zoomIn_), static_cast<QWidget*>(fitButton_),
                       static_cast<QWidget*>(actual_), static_cast<QWidget*>(backdropButton_)})
        w->setEnabled(valid);
    zoomLabel_->setText(valid ? percent(scale_) : QString());
    fitButton_->setChecked(valid && fit_);
    switch (backdrop_) {
    case Backdrop::Checkerboard: backdropButton_->setText(tr("Checkerboard")); break;
    case Backdrop::Light: backdropButton_->setText(tr("Light")); break;
    case Backdrop::Dark: backdropButton_->setText(tr("Dark")); break;
    }
    if (!valid) {
        info_->clear();
        return;
    }
    const QString size = QLocale().formattedDataSize(bytes_, 1, QLocale::DataSizeTraditionalFormat);
    info_->setText(tr("%1 — %2 × %3 — %4").arg(format_).arg(size_.width()).arg(size_.height()).arg(size));
}

void ImagePreview::keyPressEvent(QKeyEvent* event) {
    // + and − zoom, 0 fits the window, 1 is the actual size.
    switch (event->key()) {
    case Qt::Key_Plus:
    case Qt::Key_Equal: zoomIn(); return;
    case Qt::Key_Minus: zoomOut(); return;
    case Qt::Key_0: fitToWindow(); return;
    case Qt::Key_1: actualSize(); return;
    default: QWidget::keyPressEvent(event);
    }
}

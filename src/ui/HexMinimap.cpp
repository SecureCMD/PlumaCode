// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/HexMinimap.h"

#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>

#include "core/HexTools.h"
#include "ui/HexView.h"

HexMinimap::HexMinimap(HexView* view, QWidget* parent) : QWidget(parent), view_(view) {
    setObjectName(QStringLiteral("hexMinimap"));
    setToolTip(tr("Entropy of the whole file: dark where a byte repeats, green for text and code, red for compressed or "
                  "encrypted data. Click to go there."));
    setCursor(Qt::PointingHandCursor);
    setFixedWidth(14);
    // After a pause in typing, not on every key.
    timer_.setSingleShot(true);
    timer_.setInterval(400);
    connect(&timer_, &QTimer::timeout, this, &HexMinimap::refresh);
    connect(view_, &HexView::contentChanged, &timer_, qOverload<>(&QTimer::start));
    connect(view_, &HexView::bufferReset, &timer_, qOverload<>(&QTimer::start));
    connect(view_, &HexView::bufferCompleted, &timer_, qOverload<>(&QTimer::start));
    connect(view_->verticalScrollBar(), &QScrollBar::valueChanged, this, qOverload<>(&QWidget::update));
    connect(view_->verticalScrollBar(), &QScrollBar::rangeChanged, this, qOverload<>(&QWidget::update));
}

QSize HexMinimap::sizeHint() const {
    return {14, 100};
}

QColor HexMinimap::colour(double entropy) {
    // 0 → dark blue, 4 → green, 6 → yellow, 8 → red.
    const double t = std::clamp(entropy / 8.0, 0.0, 1.0);
    const float hue = float(t < 0.5 ? 0.66 - t * 0.66 : 0.33 - (t - 0.5) * 0.66);
    return QColor::fromHsvF(std::max(0.0f, hue), 0.75f, float(0.35 + 0.6 * t));
}

void HexMinimap::refresh() {
    timer_.stop();
    // HX-21: a file on a server read as shown: mapping it would read all of it.
    if (view_->buffer().isComplete()) entropies_ = plumacode::hextools::entropyMap(view_->buffer(), std::max(1, height()));
    else entropies_.clear();
    update();
}

void HexMinimap::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    timer_.start();
}

void HexMinimap::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), palette().window());
    const int h = height();
    if (!entropies_.empty()) {
        for (int y = 0; y < h; ++y) {
            const size_t i = std::min(entropies_.size() - 1, size_t(qint64(y) * qint64(entropies_.size()) / h));
            p.fillRect(QRect(1, y, width() - 2, 1), colour(entropies_[i]));
        }
    }
    // Where the view is.
    const QScrollBar* bar = view_->verticalScrollBar();
    const double rows = double(bar->maximum() + bar->pageStep());
    if (rows > 0) {
        const int top = int(bar->value() / rows * h);
        const int bottom = int((bar->value() + bar->pageStep()) / rows * h);
        p.setPen(QPen(palette().color(QPalette::Highlight), 2));
        p.setBrush(Qt::NoBrush);
        p.drawRect(QRect(1, top, width() - 2, std::max(3, bottom - top)).adjusted(0, 0, -1, -1));
    }
}

void HexMinimap::scrollTo(int y) {
    QScrollBar* bar = view_->verticalScrollBar();
    const double rows = double(bar->maximum() + bar->pageStep());
    const int row = int(std::clamp(y, 0, height()) / double(std::max(1, height())) * rows);
    bar->setValue(row - bar->pageStep() / 2);
}

void HexMinimap::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) scrollTo(int(event->position().y()));
}

void HexMinimap::mouseMoveEvent(QMouseEvent* event) {
    if (event->buttons() & Qt::LeftButton) scrollTo(int(event->position().y()));
}

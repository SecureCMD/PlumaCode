// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// HX-20: a strip beside the hex view with the whole file's entropy, from dark (the same byte
// over and over, as zeros) through green (text, code) to red (compressed or encrypted data),
// and a frame where the view is. A click or a drag there scrolls the view.

#pragma once

#include <QTimer>
#include <QWidget>

#include <vector>

class HexView;

class HexMinimap : public QWidget {
    Q_OBJECT

public:
    explicit HexMinimap(HexView* view, QWidget* parent = nullptr);

    QSize sizeHint() const override;
    // The entropy of each pixel row, as last computed (tests).
    const std::vector<double>& entropies() const { return entropies_; }
    // Computes it again now, instead of after the pause that follows a change.
    void refresh();
    // The colour for an entropy of 0 to 8 bits per byte.
    static QColor colour(double entropy);

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;

private:
    void scrollTo(int y);

    HexView* view_ = nullptr;
    std::vector<double> entropies_;
    QTimer timer_;
};

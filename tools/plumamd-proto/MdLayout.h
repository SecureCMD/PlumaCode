// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD
//
// Phase-0 prototype of the live-preview layout (see design decision 002).
//
// The QTextDocument holds the raw Markdown text, one QTextBlock per line. This layout decides
// how each block is drawn: per-span fonts, syntax markers hidden outside the active block,
// variable line heights, and replaced content (images, tables, checkboxes).

#pragma once

#include <QAbstractTextDocumentLayout>
#include <QColor>
#include <QFont>
#include <QHash>
#include <QImage>
#include <QTextLayout>
#include <QVector>

#include "MdLineParser.h"

class QPalette;

namespace proto {

class MdLayout : public QAbstractTextDocumentLayout {
    Q_OBJECT

public:
    explicit MdLayout(QTextDocument* document);

    // QAbstractTextDocumentLayout
    void draw(QPainter* painter, const PaintContext& context) override;
    int hitTest(const QPointF& point, Qt::HitTestAccuracy accuracy) const override;
    int pageCount() const override { return 1; }
    QSizeF documentSize() const override { return size_; }
    QRectF frameBoundingRect(QTextFrame* frame) const override;
    QRectF blockBoundingRect(const QTextBlock& block) const override;

    void setViewportWidth(qreal width);
    // Character range touched by the cursor/selection; markers are shown in these blocks.
    void setActiveRange(int from, int to);
    void setSourceMode(bool on);
    bool sourceMode() const { return source_; }
    void setBaseDirectory(const QString& dir) { baseDir_ = dir; }
    void setFonts(const QFont& text, const QFont& mono);
    void setColors(const QPalette& palette);

    // Block number of the task checkbox at `point` (document coordinates), or -1.
    int taskBlockAt(const QPointF& point) const;
    const LineInfo* lineInfo(int blockNumber) const;
    qint64 lastLayoutMicros() const { return lastLayoutUs_; }

protected:
    void documentChanged(int from, int charsRemoved, int charsAdded) override;

private:
    struct Block {
        qreal y = 0;
        qreal textHeight = 0;
        qreal imageHeight = 0;
        qreal imageWidth = 0;
        bool hidden = false;  // folded into a rendered table
        int table = -1;
        QRectF checkbox;      // document coordinates
        LineInfo info;
        qreal height() const { return textHeight + imageHeight; }
    };
    struct Table {
        int first = 0;
        int last = 0;
        QList<QStringList> rows;  // header first, separator excluded
        QList<qreal> columnWidths;
        qreal rowHeight = 0;
        qreal height = 0;
    };

    void relayout();
    void notifyChanged();
    bool isActive(const QTextBlock& block) const;
    bool tableActive(int table) const;
    QList<QTextLayout::FormatRange> formatsFor(const LineInfo& info, bool active) const;
    QTextCharFormat charFormat(const LineInfo& info, quint8 role, bool active) const;
    void measureTable(Table& table) const;
    void drawTable(QPainter* painter, const Table& table, qreal y) const;
    void drawCheckbox(QPainter* painter, const QRectF& rect, bool checked) const;
    const QImage* image(const QString& path) const;
    qreal contentLeft() const;
    qreal contentWidth() const;

    QVector<Block> blocks_;
    QVector<Table> tables_;
    QSizeF size_;
    qreal viewportWidth_ = 800;
    int activeFrom_ = -1;
    int activeTo_ = -1;
    bool source_ = false;
    QString baseDir_;
    mutable QHash<QString, QImage> images_;
    QFont text_;
    QFont mono_;
    QColor fg_, faint_, codeBg_, quoteBar_, accent_, background_;
    qreal hiddenAdvance_ = 0;
    qint64 lastLayoutUs_ = 0;
};

}  // namespace proto

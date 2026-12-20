// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QAbstractScrollArea>
#include <QColor>
#include <QHash>
#include <QImage>
#include <QList>
#include <QPointF>
#include <QRectF>

#include <atomic>
#include <cstdint>
#include <memory>

#include "pdf/PdfDocument.h"

class QTimer;
struct lp_view;
struct lp_layers;

namespace plumacode::pdf {

// PDF-01: the pages of a document in one column, drawn from LaminaPDF's tiles (lp_view: rendered
// on its own threads, a preview of every page while the sharp tiles come). Zoom, fit, keys and
// gestures as the LaminaPDF reader apps; links; text selection and copy; search hits; the point
// under the pointer in PDF units; and a rendering overlay for those who want to see the tiles.
class Canvas : public QAbstractScrollArea {
    Q_OBJECT

public:
    enum class Fit { None, Width, Page };

    explicit Canvas(QWidget* parent = nullptr);
    ~Canvas() override;

    // Shows `doc`. keepPlace: where it was (page and the place in it) and the zoom stay, as when
    // the file is reloaded; the old pages stay drawn until the new ones are there.
    void setDocument(std::shared_ptr<Document> doc, bool keepPlace);
    const std::shared_ptr<Document>& document() const { return doc_; }
    void clear();

    int currentPage() const;
    void goToPage(int page, double top = qQNaN());  // top in page units; NaN: the page's top
    void goTo(const Target& target);

    double zoom() const { return zoom_; }
    void setZoom(double zoom);
    void zoomBy(double factor);
    Fit fit() const { return fit_; }
    void setFit(Fit fit);

    // How pages look: night (dark page, light text), and the layers to show (owned by the caller,
    // open until the next call or the canvas goes; nullptr: the document's own state).
    void setNight(bool night);
    bool night() const { return night_; }
    void setLayers(lp_layers* layers);
    void setBackground(QColor colour);

    // Search hits (characters of a page's text) and the current one, shown on the pages.
    struct Hit {
        int page = 0, first = 0, count = 0;
    };
    void setHits(const QList<Hit>& hits, int current);
    void showHit(const Hit& hit);

    // The selected text, as plain text (from one page to another: the pages' text one after the
    // other); empty without a selection.
    QString selectedText() const;
    void selectAllOnPage();
    // Tests: selects from one point of a page (PDF units) to another, as a drag would.
    void selectBetween(int fromPage, QPointF from, int toPage, QPointF to);

    // The rendering overlay: every tile by state, and the view's figures.
    void setOverlay(bool on);
    bool overlay() const { return overlay_; }

    // Where a point of a page (PDF units) is in the viewport, in pixels.
    QPointF viewportPoint(int page, QPointF pageUnits) const;
    // The point under the pointer, for the status bar: its page (-1: none) and PDF units.
    int pointerPage() const { return pointerPage_; }
    QPointF pointerPoint() const { return pointerPoint_; }
    // "page 3: 72.00, 540.25 pt", for the clipboard.
    QString pointerText() const;

    // Tests: tiles drawn in the last paint, and whether everything visible was sharp.
    int drawnTiles() const { return drawnTiles_; }
    bool complete() const { return complete_; }

signals:
    void pageChanged(int page);
    void zoomChanged(double zoom);
    void pointerMoved();
    // A link to somewhere else than this document (a web address, another file).
    void externalLink(const QString& uri);

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void scrollContentsBy(int dx, int dy) override;
    void wheelEvent(QWheelEvent* event) override;
    bool viewportEvent(QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    void layoutPages();
    void updateScrollBars();
    void applyFit();
    void applyRender();
    void destroyView();
    // Layout units (points at zoom 1) <-> viewport pixels.
    QPointF toViewport(QPointF layout) const;
    QPointF toLayout(QPointF viewport) const;
    QRectF toViewport(const QRectF& layout) const;
    double offsetX() const;
    // The page at a viewport point, and the point in it as shown (points from its top-left).
    int pageAt(QPointF viewport, QPointF* shown = nullptr) const;
    // The page nearest a viewport point (between pages, or past the first or the last), and the
    // point brought inside it.
    int nearestPage(QPointF viewport, QPointF* shown) const;
    QRectF quadRect(int page, double x0, double y0, double x1, double y1) const;  // page units -> layout
    void drawQuads(QPainter& p, int page, int first, int count, const QColor& colour) const;
    void drawOverlay(QPainter& p);
    void takeTiles();
    void scheduleWake();
    void notePage();  // pageChanged when the page at a third of the height is another
    int linkAt(int page, QPointF pageUnits, Target* target) const;
    int charAt(int page, QPointF pageUnits, double tolerance) const;
    // The place between characters nearest a point: before the character there, or after it when
    // the point is past its middle; -1 without one within tolerance.
    int boundaryAt(int page, QPointF pageUnits, double tolerance) const;
    void copySelection();
    void dragTo(QPointF viewport);
    void autoScroll();
    bool hasSelection() const;

    std::shared_ptr<Document> doc_;
    lp_view* view_ = nullptr;
    lp_layers* layers_ = nullptr;
    QList<QRectF> pages_;   // layout units
    QSizeF content_;        // layout units
    QHash<uint64_t, QImage> tiles_;
    // The last frame of a document or a look that is being replaced, drawn under the new tiles
    // until those are complete (the reader's lesson: else the page goes blank).
    struct Stale {
        QRectF rect;
        QImage image;
    };
    QList<Stale> stale_;
    double zoom_ = 1;
    Fit fit_ = Fit::Width;
    bool night_ = false;
    QColor background_ = QColor(0x50, 0x50, 0x50);
    QList<Hit> hits_;
    int currentHit_ = -1;
    // The selection, from the anchor (where the drag began) to the end, either one first: a
    // place between characters of a page (ch: before that character; the page's count: after
    // the last one).
    struct Spot {
        int page = -1, ch = -1;
        bool valid() const { return page >= 0 && ch >= 0; }
        bool operator<(const Spot& o) const { return page != o.page ? page < o.page : ch < o.ch; }
        bool operator==(const Spot& o) const { return page == o.page && ch == o.ch; }
    };
    Spot selAnchor_, selEnd_;
    bool dragging_ = false;
    QPointF dragAt_;  // viewport; past its edges, the pages scroll
    QTimer* scroller_ = nullptr;
    QPointF pressAt_;
    bool overlay_ = false;
    int pointerPage_ = -1;
    QPointF pointerPoint_;
    int lastPage_ = -1;
    int drawnTiles_ = 0;
    bool complete_ = false;
    std::atomic<bool> wakePending_{false};
};

}  // namespace plumacode::pdf

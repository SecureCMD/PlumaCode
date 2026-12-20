// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "pdf/PdfCanvas.h"

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QElapsedTimer>
#include <QMenu>
#include <QNativeGestureEvent>
#include <QPainter>
#include <QScrollBar>
#include <QTimer>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

#include <laminapdf/laminapdf.h>

namespace plumacode::pdf {

namespace {

constexpr double kGap = 12;      // between pages, points
constexpr double kMargin = 16;   // around the column, points
constexpr double kMinZoom = 0.05, kMaxZoom = 64;
constexpr qint64 kTakeBudgetMs = 4;  // tiles copied per paint, as the reader does

}  // namespace

Canvas::Canvas(QWidget* parent) : QAbstractScrollArea(parent)
{
    setFrameShape(QFrame::NoFrame);
    setFocusPolicy(Qt::StrongFocus);
    viewport()->setMouseTracking(true);
    viewport()->setAttribute(Qt::WA_OpaquePaintEvent);
    viewport()->setAttribute(Qt::WA_AcceptTouchEvents);
    verticalScrollBar()->setSingleStep(40);
    horizontalScrollBar()->setSingleStep(40);
    scroller_ = new QTimer(this);
    scroller_->setInterval(30);
    connect(scroller_, &QTimer::timeout, this, &Canvas::autoScroll);
}

Canvas::~Canvas()
{
    destroyView();
}

void Canvas::destroyView()
{
    if (!view_) return;
    lp_view_destroy(view_);  // waits for its threads: no wake after this
    view_ = nullptr;
    tiles_.clear();
}

void Canvas::clear()
{
    destroyView();
    layers_ = nullptr;
    doc_.reset();
    pages_.clear();
    stale_.clear();
    hits_.clear();
    selAnchor_ = selEnd_ = {};
    content_ = {};
    updateScrollBars();
    viewport()->update();
}

void Canvas::setDocument(std::shared_ptr<Document> doc, bool keepPlace)
{
    // Where we were: the page, and the fraction of it at the top of the window.
    int page = 0;
    double within = 0;
    if (keepPlace && doc_ && !pages_.isEmpty()) {
        page = currentPage();
        const QRectF r = pages_[page];
        within = (toLayout({0, 0}).y() - r.top()) / std::max(1.0, r.height());
    }
    // The frame on screen stays under the new pages until they are sharp.
    stale_.clear();
    if (keepPlace && view_) {
        std::vector<lp_view_draw> list(4096);
        const int n = std::min<int>(int(list.size()), lp_view_draw_list(view_, list.data(), int(list.size()), nullptr));
        for (int i = 0; i < n; ++i)
            if (const auto it = tiles_.constFind(list[size_t(i)].id); it != tiles_.constEnd())
                stale_.append({QRectF(list[size_t(i)].x, list[size_t(i)].y, list[size_t(i)].width, list[size_t(i)].height), *it});
    }
    destroyView();
    hits_.clear();
    currentHit_ = -1;
    selAnchor_ = selEnd_ = {};
    layers_ = nullptr;  // the old document's, closed by their owner once it has the new one
    doc_ = std::move(doc);
    if (!doc_) {
        clear();
        return;
    }
    lp_view_options options;
    lp_view_options_init(&options);
    options.format = LP_BGRA8_PREMULTIPLIED;  // QImage::Format_ARGB32_Premultiplied on every system
    options.memory_budget = size_t(384) << 20;
    options.user = this;
    options.wake = [](void* user) { static_cast<Canvas*>(user)->scheduleWake(); };
    if (lp_view_create(doc_->handle(), &options, &view_) != LP_OK) view_ = nullptr;
    layoutPages();
    applyRender();
    if (!keepPlace) {
        fit_ = Fit::Width;
        applyFit();
        goToPage(0);
    } else {
        applyFit();
        page = std::clamp(page, 0, int(pages_.size()) - 1);
        const QRectF r = pages_[page];
        verticalScrollBar()->setValue(int(std::lround((r.top() + within * r.height()) * zoom_)));
    }
    viewport()->update();
    lastPage_ = -1;
    notePage();
}

void Canvas::scheduleWake()
{
    // A render thread: only post to the UI thread, once until it runs.
    if (wakePending_.exchange(true)) return;
    QMetaObject::invokeMethod(this, [this] {
        wakePending_ = false;
        viewport()->update();
    }, Qt::QueuedConnection);
}

void Canvas::layoutPages()
{
    pages_.clear();
    if (!doc_) return;
    double width = 0;
    for (int i = 0; i < doc_->pageCount(); ++i) width = std::max(width, doc_->box(i).shownSize().width());
    double y = kMargin;
    std::vector<double> rects;
    rects.reserve(size_t(doc_->pageCount()) * 4);
    for (int i = 0; i < doc_->pageCount(); ++i) {
        const QSizeF s = doc_->box(i).shownSize();
        const QRectF r(kMargin + (width - s.width()) / 2, y, s.width(), s.height());
        pages_.append(r);
        rects.insert(rects.end(), {r.x(), r.y(), r.width(), r.height()});
        y += s.height() + kGap;
    }
    content_ = QSizeF(width + 2 * kMargin, y - kGap + kMargin);
    if (view_) lp_view_set_layout(view_, rects.data(), int(pages_.size()));
    updateScrollBars();
}

void Canvas::applyRender()
{
    if (!view_) return;
    lp_render_params params;
    lp_render_params_init(&params);
    params.look = night_ ? LP_LOOK_NIGHT : 0;
    params.layers = layers_;
    // A new look replaces every tile: the old frame stays under the new one meanwhile.
    if (!tiles_.isEmpty()) {
        std::vector<lp_view_draw> list(4096);
        const int n = std::min<int>(int(list.size()), lp_view_draw_list(view_, list.data(), int(list.size()), nullptr));
        stale_.clear();
        for (int i = 0; i < n; ++i)
            if (const auto it = tiles_.constFind(list[size_t(i)].id); it != tiles_.constEnd())
                stale_.append({QRectF(list[size_t(i)].x, list[size_t(i)].y, list[size_t(i)].width, list[size_t(i)].height), *it});
    }
    lp_view_set_render(view_, &params);
    viewport()->update();
}

void Canvas::setNight(bool night)
{
    if (night_ == night) return;
    night_ = night;
    applyRender();
}

void Canvas::setLayers(lp_layers* layers)
{
    layers_ = layers;
    applyRender();
}

void Canvas::setBackground(QColor colour)
{
    background_ = colour;
    viewport()->update();
}

double Canvas::offsetX() const
{
    const double contentWidth = content_.width() * zoom_;
    return contentWidth < viewport()->width() ? (viewport()->width() - contentWidth) / 2 : 0;
}

QPointF Canvas::toViewport(QPointF layout) const
{
    return {layout.x() * zoom_ - horizontalScrollBar()->value() + offsetX(), layout.y() * zoom_ - verticalScrollBar()->value()};
}

QPointF Canvas::toLayout(QPointF v) const
{
    return {(v.x() + horizontalScrollBar()->value() - offsetX()) / zoom_, (v.y() + verticalScrollBar()->value()) / zoom_};
}

QRectF Canvas::toViewport(const QRectF& r) const
{
    return QRectF(toViewport(r.topLeft()), r.size() * zoom_);
}

void Canvas::updateScrollBars()
{
    const QSize vp = viewport()->size();
    horizontalScrollBar()->setRange(0, std::max(0, int(std::ceil(content_.width() * zoom_)) - vp.width()));
    verticalScrollBar()->setRange(0, std::max(0, int(std::ceil(content_.height() * zoom_)) - vp.height()));
    horizontalScrollBar()->setPageStep(vp.width());
    verticalScrollBar()->setPageStep(vp.height());
}

int Canvas::currentPage() const
{
    if (pages_.isEmpty()) return 0;
    const double y = toLayout({0, viewport()->height() / 3.0}).y();
    const auto it = std::lower_bound(pages_.cbegin(), pages_.cend(), y, [](const QRectF& r, double v) { return r.bottom() + kGap < v; });
    return int(std::min<qsizetype>(it - pages_.cbegin(), pages_.size() - 1));
}

void Canvas::goToPage(int page, double top)
{
    if (pages_.isEmpty()) return;
    page = std::clamp(page, 0, int(pages_.size()) - 1);
    double y = pages_[page].top() - kGap / 2;
    if (!std::isnan(top) && doc_) y = pages_[page].top() + doc_->box(page).toShown({doc_->box(page).x0, top}).y();
    verticalScrollBar()->setValue(int(std::lround(y * zoom_)));
    viewport()->update();
}

void Canvas::goTo(const Target& target)
{
    if (target.page >= 0) goToPage(target.page, target.top);
}

void Canvas::setZoom(double zoom)
{
    fit_ = Fit::None;
    const QPointF centre(viewport()->width() / 2.0, viewport()->height() / 2.0);
    const QPointF at = toLayout(centre);
    zoom_ = std::clamp(zoom, kMinZoom, kMaxZoom);
    updateScrollBars();
    const QPointF now = toViewport(at);
    horizontalScrollBar()->setValue(horizontalScrollBar()->value() + int(std::lround(now.x() - centre.x())));
    verticalScrollBar()->setValue(verticalScrollBar()->value() + int(std::lround(now.y() - centre.y())));
    viewport()->update();
    emit zoomChanged(zoom_);
}

void Canvas::zoomBy(double factor)
{
    setZoom(zoom_ * factor);
}

void Canvas::setFit(Fit fit)
{
    fit_ = fit;
    applyFit();
}

void Canvas::applyFit()
{
    if (fit_ == Fit::None || pages_.isEmpty()) return;
    const int page = currentPage();
    const QRectF r = pages_[page];
    const double byWidth = (viewport()->width() - 2 * kMargin) / std::max(1.0, r.width());
    const double byHeight = (viewport()->height() - 2 * kMargin) / std::max(1.0, r.height());
    const double z = std::clamp(fit_ == Fit::Width ? byWidth : std::min(byWidth, byHeight), kMinZoom, kMaxZoom);
    if (std::abs(z - zoom_) < 1e-6) return;
    const double within = (toLayout({0, 0}).y() - r.top()) / std::max(1.0, r.height());
    zoom_ = z;
    updateScrollBars();
    verticalScrollBar()->setValue(int(std::lround((r.top() + within * r.height()) * zoom_)));
    if (fit_ == Fit::Page) goToPage(page);
    viewport()->update();
    emit zoomChanged(zoom_);
}

void Canvas::resizeEvent(QResizeEvent* event)
{
    QAbstractScrollArea::resizeEvent(event);
    updateScrollBars();
    applyFit();
    notePage();
}

void Canvas::scrollContentsBy(int, int)
{
    viewport()->update();
    notePage();
}

void Canvas::notePage()
{
    const int page = currentPage();
    if (page == lastPage_) return;
    lastPage_ = page;
    emit pageChanged(page);
}

void Canvas::takeTiles()
{
    std::vector<uint64_t> evicted(256);
    for (;;) {
        const int n = lp_view_take_evicted(view_, evicted.data(), int(evicted.size()));
        for (int i = 0; i < n; ++i) tiles_.remove(evicted[size_t(i)]);
        if (n < int(evicted.size())) break;
    }
    QElapsedTimer budget;
    budget.start();
    lp_view_tile tiles[16];
    for (;;) {
        const int n = lp_view_take_ready(view_, tiles, 16);
        for (int i = 0; i < n; ++i) {
            const lp_view_tile& t = tiles[i];
            const QImage image(static_cast<const uchar*>(t.pixels), t.pixel_width, t.pixel_height, qsizetype(t.stride),
                               QImage::Format_ARGB32_Premultiplied);
            tiles_.insert(t.id, image.copy());
            lp_view_free_pixels(view_, t.id);
        }
        if (n < 16) break;
        if (budget.elapsed() > kTakeBudgetMs) {
            scheduleWake();  // more next frame
            break;
        }
    }
}

void Canvas::paintEvent(QPaintEvent*)
{
    QPainter p(viewport());
    p.fillRect(viewport()->rect(), background_);
    drawnTiles_ = 0;
    complete_ = false;
    if (!doc_) return;
    p.setRenderHint(QPainter::SmoothPixmapTransform);

    const QRectF visible(toLayout({0, 0}), toLayout(QPointF(viewport()->width(), viewport()->height())));
    // The pages, white (or dark at night) where no tile has come yet.
    const QColor paper = night_ ? QColor(0x20, 0x20, 0x20) : Qt::white;
    for (const QRectF& r : pages_) {
        if (r.bottom() < visible.top() || r.top() > visible.bottom()) continue;
        const QRectF v = toViewport(r);
        p.fillRect(v.translated(1, 2), QColor(0, 0, 0, 60));  // a shadow
        p.fillRect(v, paper);
    }

    if (view_) {
        const double dpr = viewport()->devicePixelRatioF();
        lp_viewport vp;
        lp_viewport_init(&vp);
        vp.x = visible.x();
        vp.y = visible.y();
        vp.width = visible.width();
        vp.height = visible.height();
        vp.scale = zoom_ * dpr;
        lp_view_update(view_, &vp);
        takeTiles();
        std::vector<lp_view_draw> list(1024);
        uint32_t state = 0;
        int n = lp_view_draw_list(view_, list.data(), int(list.size()), &state);
        if (n > int(list.size())) {
            list.resize(size_t(n));
            n = lp_view_draw_list(view_, list.data(), int(list.size()), &state);
        }
        complete_ = state & LP_VIEW_COMPLETE;
        if (complete_) stale_.clear();
        for (const Stale& s : stale_)
            if (s.rect.intersects(visible)) p.drawImage(toViewport(s.rect), s.image);
        for (int i = 0; i < n; ++i) {
            const lp_view_draw& d = list[size_t(i)];
            const auto it = tiles_.constFind(d.id);
            if (it == tiles_.constEnd()) continue;
            const QRectF rect(d.x, d.y, d.width, d.height);
            if (!rect.intersects(visible)) continue;
            // 0.5.0 can hand back a tile rendered for the page's place before a relayout: one that
            // falls outside every page is not drawn (fixed in the engine after 0.5.0).
            const QPointF centre = rect.center();
            const bool onAPage = std::any_of(pages_.cbegin(), pages_.cend(), [&](const QRectF& r) { return r.adjusted(-1, -1, 1, 1).contains(centre); });
            if (!onAPage) continue;
            p.drawImage(toViewport(rect), *it);
            ++drawnTiles_;
        }
    }

    // Search hits, the current one stronger, and the selection.
    for (int i = 0; i < hits_.size(); ++i) {
        const Hit& h = hits_[i];
        if (h.page < 0 || h.page >= pages_.size() || !pages_[h.page].intersects(visible)) continue;
        drawQuads(p, h.page, h.first, h.count, i == currentHit_ ? QColor(255, 150, 0, 140) : QColor(255, 220, 0, 90));
    }
    if (hasSelection()) {
        const Spot from = std::min(selAnchor_, selEnd_), to = std::max(selAnchor_, selEnd_);
        for (int page = from.page; page <= to.page && page < pages_.size(); ++page) {
            if (!pages_[page].intersects(visible)) continue;
            const int first = page == from.page ? from.ch : 0;
            int last = to.ch;
            if (page != to.page) {
                const auto loaded = doc_->page(page);
                last = loaded && loaded->text ? lp_text_count(loaded->text) : 0;
            }
            if (last > first) drawQuads(p, page, first, last - first, QColor(60, 130, 255, 90));
        }
    }

    if (overlay_) drawOverlay(p);
}

QRectF Canvas::quadRect(int page, double x0, double y0, double x1, double y1) const
{
    const PageBox& box = doc_->box(page);
    const QPointF a = box.toShown({x0, y0}), b = box.toShown({x1, y1});
    return QRectF(a, b).normalized().translated(pages_[page].topLeft());
}

void Canvas::drawQuads(QPainter& p, int page, int first, int count, const QColor& colour) const
{
    const auto loaded = doc_->page(page);
    if (!loaded || !loaded->text) return;
    // A quad a line: a page selected whole has many.
    std::vector<lp_quad> quads(64);
    int n = lp_text_selection(loaded->text, first, count, quads.data(), int(quads.size()));
    if (n > int(quads.size())) {
        quads.resize(size_t(n));
        n = std::min(n, lp_text_selection(loaded->text, first, count, quads.data(), int(quads.size())));
    }
    const PageBox& box = doc_->box(page);
    for (int i = 0; i < n; ++i) {
        const lp_quad& q = quads[size_t(i)];
        QPolygonF poly;
        for (const QPointF pt : {QPointF(q.x0, q.y0), QPointF(q.x1, q.y1), QPointF(q.x2, q.y2), QPointF(q.x3, q.y3)})
            poly << toViewport(box.toShown(pt) + pages_[page].topLeft());
        p.setPen(Qt::NoPen);
        p.setBrush(colour);
        p.drawPolygon(poly);
    }
}

void Canvas::drawOverlay(QPainter& p)
{
    if (!view_) return;
    std::vector<lp_view_tile_info> infos(2048);
    const int n = std::min<int>(int(infos.size()), lp_view_tile_infos(view_, infos.data(), int(infos.size())));
    const QRectF visible(toLayout({0, 0}), toLayout(QPointF(viewport()->width(), viewport()->height())));
    static const QColor colours[] = {QColor(0, 200, 0, 160), QColor(0, 160, 255, 160), QColor(255, 160, 0, 200),
                                     QColor(200, 0, 200, 140), QColor(255, 0, 0, 120)};
    p.setBrush(Qt::NoBrush);
    for (int i = 0; i < n; ++i) {
        const lp_view_tile_info& t = infos[size_t(i)];
        const QRectF r(t.x, t.y, t.width, t.height);
        if (!r.intersects(visible) || t.level == LP_VIEW_PREVIEW) continue;
        p.setPen(QPen(colours[std::clamp(t.state, 0, 4)], 1));
        p.drawRect(toViewport(r).adjusted(0.5, 0.5, -0.5, -0.5));
    }
    lp_view_stats s;
    lp_view_stats_init(&s);
    lp_view_get_stats(view_, &s);
    const QString text =
        tr("level %1 · %2 tiles, %3 previews · %4 of %5 MB\nqueued %6 (screen %7, zoom %8, ahead %9, background %10), rendering %11\n"
           "tile %12 ms (p95 %13, max %14) · preview %15 ms · page load %16 ms\nrendered %17 · cancelled %18 · screen hit rate %19%")
            .arg(s.level).arg(s.tiles).arg(s.previews).arg(double(s.bytes) / (1 << 20), 0, 'f', 1).arg(double(s.budget) / (1 << 20), 0, 'f', 0)
            .arg(s.queued).arg(s.queued_by_priority[0]).arg(s.queued_by_priority[1]).arg(s.queued_by_priority[2]).arg(s.queued_by_priority[3])
            .arg(s.rendering)
            .arg(s.render_ms, 0, 'f', 1).arg(s.render_ms_p95, 0, 'f', 1).arg(s.render_ms_max, 0, 'f', 1).arg(s.preview_ms, 0, 'f', 1)
            .arg(s.page_load_ms, 0, 'f', 1)
            .arg(s.rendered).arg(s.cancelled)
            .arg(s.screen_wanted ? 100.0 * double(s.screen_present) / double(s.screen_wanted) : 100.0, 0, 'f', 0);
    QFont f = font();
    f.setStyleHint(QFont::Monospace);
    f.setFamily(QStringLiteral("Menlo"));
    p.setFont(f);
    const QRect box = p.fontMetrics().boundingRect(QRect(0, 0, 2000, 400), Qt::AlignLeft, text).adjusted(-6, -4, 6, 4);
    p.fillRect(box.translated(8, 8), QColor(0, 0, 0, 180));
    p.setPen(Qt::white);
    p.drawText(box.translated(8, 8).adjusted(6, 4, -6, -4), Qt::AlignLeft, text);
    if (s.queued || s.rendering) scheduleWake();  // keep the figures moving
}

void Canvas::setHits(const QList<Hit>& hits, int current)
{
    hits_ = hits;
    currentHit_ = current;
    viewport()->update();
}

void Canvas::showHit(const Hit& hit)
{
    if (!doc_ || hit.page < 0 || hit.page >= pages_.size()) return;
    const auto loaded = doc_->page(hit.page);
    double top = qQNaN();
    if (loaded && loaded->text) {
        lp_quad q;
        if (lp_text_selection(loaded->text, hit.first, hit.count, &q, 1) > 0) {
            const QRectF r = quadRect(hit.page, q.x0, q.y0, q.x2, q.y2);
            const QRectF v = toViewport(r);
            if (!viewport()->rect().contains(v.toRect())) {
                // At a third of the height, where currentPage() looks.
                verticalScrollBar()->setValue(int(std::lround(r.center().y() * zoom_ - viewport()->height() / 3.0)));
                horizontalScrollBar()->setValue(int(std::lround(r.center().x() * zoom_ - viewport()->width() / 2.0)));
            }
            viewport()->update();
            return;
        }
    }
    goToPage(hit.page, top);
}

void Canvas::setOverlay(bool on)
{
    overlay_ = on;
    viewport()->update();
}

int Canvas::pageAt(QPointF v, QPointF* shown) const
{
    const QPointF l = toLayout(v);
    for (int i = 0; i < pages_.size(); ++i) {
        if (!pages_[i].contains(l)) continue;
        if (shown) *shown = l - pages_[i].topLeft();
        return i;
    }
    return -1;
}

int Canvas::nearestPage(QPointF v, QPointF* shown) const
{
    if (pages_.isEmpty()) return -1;
    const QPointF l = toLayout(v);
    int best = 0;
    double bestDistance = std::numeric_limits<double>::max();
    for (int i = 0; i < pages_.size(); ++i) {
        const QRectF& r = pages_[i];
        const double dy = l.y() < r.top() ? r.top() - l.y() : l.y() > r.bottom() ? l.y() - r.bottom() : 0;
        if (dy < bestDistance) {
            bestDistance = dy;
            best = i;
        }
        if (r.top() > l.y()) break;  // one column, top to bottom
    }
    const QRectF& r = pages_[best];
    const QPointF inside(std::clamp(l.x(), r.left(), r.right()), std::clamp(l.y(), r.top(), r.bottom()));
    *shown = inside - r.topLeft();
    return best;
}

QPointF Canvas::viewportPoint(int page, QPointF pageUnits) const
{
    if (!doc_ || page < 0 || page >= pages_.size()) return {};
    return toViewport(doc_->box(page).toShown(pageUnits) + pages_[page].topLeft());
}

QString Canvas::pointerText() const
{
    if (pointerPage_ < 0) return {};
    return tr("page %1: %2, %3 pt").arg(pointerPage_ + 1).arg(pointerPoint_.x(), 0, 'f', 2).arg(pointerPoint_.y(), 0, 'f', 2);
}

int Canvas::linkAt(int page, QPointF pu, Target* target) const
{
    const auto loaded = doc_->page(page);
    if (!loaded || !loaded->links) return -1;
    const int index = lp_links_hit(loaded->links, pu.x(), pu.y());
    if (index < 0 || !target) return index;
    lp_action action;
    lp_action_init(&action);
    if (lp_links_action(loaded->links, index, &action) != LP_OK) return -1;
    *target = {};
    switch (action.kind) {
    case LP_ACTION_GOTO:
        target->page = action.page;
        target->top = action.top;
        break;
    case LP_ACTION_NAMED: {
        const QByteArray name(action.name ? action.name : "");
        const int current = page;
        if (name == "NextPage") target->page = std::min(current + 1, doc_->pageCount() - 1);
        else if (name == "PrevPage") target->page = std::max(current - 1, 0);
        else if (name == "FirstPage") target->page = 0;
        else if (name == "LastPage") target->page = doc_->pageCount() - 1;
        break;
    }
    case LP_ACTION_URI: target->uri = QString::fromUtf8(action.uri ? action.uri : ""); break;
    case LP_ACTION_REMOTE:
    case LP_ACTION_LAUNCH: target->uri = QString::fromUtf8(action.file ? action.file : ""); break;
    default: break;
    }
    return index;
}

int Canvas::charAt(int page, QPointF pu, double tolerance) const
{
    const auto loaded = doc_->page(page);
    if (!loaded || !loaded->text) return -1;
    return lp_text_hit(loaded->text, pu.x(), pu.y(), tolerance);
}

int Canvas::boundaryAt(int page, QPointF pu, double tolerance) const
{
    const int c = charAt(page, pu, tolerance);
    if (c < 0) return -1;
    const auto loaded = doc_->page(page);
    lp_text_char ch;
    lp_text_char_init(&ch);
    if (lp_text_get_char(loaded->text, c, &ch) != LP_OK) return c;
    // Along the character's baseline (it may be turned): which half the point is in.
    const QPointF from(ch.quad.x0, ch.quad.y0), along = QPointF(ch.quad.x1, ch.quad.y1) - from;
    const double length = QPointF::dotProduct(along, along);
    if (length <= 0) return c;
    return QPointF::dotProduct(pu - from, along) / length > 0.5 ? c + 1 : c;
}

void Canvas::mousePressEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton || !doc_) return QAbstractScrollArea::mousePressEvent(event);
    pressAt_ = event->position();
    dragging_ = true;
    QPointF shown;
    const int page = pageAt(event->position(), &shown);
    // From the text there, or from the margin (the nearest character).
    const int c = page >= 0 ? boundaryAt(page, doc_->box(page).toPageUnits(shown), 1e9) : -1;
    selAnchor_ = selEnd_ = c >= 0 ? Spot{page, c} : Spot{};
    viewport()->update();
}

void Canvas::mouseMoveEvent(QMouseEvent* event)
{
    if (!doc_) return;
    QPointF shown;
    const int page = pageAt(event->position(), &shown);
    pointerPage_ = page;
    pointerPoint_ = page >= 0 ? doc_->box(page).toPageUnits(shown) : QPointF();
    emit pointerMoved();
    if (dragging_ && selAnchor_.valid()) {
        dragTo(event->position());
        // Past the top or the bottom, the pages scroll for as long as the button is held.
        const bool outside = event->position().y() < 0 || event->position().y() > viewport()->height();
        if (outside && !scroller_->isActive()) scroller_->start();
        else if (!outside) scroller_->stop();
        return;
    }
    if (page < 0) {
        viewport()->unsetCursor();
        return;
    }
    if (linkAt(page, pointerPoint_, nullptr) >= 0) viewport()->setCursor(Qt::PointingHandCursor);
    else if (charAt(page, pointerPoint_, 0) >= 0) viewport()->setCursor(Qt::IBeamCursor);
    else viewport()->unsetCursor();
}

void Canvas::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton || !doc_) return QAbstractScrollArea::mouseReleaseEvent(event);
    dragging_ = false;
    scroller_->stop();
    const bool click = (event->position() - pressAt_).manhattanLength() < 4;
    if (!click) return;
    selAnchor_ = selEnd_ = {};
    viewport()->update();
    QPointF shown;
    const int page = pageAt(event->position(), &shown);
    if (page < 0) return;
    Target target;
    const int link = linkAt(page, doc_->box(page).toPageUnits(shown), &target);
    if (link < 0) return;
    if (target.page >= 0) goTo(target);
    else if (!target.uri.isEmpty()) emit externalLink(target.uri);
}

void Canvas::mouseDoubleClickEvent(QMouseEvent* event)
{
    QPointF shown;
    const int page = doc_ ? pageAt(event->position(), &shown) : -1;
    if (page < 0) return;
    const auto loaded = doc_->page(page);
    const int c = charAt(page, doc_->box(page).toPageUnits(shown), 2 / zoom_);
    if (!loaded || !loaded->text || c < 0) return;
    int first = c;
    const int length = lp_text_word(loaded->text, c, &first);
    if (length <= 0) return;
    selAnchor_ = {page, first};
    selEnd_ = {page, first + length};
    viewport()->update();
}

bool Canvas::hasSelection() const
{
    return doc_ && selAnchor_.valid() && selEnd_.valid() && !(selAnchor_ == selEnd_);
}

// The end of the selection at a viewport point: the character there or the nearest one, on the
// page there or the nearest one (between pages, above the first or below the last).
void Canvas::dragTo(QPointF v)
{
    dragAt_ = v;
    QPointF shown;
    const int page = nearestPage(v, &shown);
    if (page < 0) return;
    const QPointF pu = doc_->box(page).toPageUnits(shown);
    int c = boundaryAt(page, pu, 24 / zoom_);
    if (c < 0) c = boundaryAt(page, pu, 1e9);
    if (c < 0) {
        // A page without text: its start or its end, whichever the drag has passed.
        const auto loaded = doc_->page(page);
        const int count = loaded && loaded->text ? lp_text_count(loaded->text) : 0;
        c = page > selAnchor_.page ? count : 0;
    }
    selEnd_ = {page, c};
    viewport()->update();
}

void Canvas::autoScroll()
{
    if (!dragging_ || !selAnchor_.valid()) return scroller_->stop();
    const double h = viewport()->height();
    const double past = dragAt_.y() < 0 ? dragAt_.y() : dragAt_.y() > h ? dragAt_.y() - h : 0;
    if (past == 0) return scroller_->stop();
    QScrollBar* v = verticalScrollBar();
    v->setValue(v->value() + int(std::clamp(past / 2, -80.0, 80.0)) + (past < 0 ? -2 : 2));
    dragTo(dragAt_);
}

void Canvas::selectBetween(int fromPage, QPointF from, int toPage, QPointF to)
{
    if (!doc_) return;
    const int c = boundaryAt(fromPage, from, 1e9);
    if (c < 0) return;
    selAnchor_ = selEnd_ = {fromPage, c};
    dragTo(viewportPoint(toPage, to));
}

QString Canvas::selectedText() const
{
    if (!hasSelection()) return {};
    const Spot from = std::min(selAnchor_, selEnd_), to = std::max(selAnchor_, selEnd_);
    QString text;
    for (int page = from.page; page <= to.page && page < doc_->pageCount(); ++page) {
        const auto loaded = doc_->page(page);
        if (!loaded || !loaded->text) continue;
        const int first = page == from.page ? from.ch : 0;
        const int last = page == to.page ? to.ch : lp_text_count(loaded->text);
        if (last <= first) continue;
        const size_t n = lp_text_utf8(loaded->text, first, last - first, nullptr, 0);
        QByteArray buf(qsizetype(n) + 1, '\0');
        lp_text_utf8(loaded->text, first, last - first, buf.data(), size_t(buf.size()));
        if (!text.isEmpty() && !text.endsWith(u'\n')) text += u'\n';
        text += QString::fromUtf8(buf.constData(), qsizetype(n));
    }
    return text;
}

void Canvas::selectAllOnPage()
{
    if (!doc_) return;
    const int page = currentPage();
    const auto loaded = doc_->page(page);
    if (!loaded || !loaded->text) return;
    selAnchor_ = {page, 0};
    selEnd_ = {page, lp_text_count(loaded->text)};
    viewport()->update();
}

void Canvas::copySelection()
{
    const QString text = selectedText();
    if (!text.isEmpty()) QApplication::clipboard()->setText(text);
}

void Canvas::contextMenuEvent(QContextMenuEvent* event)
{
    if (!doc_) return;
    QMenu menu(this);
    QAction* copy = menu.addAction(tr("Copy"), this, &Canvas::copySelection);
    copy->setEnabled(hasSelection());  // not the text itself: it may run over hundreds of pages
    QPointF shown;
    const int page = pageAt(event->pos(), &shown);
    if (page >= 0) {
        const QPointF pu = doc_->box(page).toPageUnits(shown);
        const QString where = tr("page %1: %2, %3 pt").arg(page + 1).arg(pu.x(), 0, 'f', 2).arg(pu.y(), 0, 'f', 2);
        menu.addAction(tr("Copy Point (%1)").arg(where), this, [where] { QApplication::clipboard()->setText(where); });
    }
    menu.addAction(tr("Select All on This Page"), this, &Canvas::selectAllOnPage);
    menu.exec(event->globalPos());
}

void Canvas::leaveEvent(QEvent* event)
{
    pointerPage_ = -1;
    emit pointerMoved();
    QAbstractScrollArea::leaveEvent(event);
}

void Canvas::wheelEvent(QWheelEvent* event)
{
    if (event->modifiers() & (Qt::ControlModifier | Qt::MetaModifier)) {
        const QPointF at = toLayout(event->position());
        const double steps = event->angleDelta().y() / 120.0;
        fit_ = Fit::None;
        zoom_ = std::clamp(zoom_ * std::pow(1.15, steps), kMinZoom, kMaxZoom);
        updateScrollBars();
        const QPointF now = toViewport(at);
        horizontalScrollBar()->setValue(horizontalScrollBar()->value() + int(std::lround(now.x() - event->position().x())));
        verticalScrollBar()->setValue(verticalScrollBar()->value() + int(std::lround(now.y() - event->position().y())));
        viewport()->update();
        emit zoomChanged(zoom_);
        event->accept();
        return;
    }
    QAbstractScrollArea::wheelEvent(event);
}

bool Canvas::viewportEvent(QEvent* event)
{
    if (event->type() == QEvent::NativeGesture) {
        auto* g = static_cast<QNativeGestureEvent*>(event);
        if (g->gestureType() == Qt::ZoomNativeGesture) {
            const QPointF pos = viewport()->mapFromGlobal(g->globalPosition());
            const QPointF at = toLayout(pos);
            fit_ = Fit::None;
            zoom_ = std::clamp(zoom_ * (1 + g->value()), kMinZoom, kMaxZoom);
            updateScrollBars();
            const QPointF now = toViewport(at);
            horizontalScrollBar()->setValue(horizontalScrollBar()->value() + int(std::lround(now.x() - pos.x())));
            verticalScrollBar()->setValue(verticalScrollBar()->value() + int(std::lround(now.y() - pos.y())));
            viewport()->update();
            emit zoomChanged(zoom_);
            return true;
        }
    }
    return QAbstractScrollArea::viewportEvent(event);
}

void Canvas::keyPressEvent(QKeyEvent* event)
{
    const bool command = event->modifiers() & (Qt::ControlModifier | Qt::MetaModifier);
    QScrollBar* v = verticalScrollBar();
    if (event->matches(QKeySequence::Copy)) return copySelection();
    if (command && (event->key() == Qt::Key_Plus || event->key() == Qt::Key_Equal)) return zoomBy(1.25);
    if (command && event->key() == Qt::Key_Minus) return zoomBy(0.8);
    if (command && event->key() == Qt::Key_0) return setFit(Fit::Width);
    switch (event->key()) {
    case Qt::Key_Down: v->triggerAction(QAbstractSlider::SliderSingleStepAdd); return;
    case Qt::Key_Up: v->triggerAction(QAbstractSlider::SliderSingleStepSub); return;
    case Qt::Key_PageDown: v->triggerAction(QAbstractSlider::SliderPageStepAdd); return;
    case Qt::Key_PageUp: v->triggerAction(QAbstractSlider::SliderPageStepSub); return;
    case Qt::Key_Space:
        v->triggerAction(event->modifiers() & Qt::ShiftModifier ? QAbstractSlider::SliderPageStepSub : QAbstractSlider::SliderPageStepAdd);
        return;
    case Qt::Key_Home: v->setValue(0); return;
    case Qt::Key_End: v->setValue(v->maximum()); return;
    case Qt::Key_Left: horizontalScrollBar()->triggerAction(QAbstractSlider::SliderSingleStepSub); return;
    case Qt::Key_Right: horizontalScrollBar()->triggerAction(QAbstractSlider::SliderSingleStepAdd); return;
    default: break;
    }
    QAbstractScrollArea::keyPressEvent(event);
}

}  // namespace plumacode::pdf

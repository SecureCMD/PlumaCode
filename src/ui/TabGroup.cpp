// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "ui/TabGroup.h"

#include <QApplication>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFrame>
#include <QKeyEvent>
#include <QListWidget>
#include <QMimeData>
#include <QPainter>
#include <QTabBar>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace {

// QTabBar, with the width each tab wants (the whole name) in view.
class FitTabBar : public QTabBar {
public:
    using QTabBar::QTabBar;
    using QTabBar::tabSizeHint;
    // With whole names and no scroll buttons Qt would ask for the room of every tab, and the
    // window would grow to give it: the group decides which tabs fit instead.
    QSize minimumSizeHint() const override { return {kMinimumWidth, QTabBar::minimumSizeHint().height()}; }

    static constexpr int kMinimumWidth = 80;
};

// A chevron pointing down, in `colour`.
QIcon chevron(const QColor& colour, qreal dpr) {
    QPixmap pixmap(QSize(12, 12) * dpr);
    pixmap.setDevicePixelRatio(dpr);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(colour, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPolyline(QPolygonF{QPointF(2, 4.5), QPointF(6, 8.5), QPointF(10, 4.5)});
    return QIcon(pixmap);
}

constexpr int kWidgetRole = Qt::UserRole;

// The list of the panel: a dragged row also says which tab it is, for the bar to take it.
class OverflowList : public QListWidget {
public:
    using QListWidget::QListWidget;

protected:
    QMimeData* mimeData(const QList<QListWidgetItem*>& items) const override {
        QMimeData* mime = QListWidget::mimeData(items);
        if (mime && !items.isEmpty())
            mime->setData(TabGroup::kTabMime, QByteArray::number(items.first()->data(kWidgetRole).value<quintptr>()));
        return mime;
    }
};

}  // namespace

TabGroup::TabGroup(QWidget* parent) : QTabWidget(parent) {
    auto* bar = new FitTabBar(this);
    bar->setObjectName(QStringLiteral("qt_tabwidget_tabbar"));  // the name Qt gives its own (GroupGrid looks for it)
    setTabBar(bar);
    setElideMode(Qt::ElideNone);  // names whole: what does not fit goes to the panel
    setUsesScrollButtons(false);
    button_ = new QToolButton(this);
    button_->setObjectName(QStringLiteral("tabOverflowButton"));
    button_->setAutoRaise(true);
    button_->setFocusPolicy(Qt::NoFocus);
    button_->setCursor(Qt::ArrowCursor);
    button_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    button_->hide();
    setCornerWidget(button_, Qt::TopRightCorner);
    connect(button_, &QToolButton::clicked, this, [this] { overflowShown() ? hideOverflow() : showOverflow(); });

    tabBar()->setAcceptDrops(true);  // a tab dragged from the panel
    tabBar()->installEventFilter(this);
    connect(tabBar(), &QTabBar::currentChanged, this, &TabGroup::scheduleFit);
    connect(tabBar(), &QTabBar::tabMoved, this, &TabGroup::scheduleFit);
}

void TabGroup::resizeEvent(QResizeEvent* event) {
    QTabWidget::resizeEvent(event);
    fitTabs();
}

void TabGroup::tabInserted(int index) {
    QTabWidget::tabInserted(index);
    scheduleFit();
}

void TabGroup::tabRemoved(int index) {
    QTabWidget::tabRemoved(index);
    scheduleFit();
}

void TabGroup::scheduleFit() {
    if (fitPending_) return;
    fitPending_ = true;
    QMetaObject::invokeMethod(this, [this] {
        fitPending_ = false;
        fitTabs();
    }, Qt::QueuedConnection);
}

void TabGroup::fitTabs() {
    if (fitting_) return;
    fitting_ = true;
    auto* bar = static_cast<FitTabBar*>(tabBar());
    const int n = count();
    QList<int> widths(n);
    int total = 0;
    for (int i = 0; i < n; ++i) total += (widths[i] = bar->tabSizeHint(i).width());
    int room = contentsRect().width();
    int first = 0;
    int last = n - 1;
    if (total > room && n > 0) {
        // The button takes its room at the end; its width with the most digits it may show.
        button_->setText(QString::number(n));
        room -= button_->sizeHint().width();
        const int current = std::max(0, currentIndex());
        first = std::clamp(first_, 0, n - 1);
        if (current < first) first = current;
        int used = 0;
        last = first - 1;
        while (last + 1 < n && used + widths[last + 1] <= room) used += widths[++last];
        if (last < first) used = widths[last = first];  // one too wide for the room: shown all the same
        if (current > last) {
            // Scrolled so that the current tab is the last one shown.
            first = last = current;
            used = widths[current];
        }
        // The room left before the run: the tabs before it, while they fit.
        while (first > 0 && used + widths[first - 1] <= room) used += widths[--first];
    }
    first_ = first;
    // Shown first, so that the current tab is never hidden (QTabBar would choose another).
    for (int i = first; i <= last; ++i) bar->setTabVisible(i, true);
    for (int i = 0; i < n; ++i)
        if (i < first || i > last) bar->setTabVisible(i, false);
    updateButton();
    if (overflowShown()) fillList();
    fitting_ = false;
}

QList<int> TabGroup::hiddenTabs() const {
    QList<int> hidden;
    for (int i = 0; i < count(); ++i)
        if (!tabBar()->isTabVisible(i)) hidden.append(i);
    return hidden;
}

void TabGroup::updateButton() {
    const int hidden = int(hiddenTabs().size());
    if (hidden == 0) {
        button_->hide();
        if (overflowShown()) hideOverflow();
        return;
    }
    button_->setText(QString::number(hidden));
    button_->setIcon(chevron(tabBar()->palette().color(QPalette::WindowText), devicePixelRatioF()));
    const QString tip = tr("Tabs that do not fit: %1").arg(hidden);
    button_->setToolTip(tip);
    button_->setAccessibleName(tip);
    button_->show();
}

QWidget* TabGroup::listTab(const QListWidgetItem* item) const {
    if (!item) return nullptr;
    const auto pointer = item->data(kWidgetRole).value<quintptr>();
    for (int i = 0; i < count(); ++i)
        if (quintptr(widget(i)) == pointer) return widget(i);
    return nullptr;
}

void TabGroup::showOverflow() {
    if (hiddenTabs().isEmpty()) return;
    QWidget* top = window();
    if (!panel_) {
        panel_ = new QFrame(top);
        panel_->setObjectName(QStringLiteral("tabOverflowPanel"));
        panel_->setFrameShape(QFrame::StyledPanel);
        panel_->setAutoFillBackground(true);
        auto* layout = new QVBoxLayout(panel_);
        layout->setContentsMargins(2, 2, 2, 2);
        list_ = new OverflowList(panel_);
        list_->setObjectName(QStringLiteral("tabOverflowList"));
        list_->setFrameShape(QFrame::NoFrame);
        list_->setDragDropMode(QAbstractItemView::InternalMove);
        list_->setDefaultDropAction(Qt::MoveAction);
        list_->setSelectionMode(QAbstractItemView::SingleSelection);
        list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        layout->addWidget(list_);
        auto choose = [this](QListWidgetItem* item) {
            if (QWidget* tab = listTab(item)) {
                setCurrentWidget(tab);
                hideOverflow();
                tab->setFocus();
            }
        };
        connect(list_, &QListWidget::itemClicked, this, choose);
        connect(list_, &QListWidget::itemActivated, this, choose);
        connect(list_->model(), &QAbstractItemModel::rowsMoved, this, [this] {
            // After the view finishes its drop.
            QTimer::singleShot(0, this, &TabGroup::listRowMoved);
        });
        list_->installEventFilter(this);
    }
    fillList();
    panel_->show();
    panel_->raise();
    list_->setFocus();
    qApp->installEventFilter(this);  // a click elsewhere closes it
}

void TabGroup::fillList() {
    if (!list_) return;
    list_->clear();
    for (int i : hiddenTabs()) {
        auto* item = new QListWidgetItem(tabIcon(i), tabText(i).remove(u'&'), list_);
        item->setData(kWidgetRole, QVariant::fromValue(quintptr(widget(i))));
        item->setToolTip(tabToolTip(i));
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled);
    }
    if (list_->count() > 0) list_->setCurrentRow(0);
    // Under the button, its right edge at the button's; as wide as the names, as tall as the
    // window lets it.
    QWidget* top = window();
    const int rowHeight = std::max(list_->sizeHintForRow(0), 18);
    const int width = std::clamp(list_->sizeHintForColumn(0) + 32, 200, std::max(200, top->width() / 2));
    const QPoint corner = button_->mapTo(top, QPoint(button_->width(), button_->height()));
    const int height = std::min(int(list_->count()) * rowHeight + 8, std::max(60, top->height() - corner.y() - 8));
    panel_->setGeometry(std::max(0, corner.x() - width), corner.y(), width, height);
}

bool TabGroup::overflowShown() const {
    return panel_ && panel_->isVisible();
}

void TabGroup::hideOverflow() {
    qApp->removeEventFilter(this);
    if (panel_) panel_->hide();
}

// Dragged in the list: the hidden tabs take the places they had, in the list's new order.
void TabGroup::listRowMoved() {
    if (!list_) return;
    QList<int> places = hiddenTabs();
    QList<QWidget*> order;
    for (int row = 0; row < list_->count(); ++row)
        if (QWidget* tab = listTab(list_->item(row))) order.append(tab);
    if (order.size() != places.size()) return;
    std::sort(places.begin(), places.end());
    for (qsizetype k = 0; k < order.size(); ++k) moveTabTo(indexOf(order[k]), places[k]);
    fitTabs();
}

QWidget* TabGroup::draggedTab(const QMimeData* mime) const {
    if (!mime || !mime->hasFormat(kTabMime)) return nullptr;
    const quintptr pointer = mime->data(kTabMime).toULongLong();
    for (int i = 0; i < count(); ++i)
        if (quintptr(widget(i)) == pointer) return widget(i);
    return nullptr;  // another group's
}

void TabGroup::dropTab(QWidget* tab, const QPoint& pos) {
    const int from = indexOf(tab);
    if (from < 0) return;
    const int at = dropIndexAt(pos);
    moveTabTo(from, at > from ? at - 1 : at);
    setCurrentWidget(tab);
    // Not while the list is still in its drag.
    QTimer::singleShot(0, this, [this, tab = QPointer<QWidget>(tab)] {
        hideOverflow();
        fitTabs();
        if (tab) tab->setFocus();
    });
}

void TabGroup::moveTabTo(int from, int to) {
    if (from < 0 || to < 0 || from >= count() || to >= count() || from == to) return;
    tabBar()->moveTab(from, to);
}

int TabGroup::dropIndexAt(const QPoint& pos) const {
    const int at = tabBar()->tabAt(pos);
    if (at >= 0) return pos.x() > tabBar()->tabRect(at).center().x() ? at + 1 : at;
    // Beside the tabs shown: before the first or after the last.
    int first = -1;
    int last = -1;
    for (int i = 0; i < count(); ++i) {
        if (!tabBar()->isTabVisible(i)) continue;
        if (first < 0) first = i;
        last = i;
    }
    if (first < 0) return count();
    return pos.x() < tabBar()->tabRect(first).left() ? first : last + 1;
}

bool TabGroup::eventFilter(QObject* watched, QEvent* event) {
    if (watched == tabBar()) {
        switch (event->type()) {
        case QEvent::DragEnter:
        case QEvent::DragMove: {
            auto* drag = static_cast<QDragMoveEvent*>(event);
            if (!draggedTab(drag->mimeData())) break;
            drag->setDropAction(Qt::CopyAction);  // the list keeps its row; it is filled again
            drag->accept();
            return true;
        }
        case QEvent::Drop: {
            auto* drop = static_cast<QDropEvent*>(event);
            QWidget* tab = draggedTab(drop->mimeData());
            if (!tab) break;
            drop->setDropAction(Qt::CopyAction);
            drop->accept();
            dropTab(tab, drop->position().toPoint());
            return true;
        }
        default:
            break;
        }
    }
    if (watched == list_ && event->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
        hideOverflow();
        return true;
    }
    if (event->type() == QEvent::LayoutRequest && watched == tabBar()) scheduleFit();  // a name changed
    if (event->type() == QEvent::MouseButtonPress && overflowShown()) {
        auto* target = qobject_cast<QWidget*>(watched);
        const bool inside = target && (panel_->isAncestorOf(target) || target == panel_ || target == button_);
        if (!inside) hideOverflow();
    }
    return QTabWidget::eventFilter(watched, event);
}

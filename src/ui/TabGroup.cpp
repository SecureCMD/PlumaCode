// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/TabGroup.h"

#include <QAbstractButton>
#include <QApplication>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFrame>
#include <QKeyEvent>
#include <QListWidget>
#include <QMimeData>
#include <QPainter>
#include <QResizeEvent>
#include <QStyleHints>
#include <QStackedWidget>
#include <QStyleOptionTab>
#include <QSvgRenderer>
#include <QTabBar>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace {

// TT-04: the close button of a tab, always drawn: macOS's style draws its own only under the
// mouse, so nothing on the tabs said that they close (only Cmd+W). An ×, in the colour of the
// tab's name (the theme's, or the style's), on a faint square under the mouse.
class TabCloseButton : public QAbstractButton {
public:
    TabCloseButton(QTabBar* bar, const TabGroup* group) : QAbstractButton(bar), bar_(bar), group_(group) {
        setFocusPolicy(Qt::NoFocus);
        setCursor(Qt::ArrowCursor);
        setAttribute(Qt::WA_Hover);
        setToolTip(QCoreApplication::translate("TabGroup", "Close Tab"));
        resize(sizeHint());
        connect(this, &QAbstractButton::clicked, this, [this] {
            for (int i = 0; i < bar_->count(); ++i)
                for (QTabBar::ButtonPosition side : {QTabBar::LeftSide, QTabBar::RightSide})
                    if (bar_->tabButton(i, side) == this) {
                        emit bar_->tabCloseRequested(i);
                        return;
                    }
        });
    }

    QSize sizeHint() const override {
        const int w = std::max(14, style()->pixelMetric(QStyle::PM_TabCloseIndicatorWidth, nullptr, this));
        const int h = std::max(14, style()->pixelMetric(QStyle::PM_TabCloseIndicatorHeight, nullptr, this));
        return {w, h};
    }

protected:
    bool event(QEvent* e) override {
        if (e->type() == QEvent::HoverEnter || e->type() == QEvent::HoverLeave) update();
        return QAbstractButton::event(e);
    }

    void paintEvent(QPaintEvent*) override {
        bool current = false;
        for (int i = 0; i < bar_->count(); ++i)
            if (bar_->tabButton(i, QTabBar::LeftSide) == this || bar_->tabButton(i, QTabBar::RightSide) == this)
                current = i == bar_->currentIndex();
        QColor colour = group_->tabTextColour(current);
        // Without a theme's colours, by the appearance: macOS's style draws the tabs' names in
        // the system's colours, not the palette's (which can still be the light one in the dark).
        if (!colour.isValid())
            colour = QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark ? QColor(0xD8, 0xD8, 0xD8) : QColor(0x30, 0x30, 0x30);
        // Opaque pixels only (no alpha, no antialiasing): over the tabs that are not current,
        // macOS's style leaves the bar transparent, and translucent pixels did not show.
        const QColor base = QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark ? QColor(0x28, 0x28, 0x28) : QColor(0xF0, 0xF0, 0xF0);
        auto mix = [](const QColor& a, const QColor& b, qreal t) {
            return QColor::fromRgbF(a.redF() * (1 - t) + b.redF() * t, a.greenF() * (1 - t) + b.greenF() * t,
                                    a.blueF() * (1 - t) + b.blueF() * t);
        };
        QPainter p(this);
        const QRectF box = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        if (underMouse()) {
            p.setPen(Qt::NoPen);
            p.setBrush(mix(base, colour, isDown() ? 0.35 : 0.2));
            p.drawRoundedRect(box, 2, 2);
        }
        p.setPen(QPen(colour, 1.5, Qt::SolidLine, Qt::FlatCap));
        const qreal inset = std::min(box.width(), box.height()) * 0.3;
        const QRectF x = box.adjusted(inset, inset, -inset, -inset);
        p.drawLine(x.topLeft(), x.bottomRight());
        p.drawLine(x.topRight(), x.bottomLeft());
    }

private:
    QTabBar* bar_;
    const TabGroup* group_;
};

// QTabBar, with the width each tab wants (the whole name) in view.
class FitTabBar : public QTabBar {
public:
    FitTabBar(TabGroup* group) : QTabBar(group), group_(group) {}
    using QTabBar::tabSizeHint;
    // With whole names and no scroll buttons Qt would ask for the room of every tab, and the
    // window would grow to give it: the group decides which tabs fit instead.
    QSize minimumSizeHint() const override { return {kMinimumWidth, QTabBar::minimumSizeHint().height()}; }

    static constexpr int kMinimumWidth = 80;

    // TT-04: Qt's close buttons replaced by ones always drawn (those of tabs inserted, and
    // those made for the tabs there were when the tabs became closable).
    // TT-05: and on the side the style puts them now. A theme changes it (DOS's style sheet puts
    // them at the right, macOS's style at the left): Qt's own close buttons on the old side were
    // not found by Qt any more, and a click on them closed nothing.
    void replaceCloseButtons() {
        if (!tabsClosable()) return;
        const auto side = ButtonPosition(style()->styleHint(QStyle::SH_TabBar_CloseButtonPosition, nullptr, this));
        const ButtonPosition other = side == LeftSide ? RightSide : LeftSide;
        for (int index = 0; index < count(); ++index) {
            QWidget* close = tabButton(index, side);
            if (!close) {
                close = tabButton(index, other);
                if (!close) continue;
                setTabButton(index, other, nullptr);
            } else if (dynamic_cast<TabCloseButton*>(close)) {
                continue;
            } else {
                setTabButton(index, side, nullptr);
            }
            if (!dynamic_cast<TabCloseButton*>(close)) {
                close->hide();  // until deleted it would lie over the new one (setTabButton() lowers it)
                close->deleteLater();
                close = new TabCloseButton(this, group_);
            }
            setTabButton(index, side, close);
            close->show();
            close->raise();
        }
    }

protected:
    bool event(QEvent* e) override {
        const bool done = QTabBar::event(e);
        if (e->type() == QEvent::StyleChange) replaceCloseButtons();
        return done;
    }

    void tabInserted(int index) override {
        QTabBar::tabInserted(index);
        replaceCloseButtons();
    }

private:
    TabGroup* group_;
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

// TT-02: the button that opens the panel, drawn as one more tab of the bar (the style's, or
// the theme's style sheet's), right after the last tab shown; current while the panel is open.
class OverflowTab : public QToolButton {
public:
    OverflowTab(QTabBar* bar, QWidget* parent) : QToolButton(parent), bar_(bar) { setAttribute(Qt::WA_Hover); }
    bool open = false;
    QColor ink;  // the tabs' names' colour; invalid: the bar's palette

    QSize sizeHint() const override {
        const QStyleOptionTab opt = option(QRect());
        const QFontMetrics fm(bar_->font());
        const QSize contents(fm.horizontalAdvance(text()) + kChevron + kGap, std::max(fm.height(), kChevron));
        QSize size = bar_->style()->sizeFromContents(QStyle::CT_TabBarTab, &opt, contents, bar_);
        if (bar_->count() > 0) size.setHeight(std::max(size.height(), bar_->tabRect(bar_->currentIndex() >= 0 ? bar_->currentIndex() : 0).height()));
        return size;
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        QStyleOptionTab opt = option(rect());
        opt.text.clear();
        opt.icon = QIcon();
        bar_->style()->drawControl(QStyle::CE_TabBarTabShape, &opt, &painter, bar_);
        // The chevron and how many, centred, in the colour of the tabs' names.
        const QColor colour = ink.isValid() ? ink : bar_->palette().color(QPalette::WindowText);
        painter.setFont(bar_->font());
        painter.setPen(colour);
        const QFontMetrics fm(bar_->font());
        const int textWidth = fm.horizontalAdvance(text());
        const int contentWidth = kChevron + kGap + textWidth;
        const int x = (width() - contentWidth) / 2;
        const QPixmap arrow = icon().pixmap(QSize(kChevron, kChevron), devicePixelRatioF());
        painter.drawPixmap(QPoint(x, (height() - kChevron) / 2), arrow);
        painter.drawText(QRect(x + kChevron + kGap, 0, textWidth + 2, height()), Qt::AlignLeft | Qt::AlignVCenter, text());
    }

private:
    QStyleOptionTab option(const QRect& rect) const {
        QStyleOptionTab opt;
        opt.initFrom(bar_);
        opt.rect = rect;
        opt.shape = bar_->shape();
        opt.documentMode = bar_->documentMode();
        opt.position = QStyleOptionTab::End;
        opt.text = text();
        opt.icon = icon();
        opt.iconSize = QSize(12, 12);
        opt.state = QStyle::State_Enabled;
        if (underMouse()) opt.state |= QStyle::State_MouseOver;
        if (open) opt.state |= QStyle::State_Selected;
        return opt;
    }

    static constexpr int kChevron = 12;
    static constexpr int kGap = 6;
    QTabBar* bar_;
};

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

// TT-06: the logo in grey, faint, centred where the documents go.
class EmptyEditor : public QWidget {
public:
    explicit EmptyEditor(TabGroup* group) : QWidget(group), group_(group) {
        setObjectName(QStringLiteral("emptyEditor"));
        setAccessibleName(QCoreApplication::translate("TabGroup", "No open documents"));
    }

protected:
    void paintEvent(QPaintEvent*) override {
        const int side = std::min({width(), height()}) * 2 / 5;
        const int size = std::clamp(side, 0, 280);
        if (size < 48) return;  // too small to say anything
        const qreal ratio = devicePixelRatioF();
        const int pixels = qRound(size * ratio);
        if (logo_.width() != pixels) {
            QImage image(pixels, pixels, QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            QSvgRenderer svg(QStringLiteral(":/logo/plumacode.svg"));
            QPainter painter(&image);
            svg.render(&painter);
            painter.end();
            // Grey, keeping each pixel's alpha: a watermark, not a picture.
            image = image.convertToFormat(QImage::Format_ARGB32);
            for (int y = 0; y < image.height(); ++y) {
                auto* line = reinterpret_cast<QRgb*>(image.scanLine(y));
                for (int x = 0; x < image.width(); ++x) {
                    const int grey = qGray(line[x]);
                    line[x] = qRgba(grey, grey, grey, qAlpha(line[x]));
                }
            }
            logo_ = image;
            logo_.setDevicePixelRatio(ratio);
        }
        QPainter painter(this);
        // Fainter over a light background, where grey stands out more.
        painter.setOpacity(palette().color(QPalette::Window).lightness() > 128 ? 0.12 : 0.16);
        painter.drawImage(QPoint((width() - size) / 2, (height() - size) / 2), logo_);
    }
    void mouseDoubleClickEvent(QMouseEvent*) override { emit group_->emptyDoubleClicked(); }

private:
    TabGroup* group_;
    QImage logo_;
};

}  // namespace

TabGroup::TabGroup(QWidget* parent) : QTabWidget(parent) {
    auto* bar = new FitTabBar(this);
    bar->setObjectName(QStringLiteral("qt_tabwidget_tabbar"));  // the name Qt gives its own (GroupGrid looks for it)
    setTabBar(bar);
    setElideMode(Qt::ElideNone);  // names whole: what does not fit goes to the panel
    setUsesScrollButtons(false);
    button_ = new OverflowTab(bar, this);
    button_->setObjectName(QStringLiteral("tabOverflowButton"));
    button_->setFocusPolicy(Qt::NoFocus);
    button_->setCursor(Qt::ArrowCursor);
    button_->hide();
    connect(button_, &QToolButton::clicked, this, [this] { overflowShown() ? hideOverflow() : showOverflow(); });

    tabBar()->setAcceptDrops(true);  // a tab dragged from the panel
    tabBar()->installEventFilter(this);
    connect(tabBar(), &QTabBar::currentChanged, this, &TabGroup::scheduleFit);
    connect(tabBar(), &QTabBar::tabMoved, this, &TabGroup::scheduleFit);

    empty_ = new EmptyEditor(this);
    updateEmpty();
}

void TabGroup::updateEmpty() {
    const bool shown = count() == 0;
    if (shown) {
        // Over the pages' area, under the bar.
        if (auto* stack = findChild<QStackedWidget*>(QString(), Qt::FindDirectChildrenOnly))
            empty_->setGeometry(stack->geometry());
        else
            empty_->setGeometry(rect());
        empty_->raise();
    }
    empty_->setVisible(shown);
}

void TabGroup::resizeEvent(QResizeEvent* event) {
    QTabWidget::resizeEvent(event);
    updateEmpty();
    fitTabs();
}

void TabGroup::tabInserted(int index) {
    QTabWidget::tabInserted(index);
    updateEmpty();
    scheduleFit();
}

void TabGroup::tabRemoved(int index) {
    QTabWidget::tabRemoved(index);
    updateEmpty();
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
    static_cast<FitTabBar*>(tabBar())->replaceCloseButtons();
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
    // Shown first, so that the current tab is never hidden (QTabBar would choose another). Only
    // the tabs that change: QTabBar::setTabVisible() with the same value clears the bar's need
    // to lay its tabs out again, which an earlier change had set, and leaves their places stale.
    for (int i = first; i <= last; ++i)
        if (!bar->isTabVisible(i)) bar->setTabVisible(i, true);
    for (int i = 0; i < n; ++i)
        if ((i < first || i > last) && bar->isTabVisible(i)) bar->setTabVisible(i, false);
    // QTabBar::setTabVisible() does not tell the group that the bar's size changed: without
    // this, the bar keeps its old width and cuts the tabs shown, or leaves room unused.
    bar->updateGeometry();
    QEvent relayout(QEvent::LayoutRequest);
    QTabWidget::event(&relayout);
    // Nor does it scroll the bar back: it keeps the offset it had while narrower, and the first
    // tabs shown would be off to the left. A resize lays the tabs out and scrolls to the start
    // (all the tabs shown fit).
    QResizeEvent resize(bar->size(), bar->size());
    QCoreApplication::sendEvent(bar, &resize);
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
    auto* tab = static_cast<OverflowTab*>(button_);
    tab->open = overflowShown();
    button_->setText(QString::number(hidden));
    tab->ink = tab->open ? currentText_ : text_;
    button_->setIcon(chevron(tab->ink.isValid() ? tab->ink : tabBar()->palette().color(QPalette::WindowText), devicePixelRatioF()));
    const QString tip = tr("Tabs that do not fit: %1").arg(hidden);
    button_->setToolTip(tip);
    button_->setAccessibleName(tip);
    button_->show();
    placeButton();
    button_->update();
}

void TabGroup::setTabTextColours(const QColor& text, const QColor& current) {
    text_ = text;
    currentText_ = current;
    if (button_->isVisible()) updateButton();
    for (QAbstractButton* close : tabBar()->findChildren<QAbstractButton*>(Qt::FindDirectChildrenOnly)) close->update();
}

// Right after the last tab shown, as tall as the bar.
void TabGroup::placeButton() {
    if (!button_->isVisible()) return;
    const QRect bar = tabBar()->geometry();
    int right = 0;
    for (int i = 0; i < count(); ++i)
        if (tabBar()->isTabVisible(i)) right = std::max(right, tabBar()->tabRect(i).right() + 1);
    const int width = button_->sizeHint().width();
    const int x = std::min(bar.left() + right, std::max(0, contentsRect().right() + 1 - width));
    button_->setGeometry(x, bar.top(), width, bar.height());
    button_->raise();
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
    updateButton();  // drawn as the current tab while open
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
    if (button_->isVisible()) updateButton();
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
    if ((event->type() == QEvent::Resize || event->type() == QEvent::Move) && watched == tabBar()) placeButton();
    // A click elsewhere closes the panel. The same press reaches the window (a QWindow, not a
    // widget) first: only the widget it goes to says where it is.
    if (event->type() == QEvent::MouseButtonPress && overflowShown() && watched->isWidgetType()) {
        auto* target = static_cast<QWidget*>(watched);
        const bool inside = panel_->isAncestorOf(target) || target == panel_ || target == button_;
        if (!inside) hideOverflow();
    }
    return QTabWidget::eventFilter(watched, event);
}

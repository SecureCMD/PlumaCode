// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/GroupGrid.h"

#include <QJsonArray>
#include <QMouseEvent>
#include <QSet>
#include <QSplitter>
#include <QSplitterHandle>
#include <QTabWidget>

#include <algorithm>
#include <numeric>

namespace {

constexpr int kMinimumSize = 60;   // what resize() leaves a neighbour, in pixels
constexpr int kMaxDepth = 8;       // a saved tree deeper than this is not valid
constexpr int kMaxGroups = 32;

// G-06: double-clicking a handle shares the space equally.
class GridHandle : public QSplitterHandle {
public:
    GridHandle(Qt::Orientation orientation, QSplitter* parent, std::function<void()> onDoubleClick)
        : QSplitterHandle(orientation, parent), onDoubleClick_(std::move(onDoubleClick)) {}

protected:
    void mouseDoubleClickEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton && onDoubleClick_) onDoubleClick_();
    }

private:
    std::function<void()> onDoubleClick_;
};

class GridSplitter : public QSplitter {
public:
    GridSplitter(Qt::Orientation orientation, QWidget* parent, std::function<void()> onDoubleClick)
        : QSplitter(orientation, parent), onDoubleClick_(std::move(onDoubleClick)) {
        setChildrenCollapsible(false);
    }

protected:
    QSplitterHandle* createHandle() override { return new GridHandle(orientation(), this, onDoubleClick_); }

private:
    std::function<void()> onDoubleClick_;
};

Qt::Orientation orientationOf(GroupGrid::Side side) {
    return side == GroupGrid::Side::Left || side == GroupGrid::Side::Right ? Qt::Horizontal : Qt::Vertical;
}

bool forward(GroupGrid::Side side) {
    return side == GroupGrid::Side::Right || side == GroupGrid::Side::Down;
}

// Sizes that a splitter not yet laid out (all zero) can still share out.
QList<int> usable(QList<int> sizes) {
    if (std::accumulate(sizes.begin(), sizes.end(), 0) <= 0) std::fill(sizes.begin(), sizes.end(), 100);
    return sizes;
}

bool validNode(const QJsonObject& node, int depth, QSet<int>& groups) {
    if (depth > kMaxDepth) return false;
    if (node.contains(QStringLiteral("group"))) {
        const QJsonValue v = node.value(QStringLiteral("group"));
        if (!v.isDouble()) return false;
        const int n = v.toInt(-1);
        if (n < 0 || n >= kMaxGroups || groups.contains(n)) return false;
        groups.insert(n);
        return true;
    }
    const QString split = node.value(QStringLiteral("split")).toString();
    if (split != QLatin1String("h") && split != QLatin1String("v")) return false;
    const QJsonArray children = node.value(QStringLiteral("children")).toArray();
    if (children.size() < 2) return false;
    for (const QJsonValue& child : children)
        if (!child.isObject() || !validNode(child.toObject(), depth + 1, groups)) return false;
    return true;
}

// Lays the splitters out now, rather than when their posted layout requests arrive: what
// follows (a click, the focus, a test) sees the new geometry.
void relayout(QWidget* w) {
    if (auto* outer = qobject_cast<QSplitter*>(w->parentWidget()); outer && w->isVisible()) {
        outer->refresh();  // the window around the grid (it may not have laid the grid out yet)
    }
    auto* splitter = qobject_cast<QSplitter*>(w);
    if (!splitter) return;
    splitter->refresh();
    for (int i = 0; i < splitter->count(); ++i) relayout(splitter->widget(i));
}

QJsonObject leaf(int n) {
    return {{QStringLiteral("group"), n}};
}

QJsonObject splitOf(const char* orientation, const QJsonArray& children) {
    return {{QStringLiteral("split"), QLatin1String(orientation)}, {QStringLiteral("children"), children}};
}

}  // namespace

GroupGrid::GroupGrid(QTabWidget* first, QWidget* parent) : QObject(parent) {
    root_ = newSplitter(Qt::Horizontal, parent);
    root_->addWidget(first);
}

QWidget* GroupGrid::widget() const {
    return root_;
}

QSplitter* GroupGrid::newSplitter(Qt::Orientation orientation, QWidget* parent) {
    return new GridSplitter(orientation, parent, [this] { equalize(); });
}

QSplitter* GroupGrid::splitterOf(const QWidget* w) const {
    if (!w || w == root_) return nullptr;
    return qobject_cast<QSplitter*>(w->parentWidget());
}

void GroupGrid::collect(QWidget* w, QList<QTabWidget*>& out) const {
    if (auto* group = qobject_cast<QTabWidget*>(w)) {
        out.append(group);
    } else if (auto* splitter = qobject_cast<QSplitter*>(w)) {
        for (int i = 0; i < splitter->count(); ++i) collect(splitter->widget(i), out);
    }
}

QList<QTabWidget*> GroupGrid::groups() const {
    QList<QTabWidget*> out;
    collect(root_, out);
    return out;
}

void GroupGrid::split(QTabWidget* group, QTabWidget* added, Side side) {
    QSplitter* parent = splitterOf(group);
    if (!parent || !added) return;
    setMaximized(nullptr);
    const Qt::Orientation orientation = orientationOf(side);
    const int index = parent->indexOf(group);
    if (parent->count() == 1) parent->setOrientation(orientation);
    QList<int> sizes = usable(parent->sizes());
    if (parent->orientation() == orientation) {
        const int size = sizes[index];
        const int at = forward(side) ? index + 1 : index;
        parent->insertWidget(at, added);
        added->show();
        sizes[index] = size - size / 2;
        sizes.insert(at, size / 2);
        parent->setSizes(sizes);
    } else {
        // A splitter across takes the group's place, with the group and the new one in it.
        QSplitter* across = newSplitter(orientation);
        parent->replaceWidget(index, across);
        across->addWidget(forward(side) ? group : added);
        across->addWidget(forward(side) ? added : group);
        across->setSizes({100, 100});
        group->show();
        added->show();
        across->show();
        parent->setSizes(sizes);
    }
    relayout(root_);
}

bool GroupGrid::remove(QTabWidget* group) {
    QSplitter* parent = splitterOf(group);
    if (!parent || count() <= 1) return false;
    setMaximized(nullptr);
    group->hide();
    group->setParent(nullptr);
    collapse(parent);
    relayout(root_);
    return true;
}

void GroupGrid::flatten(QSplitter* parent, QSplitter* child) {
    // `child` runs the same way as `parent`: its widgets go straight into `parent`.
    const int index = parent->indexOf(child);
    QList<int> sizes = usable(parent->sizes());
    const int total = sizes.takeAt(index);
    const QList<int> inner = usable(child->sizes());
    const int innerTotal = std::max(1, std::accumulate(inner.begin(), inner.end(), 0));
    QList<QWidget*> widgets;
    for (int i = 0; i < child->count(); ++i) widgets.append(child->widget(i));
    for (int i = 0; i < widgets.size(); ++i) {
        parent->insertWidget(index + i, widgets[i]);
        widgets[i]->show();
        sizes.insert(index + i, std::max(1, total * inner.value(i) / innerTotal));
    }
    child->hide();
    child->setParent(nullptr);
    child->deleteLater();
    parent->setSizes(sizes);
}

void GroupGrid::collapse(QSplitter* splitter) {
    if (splitter != root_ && splitter->count() == 1) {
        QWidget* only = splitter->widget(0);
        QSplitter* parent = splitterOf(splitter);
        const int index = parent->indexOf(splitter);
        const QList<int> sizes = parent->sizes();
        parent->replaceWidget(index, only);
        only->show();
        splitter->deleteLater();
        parent->setSizes(sizes);
        if (auto* inner = qobject_cast<QSplitter*>(only); inner && inner->orientation() == parent->orientation())
            flatten(parent, inner);
        return;
    }
    if (splitter == root_ && root_->count() == 1) {
        if (auto* inner = qobject_cast<QSplitter*>(root_->widget(0))) {
            root_->setOrientation(inner->orientation());
            flatten(root_, inner);
        }
    }
}

QTabWidget* GroupGrid::descend(QWidget* w, Side side, const QWidget* from) const {
    while (auto* splitter = qobject_cast<QSplitter*>(w)) {
        if (splitter->count() == 0) return nullptr;
        if (splitter->orientation() == orientationOf(side)) {
            // Coming from the left, the nearest is its first widget; from the right, its last.
            w = splitter->widget(forward(side) ? 0 : splitter->count() - 1);
            continue;
        }
        // Across: the one in line with `from`, if the window is laid out.
        QWidget* best = splitter->widget(0);
        if (root_->isVisible() && from) {
            const QPoint centre = from->mapTo(root_, from->rect().center());
            for (int i = 0; i < splitter->count(); ++i) {
                QWidget* child = splitter->widget(i);
                const QRect r(child->mapTo(root_, QPoint(0, 0)), child->size());
                const bool inLine = splitter->orientation() == Qt::Horizontal
                                        ? centre.x() >= r.left() && centre.x() <= r.right()
                                        : centre.y() >= r.top() && centre.y() <= r.bottom();
                if (inLine) {
                    best = child;
                    break;
                }
            }
        }
        w = best;
    }
    return qobject_cast<QTabWidget*>(w);
}

QTabWidget* GroupGrid::neighbour(QTabWidget* group, Side side) const {
    QWidget* w = group;
    for (QSplitter* parent = splitterOf(w); parent; w = parent, parent = splitterOf(w)) {
        if (parent->orientation() != orientationOf(side) || parent->count() < 2) continue;
        const int next = parent->indexOf(w) + (forward(side) ? 1 : -1);
        if (next >= 0 && next < parent->count()) return descend(parent->widget(next), side, group);
    }
    return nullptr;
}

GroupGrid::Drop GroupGrid::dropAt(const QPoint& pos) const {
    for (QTabWidget* group : groups()) {
        if (!group->isVisible()) continue;
        const QRect r(group->mapTo(root_, QPoint(0, 0)), group->size());
        if (!r.contains(pos)) continue;
        Drop drop{group, std::nullopt};
        // Over the tabs, or in the middle: into the group. Within a quarter of an edge: beside.
        const QWidget* bar = group->findChild<QWidget*>(QStringLiteral("qt_tabwidget_tabbar"));
        if (bar && pos.y() < r.top() + bar->height()) return drop;
        const double left = double(pos.x() - r.left()) / std::max(1, r.width());
        const double top = double(pos.y() - r.top()) / std::max(1, r.height());
        const double nearest = std::min({left, 1 - left, top, 1 - top});
        if (nearest >= 0.25) return drop;
        if (nearest == left) drop.side = Side::Left;
        else if (nearest == 1 - left) drop.side = Side::Right;
        else if (nearest == top) drop.side = Side::Up;
        else drop.side = Side::Down;
        return drop;
    }
    return {};
}

QRect GroupGrid::dropArea(const Drop& drop) const {
    if (!drop.group) return {};
    const QRect r(drop.group->mapTo(root_, QPoint(0, 0)), drop.group->size());
    if (!drop.side) return r;
    switch (*drop.side) {
    case Side::Left: return r.adjusted(0, 0, -r.width() / 2, 0);
    case Side::Right: return r.adjusted(r.width() / 2, 0, 0, 0);
    case Side::Up: return r.adjusted(0, 0, 0, -r.height() / 2);
    case Side::Down: return r.adjusted(0, r.height() / 2, 0, 0);
    }
    return r;
}

void GroupGrid::equalize() {
    setMaximized(nullptr);
    std::function<void(QWidget*)> share = [&](QWidget* w) {
        auto* splitter = qobject_cast<QSplitter*>(w);
        if (!splitter) return;
        const QList<int> sizes = usable(splitter->sizes());
        const int total = std::accumulate(sizes.begin(), sizes.end(), 0);
        splitter->setSizes(QList<int>(splitter->count(), std::max(1, total / std::max(1, int(splitter->count())))));
        for (int i = 0; i < splitter->count(); ++i) share(splitter->widget(i));
    };
    share(root_);
}

void GroupGrid::resize(QTabWidget* group, int pixels) {
    setMaximized(nullptr);
    QWidget* w = group;
    QSplitter* parent = splitterOf(w);
    while (parent && parent->count() < 2) {
        w = parent;
        parent = splitterOf(w);
    }
    if (!parent) return;
    QList<int> sizes = parent->sizes();
    const int index = parent->indexOf(w);
    const int other = index + 1 < sizes.size() ? index + 1 : index - 1;
    int change = pixels;
    if (change > 0) change = std::min(change, std::max(0, sizes[other] - kMinimumSize));
    else change = -std::min(-change, std::max(0, sizes[index] - kMinimumSize));
    sizes[index] += change;
    sizes[other] -= change;
    parent->setSizes(sizes);
}

void GroupGrid::setMaximized(QTabWidget* group) {
    if (maximized_ == group) return;
    if (maximized_ || !hiddenForMaximized_.isEmpty()) {
        for (const QPointer<QWidget>& w : std::as_const(hiddenForMaximized_))
            if (w) w->show();
        for (auto it = sizesBeforeMaximized_.cbegin(); it != sizesBeforeMaximized_.cend(); ++it)
            if (groupsContain(it.key())) it.key()->setSizes(it.value());
        hiddenForMaximized_.clear();
        sizesBeforeMaximized_.clear();
        maximized_ = nullptr;
    }
    if (!group || !splitterOf(group) || count() < 2) return;
    maximized_ = group;
    QWidget* w = group;
    for (QSplitter* parent = splitterOf(w); parent; w = parent, parent = splitterOf(w)) {
        sizesBeforeMaximized_.insert(parent, parent->sizes());
        for (int i = 0; i < parent->count(); ++i) {
            QWidget* sibling = parent->widget(i);
            if (sibling == w || sibling->isHidden()) continue;
            sibling->hide();
            hiddenForMaximized_.append(sibling);
        }
    }
}

bool GroupGrid::groupsContain(QSplitter* splitter) const {
    for (QWidget* w = splitter; w; w = w->parentWidget())
        if (w == root_) return true;
    return false;
}

QList<int> GroupGrid::sizesOf(QSplitter* splitter) const {
    return sizesBeforeMaximized_.value(splitter, splitter->sizes());
}

QJsonObject GroupGrid::saveNode(QWidget* w, const QList<QTabWidget*>& order) const {
    if (auto* group = qobject_cast<QTabWidget*>(w)) return leaf(int(order.indexOf(group)));
    auto* splitter = qobject_cast<QSplitter*>(w);
    if (splitter->count() == 1) return saveNode(splitter->widget(0), order);
    QJsonArray children;
    QJsonArray sizes;
    for (int i = 0; i < splitter->count(); ++i) children.append(saveNode(splitter->widget(i), order));
    for (int size : sizesOf(splitter)) sizes.append(size);
    QJsonObject node = splitOf(splitter->orientation() == Qt::Horizontal ? "h" : "v", children);
    node.insert(QStringLiteral("sizes"), sizes);
    return node;
}

QJsonObject GroupGrid::save() const {
    return saveNode(root_, groups());
}

bool GroupGrid::isValid(const QJsonObject& tree) {
    QSet<int> groups;
    return validNode(tree, 0, groups);
}

QWidget* GroupGrid::build(const QJsonObject& node, const std::function<QTabWidget*(int)>& groupFor,
                          QList<QTabWidget*>& used) {
    if (node.contains(QStringLiteral("group"))) {
        QTabWidget* group = groupFor(node.value(QStringLiteral("group")).toInt());
        used.append(group);
        return group;
    }
    const bool columns = node.value(QStringLiteral("split")).toString() == QLatin1String("h");
    QSplitter* splitter = newSplitter(columns ? Qt::Horizontal : Qt::Vertical);
    for (const QJsonValue& child : node.value(QStringLiteral("children")).toArray())
        splitter->addWidget(build(child.toObject(), groupFor, used));
    return splitter;
}

void GroupGrid::applySizes(QWidget* w, const QJsonObject& node) {
    auto* splitter = qobject_cast<QSplitter*>(w);
    if (!splitter) return;
    const QJsonArray children = node.value(QStringLiteral("children")).toArray();
    const QJsonArray saved = node.value(QStringLiteral("sizes")).toArray();
    if (saved.size() == splitter->count()) {
        QList<int> sizes;
        for (const QJsonValue& v : saved) sizes.append(std::max(1, v.toInt()));
        splitter->setSizes(sizes);
    } else {
        splitter->setSizes(QList<int>(splitter->count(), 100));
    }
    for (int i = 0; i < splitter->count() && i < children.size(); ++i) applySizes(splitter->widget(i), children[i].toObject());
}

void GroupGrid::showAll(QWidget* w) {
    w->show();
    if (auto* splitter = qobject_cast<QSplitter*>(w))
        for (int i = 0; i < splitter->count(); ++i) showAll(splitter->widget(i));
}

bool GroupGrid::restore(const QJsonObject& tree, const std::function<QTabWidget*(int)>& groupFor,
                        QList<QTabWidget*>* left) {
    if (!isValid(tree)) return false;
    setMaximized(nullptr);
    const QList<QTabWidget*> before = groups();
    QList<QTabWidget*> used;
    QWidget* top = build(tree, groupFor, used);
    for (QTabWidget* group : before) {
        if (used.contains(group)) continue;
        group->hide();
        group->setParent(nullptr);
        if (left) left->append(group);
    }
    // What is still in the root is the old tree's splitters (now without groups), or `top`.
    for (int i = root_->count() - 1; i >= 0; --i) {
        QWidget* w = root_->widget(i);
        if (w == top) continue;
        w->hide();
        w->setParent(nullptr);
        w->deleteLater();
    }
    if (auto* splitter = qobject_cast<QSplitter*>(top)) {
        root_->setOrientation(splitter->orientation());
        while (splitter->count() > 0) root_->addWidget(splitter->widget(0));
        splitter->deleteLater();
    } else if (root_->indexOf(top) < 0) {
        root_->addWidget(top);
    }
    showAll(root_);
    applySizes(root_, tree);
    relayout(root_);
    return true;
}

QJsonObject GroupGrid::columns(int n) {
    if (n <= 1) return leaf(0);
    QJsonArray children;
    for (int i = 0; i < n; ++i) children.append(leaf(i));
    return splitOf("h", children);
}

QJsonObject GroupGrid::rows(int n) {
    if (n <= 1) return leaf(0);
    QJsonArray children;
    for (int i = 0; i < n; ++i) children.append(leaf(i));
    return splitOf("v", children);
}

QJsonObject GroupGrid::grid2x2() {
    return splitOf("h", {splitOf("v", {leaf(0), leaf(1)}), splitOf("v", {leaf(2), leaf(3)})});
}

QJsonObject GroupGrid::columnAndTwoRows() {
    return splitOf("h", {leaf(0), splitOf("v", {leaf(1), leaf(2)})});
}

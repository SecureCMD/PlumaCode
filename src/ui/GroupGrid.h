// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// G-01: the window's groups of tabs, laid out as a tree of splitters, as in VS Code. Each leaf
// is a group (a QTabWidget); each splitter divides its space in columns or in rows. Splitting
// a group puts the new one beside it; removing one gives its space back to its neighbours, and
// a splitter left with one child is replaced by that child.

#pragma once

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QPointer>

#include <functional>
#include <optional>

class QPoint;
class QRect;
class QSplitter;
class QTabWidget;
class QWidget;

class GroupGrid : public QObject {
    Q_OBJECT

public:
    enum class Side { Left, Right, Up, Down };

    // `first` is the first group; the grid lives in widget(), a child of `parent`.
    GroupGrid(QTabWidget* first, QWidget* parent);

    QWidget* widget() const;

    // The groups in the order of the tree (depth first): a column's groups top to bottom, then
    // the next column's.
    QList<QTabWidget*> groups() const;
    int count() const { return int(groups().size()); }

    // Puts `added` (not yet in the grid) beside `group`, on `side`, halving `group`'s space.
    void split(QTabWidget* group, QTabWidget* added, Side side);
    // Takes `group` out of the grid (not deleted: its parent becomes nullptr). The last group
    // cannot be taken out.
    bool remove(QTabWidget* group);

    // The group next to `group` on `side`, or nullptr if `group` is at that edge.
    QTabWidget* neighbour(QTabWidget* group, Side side) const;

    // G-04: where a tab dropped at `pos` (in widget() coordinates) goes: into a group, or into a
    // new group on one side of it (near that edge). No group if `pos` is on none.
    struct Drop {
        QTabWidget* group = nullptr;
        std::optional<Side> side;
    };
    Drop dropAt(const QPoint& pos) const;
    // The area that shows where it goes, in widget() coordinates.
    QRect dropArea(const Drop& drop) const;

    // G-06: every splitter shares its space equally.
    void equalize();
    // Makes `group` larger (or smaller with a negative `pixels`) along its splitter.
    void resize(QTabWidget* group, int pixels);
    // Shows only `group`, or every group again with nullptr.
    void setMaximized(QTabWidget* group);
    QTabWidget* maximized() const { return maximized_; }

    // G-09: the tree, with each group as its index in groups():
    // {"split": "h"|"v", "sizes": [...], "children": [...]} or {"group": n}.
    QJsonObject save() const;
    // Builds the tree again. `groupFor(n)` gives the group for leaf n; the groups in the grid
    // that it does not return are taken out (and returned in `left`, for the caller to empty).
    // False, leaving the grid as it was, if `tree` is not a valid tree.
    bool restore(const QJsonObject& tree, const std::function<QTabWidget*(int)>& groupFor, QList<QTabWidget*>* left);
    static bool isValid(const QJsonObject& tree);
    // The trees of the predefined layouts (G-08).
    static QJsonObject columns(int n);
    static QJsonObject rows(int n);
    static QJsonObject grid2x2();
    static QJsonObject columnAndTwoRows();

private:
    QSplitter* newSplitter(Qt::Orientation orientation, QWidget* parent = nullptr);
    void flatten(QSplitter* parent, QSplitter* child);
    QTabWidget* descend(QWidget* w, Side side, const QWidget* from) const;
    void showAll(QWidget* w);
    QSplitter* splitterOf(const QWidget* w) const;
    void collapse(QSplitter* splitter);
    void collect(QWidget* w, QList<QTabWidget*>& out) const;
    QJsonObject saveNode(QWidget* w, const QList<QTabWidget*>& order) const;
    QWidget* build(const QJsonObject& node, const std::function<QTabWidget*(int)>& groupFor, QList<QTabWidget*>& used);
    void applySizes(QWidget* w, const QJsonObject& node);
    QList<int> sizesOf(QSplitter* splitter) const;
    bool groupsContain(QSplitter* splitter) const;

    QSplitter* root_ = nullptr;
    QPointer<QTabWidget> maximized_;
    QList<QPointer<QWidget>> hiddenForMaximized_;
    QHash<QSplitter*, QList<int>> sizesBeforeMaximized_;
};

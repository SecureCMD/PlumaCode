// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// TT-01..03: a group of document tabs whose names are never cut short. The tabs that do not fit
// are hidden (a run of whole tabs that always holds the current one is shown) and listed in a
// panel that a button at the end of the bar opens; the button says how many there are. In the
// panel a click shows a tab; dragging one moves it among the others, or to the bar, where it
// goes where it is dropped.

#pragma once

#include <QColor>
#include <QPointer>
#include <QTabWidget>

class QFrame;
class QListWidget;
class QListWidgetItem;
class QMimeData;
class QToolButton;

class TabGroup : public QTabWidget {
    Q_OBJECT

public:
    explicit TabGroup(QWidget* parent = nullptr);

    // Shows the tabs that fit (the current one always), hides the rest; done by itself when the
    // group's size, its tabs or their names change.
    void fitTabs();
    // The tabs hidden now, in their order.
    QList<int> hiddenTabs() const;
    QToolButton* overflowButton() const { return button_; }
    // The colours of the tabs' names (the theme's), for the button's chevron: of the other
    // tabs, and of the current one (the button while the panel is open).
    void setTabTextColours(const QColor& text, const QColor& current);
    // That colour (invalid without a theme's: the style's then), for the tabs' close buttons.
    QColor tabTextColour(bool current) const { return current ? currentText_ : text_; }

    // The panel with the hidden tabs, under the button; its list.
    void showOverflow();
    void hideOverflow();
    bool overflowShown() const;
    QListWidget* overflowList() const { return list_; }

    // A tab dragged from the panel, in the drag's data: which one (its widget's address).
    static constexpr const char* kTabMime = "application/x-plumacode-overflow-tab";
    // The tab of this group a drag carries, if any; `tab` dropped on the bar at `pos`, where
    // it goes, made current.
    QWidget* draggedTab(const QMimeData* mime) const;
    void dropTab(QWidget* tab, const QPoint& pos);

    // Moves the tab at `from` to `to` (as QTabBar::moveTab).
    void moveTabTo(int from, int to);
    // Where a tab dropped on the bar at `pos` (the bar's coordinates) goes.
    int dropIndexAt(const QPoint& pos) const;

    // TT-06: with no tabs, the group shows PlumaCode's logo, faint, as VS Code does; a double
    // click there asks for a new document.
    QWidget* emptyView() const { return empty_; }

signals:
    void emptyDoubleClicked();

protected:
    void resizeEvent(QResizeEvent* event) override;
    void tabInserted(int index) override;
    void tabRemoved(int index) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void scheduleFit();
    void fillList();
    void listRowMoved();
    void updateButton();
    void updateEmpty();
    void placeButton();
    QWidget* listTab(const QListWidgetItem* item) const;

    QToolButton* button_ = nullptr;
    QPointer<QFrame> panel_;
    QListWidget* list_ = nullptr;
    QColor text_;
    QColor currentText_;
    int first_ = 0;  // the first tab shown, kept while the current one stays in view
    QWidget* empty_ = nullptr;  // the logo shown while the group has no tabs
    bool fitting_ = false;
    bool fitPending_ = false;
};

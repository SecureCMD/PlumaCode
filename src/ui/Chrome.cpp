// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/Chrome.h"

#include <QHash>
#include <QRegularExpression>

namespace chrome {

namespace {

QString hex(plumacode::Rgb rgb) {
    return QStringLiteral("#%1").arg(rgb, 6, 16, QLatin1Char('0'));
}

// Square, flat and framed with double lines where a text-mode screen drew ═ and ║. ${name}
// stands for a colour of the theme; ${font} for the font rule.
constexpr const char* kSheet = R"(
* { ${font} }

QMenuBar { background: ${menu}; color: ${menuText}; }
QMenuBar::item { background: transparent; padding: 1px 8px; }
QMenuBar::item:selected { background: ${menuText}; color: ${menu}; }
QMenu { background: ${menu}; color: ${menuText}; border: 3px double ${menuText}; }
QMenu::item { padding: 1px 16px; }
QMenu::item:selected { background: ${menuText}; color: ${menu}; }
QMenu::item:disabled { color: #555555; }
QMenu::separator { height: 1px; background: ${menuText}; margin: 3px 6px; }
/* MB-04: the clock and whatever else is at the right of the menu bar. */
MenuBarExtras, MenuBarExtras QLabel { background: transparent; color: ${menuText}; }

QTabWidget { background: ${background}; }
QTabWidget::pane { border: none; top: -1px; }
/* G-14: the groups' frames; the current one apart when the window is split. */
QTabWidget > QStackedWidget { border: 3px double ${border}; background: ${background}; }
QTabWidget[activeGroup="true"] > QStackedWidget { border-color: ${activeBorder}; }
QTabBar { background: ${background}; qproperty-drawBase: 0; }
QTabBar::tab { background: ${background}; color: ${text}; border: none; padding: 2px 12px; margin: 0px; }
QTabBar::tab:selected { background: ${activeTab}; color: ${activeTabText}; }
QTabBar::tab:hover:!selected { color: ${fieldText}; }
QTabBar::close-button { subcontrol-position: right; }

QTreeView, QListView, QListWidget, QTableView {
    background: ${background}; color: ${text}; border: none; outline: none;
    selection-background-color: ${highlight}; selection-color: ${highlightText};
    alternate-background-color: ${background};
}
QTreeView::item:selected, QListView::item:selected, QListWidget::item:selected {
    background: ${highlight}; color: ${highlightText};
}
QHeaderView::section { background: ${background}; color: ${text}; border: none; padding: 1px 4px; }
SideBar, RepositoriesPanel { background: ${background}; border-right: 3px double ${border}; }
SideBar QLabel, RepositoriesPanel QLabel { color: ${text}; background: transparent; }

FindBar, GoToLineBar, FindInFilesPanel, QuickPanel, InfoBar, QDialog, QMessageBox {
    background: ${panel}; color: ${panelText};
}
QuickPanel, InfoBar { border: 3px double ${panelText}; }
FindBar QLabel, GoToLineBar QLabel, FindInFilesPanel QLabel, QuickPanel QLabel, InfoBar QLabel,
QDialog QLabel, QMessageBox QLabel, QCheckBox, QRadioButton { color: ${panelText}; background: transparent; }

QLineEdit, QComboBox, QSpinBox, QPlainTextEdit {
    background: ${field}; color: ${fieldText}; border: 1px solid ${panelText}; border-radius: 0px;
    padding: 1px 3px; selection-background-color: ${highlight}; selection-color: ${highlightText};
}
QComboBox QAbstractItemView { background: ${field}; color: ${fieldText}; }

QPushButton, FindBar QToolButton, GoToLineBar QToolButton, FindInFilesPanel QToolButton,
InfoBar QToolButton, InfoBar QPushButton {
    background: ${button}; color: ${buttonText}; border: none; border-radius: 0px; padding: 1px 8px;
}
QPushButton:hover, FindBar QToolButton:hover, GoToLineBar QToolButton:hover,
FindInFilesPanel QToolButton:hover, InfoBar QToolButton:hover { color: ${fieldText}; }
QPushButton:pressed, QPushButton:default:focus, FindBar QToolButton:checked,
FindInFilesPanel QToolButton:checked { background: ${highlight}; color: ${highlightText}; }

/* B-23: the filters on the results, a list on the panel: no buttons' background. */
FindInFilesPanel QPushButton#resultFilter, FindInFilesPanel QToolButton#removeResultFilter,
FindInFilesPanel QToolButton#clearResultFilters {
    background: transparent; color: ${panelText}; padding: 1px 4px;
}
FindInFilesPanel QPushButton#resultFilter:hover, FindInFilesPanel QToolButton#removeResultFilter:hover,
FindInFilesPanel QToolButton#clearResultFilters:hover {
    background: ${field}; color: ${fieldText};
}

QStatusBar { background: ${statusBar}; color: ${statusBarText}; border: none; }
QStatusBar::item { border: none; }
QStatusBar QLabel, QStatusBar QToolButton { color: ${statusBarText}; }

/* K-03: the zone with the focus, framed apart (the groups have activeGroup). */
SideBar[zoneFocus="true"], RepositoriesPanel[zoneFocus="true"] { border: 3px double ${activeBorder}; }
StatusBar[zoneFocus="true"] { border-top: 1px solid ${activeBorder}; }
StatusBar QToolButton:focus { background: ${highlight}; color: ${highlightText}; }
FindInFilesPanel[zoneFocus="true"] { border: 3px double ${panelText}; }

/* K-06: the function keys, as in Norton Commander: the key in white, what it does in black
   on cyan. */
FunctionKeyBar { background: ${background}; }
FunctionKeyBar QLabel#functionKeyName { color: ${fieldText}; background: transparent; padding: 0px 2px; }
FunctionKeyBar QToolButton#functionKeyLabel { background: ${highlight}; color: ${highlightText}; border: none;
                                              border-radius: 0px; padding: 0px 6px; }
FunctionKeyBar QToolButton#functionKeyLabel:hover { background: ${highlightText}; color: ${highlight}; }

/* WS-10: the start screen of an empty window. */
#startScreen { background: ${background}; }
#startScreen QLabel { color: ${fieldText}; background: transparent; }

QSplitter::handle { background: ${border}; }
QSplitter::handle:horizontal { width: 1px; }
QSplitter::handle:vertical { height: 1px; }

QScrollBar:vertical { background: ${scrollBar}; width: ${scrollBarWidth}px; margin: 0px; border: none; }
QScrollBar:horizontal { background: ${scrollBar}; height: ${scrollBarWidth}px; margin: 0px; border: none; }
QScrollBar::handle { background: ${scrollBarHandle}; border: none; }
QScrollBar::handle:vertical { min-height: 16px; }
QScrollBar::handle:horizontal { min-width: 16px; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0px; height: 0px; border: none; background: none; }
QScrollBar::add-page, QScrollBar::sub-page { background: none; }
QAbstractScrollArea::corner { background: ${scrollBar}; border: none; }

QToolTip { background: ${panel}; color: ${panelText}; border: 1px solid ${panelText}; }
)";

}  // namespace

QString styleSheet(const plumacode::Theme::Ui& ui) {
    if (!ui.styled) return {};
    QString font;
    if (!ui.fontFamily.isEmpty()) font += QStringLiteral("font-family: \"%1\"; ").arg(ui.fontFamily);
    if (ui.fontSize > 0) font += QStringLiteral("font-size: %1px; ").arg(qRound(ui.fontSize));
    const QHash<QString, QString> values{
        {QStringLiteral("font"), font},
        {QStringLiteral("background"), hex(ui.background)},
        {QStringLiteral("text"), hex(ui.text)},
        {QStringLiteral("highlight"), hex(ui.highlight)},
        {QStringLiteral("highlightText"), hex(ui.highlightText)},
        {QStringLiteral("panel"), hex(ui.panel)},
        {QStringLiteral("panelText"), hex(ui.panelText)},
        {QStringLiteral("field"), hex(ui.field)},
        {QStringLiteral("fieldText"), hex(ui.fieldText)},
        {QStringLiteral("button"), hex(ui.button)},
        {QStringLiteral("buttonText"), hex(ui.buttonText)},
        {QStringLiteral("activeTab"), hex(ui.activeTab)},
        {QStringLiteral("activeTabText"), hex(ui.activeTabText)},
        {QStringLiteral("statusBar"), hex(ui.statusBar)},
        {QStringLiteral("statusBarText"), hex(ui.statusBarText)},
        {QStringLiteral("menu"), hex(ui.menu)},
        {QStringLiteral("menuText"), hex(ui.menuText)},
        {QStringLiteral("border"), hex(ui.border)},
        {QStringLiteral("activeBorder"), hex(ui.activeBorder)},
        {QStringLiteral("scrollBar"), hex(ui.scrollBarColor())},
        {QStringLiteral("scrollBarHandle"), hex(ui.scrollBarHandleColor())},
        {QStringLiteral("scrollBarWidth"), QString::number(qRound(ui.scrollBarWidth))},
    };
    QString sheet = QString::fromLatin1(kSheet);
    static const QRegularExpression placeholder(QStringLiteral(R"(\$\{(\w+)\})"));
    QString out;
    qsizetype last = 0;
    for (auto it = placeholder.globalMatch(sheet); it.hasNext();) {
        const QRegularExpressionMatch m = it.next();
        out += QStringView(sheet).sliced(last, m.capturedStart() - last);
        out += values.value(m.captured(1));
        last = m.capturedEnd();
    }
    out += QStringView(sheet).sliced(last);
    return out;
}

QString ticks() {
    return QStringLiteral(
        "QTreeView::indicator, QListView::indicator {"
        " width: 10px; height: 10px; border: 1px solid palette(text); background: transparent; }"
        "QTreeView::indicator:checked, QListView::indicator:checked { background: palette(text); }"
        "QTreeView::indicator:indeterminate, QListView::indicator:indeterminate {"
        " background: qlineargradient(x1:0, y1:0, x2:1, y2:1, stop:0 palette(text), stop:0.5 palette(text),"
        " stop:0.51 transparent, stop:1 transparent); }"
        "QTreeView::indicator:disabled, QListView::indicator:disabled { border-color: palette(mid); }");
}

}  // namespace chrome

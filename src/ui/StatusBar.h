// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QPointer>
#include <QStatusBar>

#include <optional>

#include "core/MathExpression.h"
#include "core/TextFile.h"

class DocumentTab;
namespace plumacode::remote {
class Connection;
}
class QLabel;
class QMenu;
class QToolButton;

// U-02: caret position, indentation, encoding, line endings and language of the current
// document. Each field except the position opens a menu to change it (F-03, L-02).
class StatusBar : public QStatusBar {
    Q_OBJECT

public:
    explicit StatusBar(QWidget* parent = nullptr);
    ~StatusBar() override;

    void setDocument(DocumentTab* tab);
    // R-05, R-23: the server of the window's folder, if it is on one: its name and the state of
    // the connection, with "Reconnect" and "Disconnect". nullptr hides it.
    void setConnection(plumacode::remote::Connection* connection);
    // GT-05: the git branch of the window's folder ("" hides it); a click asks for another.
    void setBranch(const QString& text, const QString& toolTip);
    QString branchText() const;
    // GT-45: who changed the caret's line ("" hides it); a click shows the commit.
    void setBlame(const QString& text, const QString& toolTip);
    QString blameText() const;
    // RM-03: PlumaCode's CPU and memory ("CPU 3% · 182 MB"), sampled while shown; a click
    // opens the Resource Monitor.
    void setResourceUsageVisible(bool visible);
    QString resourceUsageText() const;

    // MA-01: the result of the selected expression ("= 42"), as in Notepad3; a click copies it,
    // and its menu shows it in hexadecimal or binary. Off: never shown.
    void setMath(bool on, plumacode::math::Decimal decimal);
    QString mathText() const;
    QString mathResult() const { return mathResult_; }
    void setMathOutput(plumacode::math::Output output);
    // The menus, shared with the main window's menu bar.
    QMenu* indentationMenu() const { return indentationMenu_; }
    QMenu* encodingMenu() const { return encodingMenu_; }
    QMenu* lineEndingMenu() const { return lineEndingMenu_; }
    QMenu* languageMenu() const { return languageMenu_; }

    // Text of each field (tests).
    QString positionText() const;
    QString indentationText() const;
    QString encodingText() const;
    QString lineEndingText() const;
    QString languageText() const;
    QString connectionText() const;

    QString markdownModeText() const;
    // LV-01: "Editor | Large File", the view of a text document; the one it is in, checked.
    QWidget* viewSwitch() const { return viewSwitch_; }
    QToolButton* editorViewButton() const { return editorView_; }
    QToolButton* largeViewButton() const { return largeView_; }

signals:
    // MD-02: the Markdown field was clicked (live preview <-> source).
    void markdownModeToggleRequested();
    // LV-01: the switch was clicked: to the large file view (true) or the code editor.
    void viewSwitchRequested(bool large);
    // "Reopen with Encoding": the main window handles it, since it may need to ask the user.
    void reopenRequested(plumacode::Encoding encoding);
    void branchClicked();
    void blameClicked();
    void resourceUsageClicked();

private:
    void updatePosition();
    void updateFormat();
    void updateConnection();
    void updateResourceUsage();
    void updateMath();
    void buildMenus();
    QToolButton* addField(QMenu* menu, const QString& description);

    QPointer<DocumentTab> tab_;
    QList<QMetaObject::Connection> connections_;
    QLabel* position_ = nullptr;
    QToolButton* resources_ = nullptr;
    bool sampling_ = false;
    QToolButton* indentation_ = nullptr;
    QToolButton* encoding_ = nullptr;
    QToolButton* lineEnding_ = nullptr;
    QToolButton* language_ = nullptr;
    QToolButton* markdownMode_ = nullptr;
    QWidget* viewSwitch_ = nullptr;
    QToolButton* editorView_ = nullptr;
    QToolButton* largeView_ = nullptr;
    QToolButton* connection_ = nullptr;
    QToolButton* branch_ = nullptr;
    QToolButton* blame_ = nullptr;
    QToolButton* math_ = nullptr;
    bool mathOn_ = true;
    plumacode::math::Decimal mathDecimal_ = plumacode::math::Decimal::Point;
    plumacode::math::Output mathOutput_ = plumacode::math::Output::Decimal;
    QString mathResult_;
    QMenu* connectionMenu_ = nullptr;
    QPointer<plumacode::remote::Connection> server_;
    QMetaObject::Connection serverConnection_;
    QMenu* indentationMenu_ = nullptr;
    QMenu* encodingMenu_ = nullptr;
    QMenu* lineEndingMenu_ = nullptr;
    QMenu* languageMenu_ = nullptr;
};

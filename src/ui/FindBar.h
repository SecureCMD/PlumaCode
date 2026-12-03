// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QPointer>
#include <QWidget>

#include "core/TextSearch.h"

#include "editor/TextTarget.h"
class QLabel;
class QLineEdit;
class QTimer;
class QToolButton;

// Find and replace in the current document (B-01): a bar over the editor's top right corner
// (B-20, as VS Code's find widget), not a dialog.
// Typing searches as you go and marks the matches on screen; the count says which match is
// selected. Regular expressions, case and whole words are toggles.
class FindBar : public QWidget {
    Q_OBJECT

public:
    explicit FindBar(QWidget* parent = nullptr);

    // The editor to search (the current tab's), or nullptr.
    void setTarget(TextTarget* target);
    TextTarget* target() const { return guard_ ? target_ : nullptr; }

    // Shows the bar, with the replace row or without it. A selection within one line becomes
    // the text to find.
    void showFind();
    void showReplace();
    // Hides the bar, clears the marks and gives the focus back to the editor.
    void close();

    // Select the next or previous match, wrapping around the document. False if none.
    bool findNext();
    bool findPrevious();
    // Selects every match, as multiple selections, and closes the bar (Find All).
    int selectAll();
    // Replaces the selected match, if the selection is one, and selects the next match.
    bool replaceNext();
    // Replaces every match, as one undo step. Returns how many.
    int replaceAll();

    QLineEdit* findField() const { return find_; }
    QLineEdit* replaceField() const { return replace_; }
    plumacode::SearchOptions options() const;
    void setOptions(const plumacode::SearchOptions& options);
    bool isReplaceShown() const;
    // "3 of 12", "No results", the regular expression error…
    QString status() const;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void open(bool replace);
    // The pattern or options changed: compile, find from where the search started, count.
    void searchAsYouType();
    bool compile();
    bool select(std::optional<plumacode::TextRange> match);
    std::optional<plumacode::TextRange> find(bool forward, bool wrap) const;
    void updateCount();
    void highlightVisible();
    void scheduleRefresh();
    void setStatus(const QString& text, const char* state);

    TextTarget* target_ = nullptr;
    QPointer<QWidget> guard_;  // the target's widget: null once it is gone
    TextTarget* live() const { return guard_ ? target_ : nullptr; }
    QList<QMetaObject::Connection> connections_;
    plumacode::TextSearch search_;
    bool valid_ = false;
    qsizetype start_ = 0;  // where searching as you type starts

    QLineEdit* find_ = nullptr;
    QLineEdit* replace_ = nullptr;
    QWidget* replaceRow_ = nullptr;
    QToolButton* regex_ = nullptr;
    QToolButton* matchCase_ = nullptr;
    QToolButton* wholeWord_ = nullptr;
    QLabel* status_ = nullptr;
    QTimer* refresh_ = nullptr;  // recount after the document changes
    plumacode::TextRange highlighted_{-1, -1};
};

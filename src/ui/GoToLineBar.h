// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QPointer>
#include <QWidget>

#include "editor/TextTarget.h"
class QLabel;
class QLineEdit;

// Go to line (B-02): "120" or "120:8" (line and column). The editor follows as you type;
// Enter keeps the new position and Esc goes back to where the caret was.
class GoToLineBar : public QWidget {
    Q_OBJECT

public:
    explicit GoToLineBar(QWidget* parent = nullptr);

    void setTarget(TextTarget* target);
    void open();
    bool accept();
    void cancel();
    QLineEdit* field() const { return field_; }

    // "120:8" → {120, 8}; "120" → {120, 1}; {0, 0} if it is not a position.
    static std::pair<qsizetype, qsizetype> parse(const QString& text);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void preview();
    void finish();

    TextTarget* target_ = nullptr;
    QPointer<QWidget> guard_;
    TextTarget* live() const { return guard_ ? target_ : nullptr; }
    QLineEdit* field_ = nullptr;
    QLabel* label_ = nullptr;
    // Where the caret was before opening, for Esc.
    TextTarget::ViewState saved_;
};

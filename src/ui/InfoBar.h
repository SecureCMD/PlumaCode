// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QFrame>

#include <functional>

class QHBoxLayout;
class QLabel;

// Non-modal message above a document, with action buttons ("The file changed on disk —
// Reload / Keep Mine"). Any button hides the bar after running its action.
class InfoBar : public QFrame {
    Q_OBJECT

public:
    struct Action {
        QString text;
        std::function<void()> run;
    };

    explicit InfoBar(QWidget* parent = nullptr);

    void showMessage(const QString& text, const QList<Action>& actions);
    QString text() const;
    QStringList actionTexts() const;
    // Runs the action with this text, as a click would (tests).
    bool trigger(const QString& action);
    // Hides the bar without running any action.
    void dismiss();

private:
    QLabel* label_ = nullptr;
    QHBoxLayout* buttons_ = nullptr;
    QList<Action> actions_;
};

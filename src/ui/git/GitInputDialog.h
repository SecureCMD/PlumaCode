// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// GT-32, GT-33: the small dialogs of the repository window (a new branch's name, a tag and its
// message, a stash's message): fields and check boxes under a sentence, with the OK button only
// while check() says the input is right.

#pragma once

#include <QDialog>

#include <functional>

class QCheckBox;
class QDialogButtonBox;
class QFormLayout;
class QLabel;
class QLineEdit;

class GitInputDialog : public QDialog {
    Q_OBJECT

public:
    GitInputDialog(const QString& title, const QString& sentence, const QString& accept, const QString& objectName, QWidget* parent);

    QLineEdit* addField(const QString& label, const QString& value, const QString& objectName);
    QCheckBox* addCheck(const QString& text, bool checked, const QString& objectName);
    // What is wrong with the input (shown under it, and OK disabled), or empty if nothing.
    void setCheck(std::function<QString()> check);
    QLineEdit* field(int i = 0) const;
    QCheckBox* check(int i = 0) const;
    bool acceptable() const;

private:
    void update();

    QFormLayout* form_ = nullptr;
    QLabel* note_ = nullptr;
    QDialogButtonBox* buttons_ = nullptr;
    QList<QLineEdit*> fields_;
    QList<QCheckBox*> checks_;
    std::function<QString()> check_;
};

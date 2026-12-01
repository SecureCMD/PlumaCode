// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QDialog>
#include <QString>

class QLabel;
class QLineEdit;
class QPushButton;

// MAC-03: "New File in “Documents”" with a name, "new file.txt" by default with "new file"
// selected. Create adds ".txt" when there is no extension and makes the file (never over
// another one); a name that is taken or not valid is reported in the dialog, which stays open.
class NewFileDialog : public QDialog {
    Q_OBJECT

public:
    explicit NewFileDialog(const QString& dir, QWidget* parent = nullptr);

    QLineEdit* nameField() const { return name_; }
    QPushButton* createButton() const { return create_; }
    QString error() const;
    // The file created (after Create).
    QString path() const { return path_; }

private:
    void validate();
    void createFile();

    QString dir_;
    QString path_;
    QLineEdit* name_ = nullptr;
    QLabel* error_ = nullptr;
    QPushButton* create_ = nullptr;
};

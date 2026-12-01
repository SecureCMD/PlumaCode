// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// K-13: an open and save dialog of PlumaCode's own, as in MS-DOS programs: the folder's
// folders ([name]) and files in a list, worked with the arrows, Enter (into a folder, or
// choose), Backspace (up a folder) and the first letters of a name. Chosen with
// "fileDialog": "dos"; the system's dialog is the default.

#pragma once

#include <QDialog>
#include <QString>
#include <QStringList>

class QLabel;
class QLineEdit;
class QListWidget;

class DosFileDialog : public QDialog {
    Q_OBJECT

public:
    enum class Mode { OpenFiles, OpenFolder, Save };

    DosFileDialog(Mode mode, const QString& title, const QString& folder, QWidget* parent = nullptr,
                  const QString& name = {});

    QString folder() const { return folder_; }
    void setFolder(const QString& folder);
    // What was chosen: files to open, the folder, or the file to save as.
    QStringList selected() const { return selected_; }
    QListWidget* list() const { return list_; }
    QLineEdit* nameField() const { return name_; }

    static QStringList getOpenFiles(QWidget* parent, const QString& title, const QString& folder);
    static QString getFolder(QWidget* parent, const QString& title, const QString& folder);
    static QString getSaveFile(QWidget* parent, const QString& title, const QString& path);

public slots:
    void accept() override;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void activate();
    void up();

    Mode mode_;
    QString folder_;
    QStringList selected_;
    QLabel* path_ = nullptr;
    QListWidget* list_ = nullptr;
    QLineEdit* name_ = nullptr;
};

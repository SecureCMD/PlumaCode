// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#pragma once

#include <QMainWindow>
#include <QString>

class EditorView;

// Phase-0 window: a single editor, File menu, title with the file name.
class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);

    bool openFile(const QString& path);
    QWidget* editorViewport() const;

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    void createMenus();
    bool save();
    bool saveAs();
    bool writeTo(const QString& path);
    bool confirmDiscard();
    void updateTitle();

    EditorView* editor_ = nullptr;
    QString path_;
};

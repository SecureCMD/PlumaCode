// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#pragma once

#include <QMainWindow>
#include <QString>
#include <QStringList>

#include <optional>

#include "core/TextFile.h"

class DocumentTab;
class QAction;
class QMenu;
class QTabWidget;
class StatusBar;

// Main window: one document per tab (U-01), menus and status bar (U-02).
class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);

    // Opens `path` in a tab, or switches to it if it is already open. A path that does not
    // exist starts a new document that will be saved there (like `subl new.txt`).
    bool openFile(const QString& path);
    void openFiles(const QStringList& paths);
    DocumentTab* newDocument();

    bool save(DocumentTab* tab);
    bool saveAs(DocumentTab* tab);
    bool saveAll();
    // Asks about unsaved changes first; returns false if the user cancelled.
    bool closeTab(DocumentTab* tab);
    // "Reopen with Encoding" (F-03).
    bool reopen(DocumentTab* tab, plumacode::Encoding encoding);

    DocumentTab* currentDocument() const;
    QList<DocumentTab*> documents() const;
    QTabWidget* tabs() const { return tabs_; }
    StatusBar* statusBarWidget() const { return statusBar_; }
    QWidget* editorViewport() const;

    enum class Answer { Save, Discard, Cancel };

protected:
    // User prompts. Virtual so that tests can answer them.
    virtual Answer askToSave(DocumentTab* tab);
    virtual bool askOpenBinary(const QString& path);
    virtual bool askSaveAsUtf8(DocumentTab* tab, const QString& reason);
    virtual QString askSavePath(DocumentTab* tab);
    virtual QStringList askOpenPaths();
    virtual void showError(const QString& title, const QString& text);

    void closeEvent(QCloseEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void createMenus();
    DocumentTab* addTab();
    DocumentTab* findTab(const QString& absolutePath) const;
    bool writeTo(DocumentTab* tab, const QString& path);
    bool confirmClose(DocumentTab* tab);
    void currentChanged();
    void updateTabTitles();
    void updateTitle();

    QTabWidget* tabs_ = nullptr;
    StatusBar* statusBar_ = nullptr;
    QMenu* viewMenu_ = nullptr;
    QAction* viewTabsSeparator_ = nullptr;
};

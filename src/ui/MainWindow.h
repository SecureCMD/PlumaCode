// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#pragma once

#include <QMainWindow>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>

#include <optional>

#include "core/TextFile.h"

#include "ui/DocumentTab.h"

class QFileSystemWatcher;
class QTimer;
class QAction;
class QMenu;
class QTabWidget;
class QVBoxLayout;
class FindBar;
class GoToLineBar;
class StatusBar;
class SettingsStore;
class InfoBar;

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

    // Documents recovered after a crash (NF-05), shown as unsaved changes.
    struct RecoveredDocument {
        QString path;  // empty for an untitled document
        plumacode::TextFormat format;
        QString language;
        QByteArray text;  // UTF-8
        DocumentTab::DiskStamp stamp;
    };
    void restoreDocuments(const QList<RecoveredDocument>& recovered);

    // F-05: compares open documents with their files and reacts (reload or ask).
    void checkAllDisks();

    DocumentTab* currentDocument() const;
    QList<DocumentTab*> documents() const;
    QTabWidget* tabs() const { return tabs_; }
    StatusBar* statusBarWidget() const { return statusBar_; }
    QWidget* editorViewport() const;
    // Created the first time they are used, to keep them out of startup (NF-01).
    FindBar* findBar();
    GoToLineBar* goToLineBar();

    // Settings (C-01, U-03, U-04).
    SettingsStore* settings() const { return settings_; }
    // Opens the user's settings file in a tab, creating it first if needed.
    bool openSettings();
    const plumacode::Theme& theme() const { return theme_; }
    void setZoom(int points);
    int zoom() const { return zoom_; }

    enum class Answer { Save, Discard, Cancel };

signals:
    void documentAdded(DocumentTab* tab);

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
    void checkDisk(DocumentTab* tab);
    void syncWatchedFiles();
    void discardTab(DocumentTab* tab);
    void applySettings();
    void resolveTheme();
    void showSettingsProblems();
    bool systemIsDark() const;

    QTabWidget* tabs_ = nullptr;
    QVBoxLayout* central_ = nullptr;
    FindBar* findBar_ = nullptr;
    GoToLineBar* goToLineBar_ = nullptr;
    SettingsStore* settings_ = nullptr;
    plumacode::Theme theme_;
    int zoom_ = 0;
    bool forcedColorScheme_ = false;  // the theme set the light/dark appearance, not the system
    QPointer<InfoBar> settingsMessage_;  // where the settings problems are shown
    StatusBar* statusBar_ = nullptr;
    QFileSystemWatcher* watcher_ = nullptr;
    QTimer* diskCheckTimer_ = nullptr;
    QSet<QString> pendingDiskChecks_;
    QMenu* viewMenu_ = nullptr;
    QAction* viewTabsSeparator_ = nullptr;
};

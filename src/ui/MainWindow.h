// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QHash>
#include <QJsonObject>
#include <QMainWindow>
#include <QDialog>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>

#include <optional>

#include "app/Tasks.h"
#include "core/HexTools.h"
#include "core/TextFile.h"

#include "markdown/MdOutline.h"
#include "ui/CommandRegistry.h"
#include "ui/DocumentTab.h"
#include "ui/GroupGrid.h"
#include "ui/QuickPanel.h"
#include "editor/TextTarget.h"
#include "git/GitRepository.h"

class RepositoryWindow;
class RepositorySet;
class RepositoriesPanel;

class QTimer;
class QAction;
class QMenu;
class QTabWidget;
class QToolButton;
class QStackedWidget;
class QDockWidget;
class QTreeWidget;
class QUrl;
class QVBoxLayout;
class FindBar;
class GoToLineBar;
class StatusBar;
class LineBlame;
class PullComments;
class SettingsStore;
class SessionStore;
class WindowManager;
namespace plumacode {
class Terminals;
}
class InfoBar;
class FunctionKeyBar;
class MenuBarExtras;
class QFileSystemWatcher;
class QMimeData;
class SystemIntegrationPanel;
class ThemeEditor;
class QKeyEvent;
class QMenuBar;
class QShortcut;
class QSplitter;
class SideBar;
class FindInFilesPanel;
namespace plumacode::remote {
class Connection;
}
namespace plumacode {
class FileIndexer;
class FileSystem;
struct FileResult;
class FileWatcher;
struct FolderFilter;
}

// Main window: one document per tab (U-01), menus and status bar (U-02).
class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    // AB-01: the version and where it runs, one line (what About copies).
    static QString aboutText();
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

    // Opens `path` in a tab, or switches to it if it is already open. A path that does not
    // exist starts a new document that will be saved there (like `subl new.txt`).
    bool openFile(const QString& path);
    void openFiles(const QStringList& paths);
    DocumentTab* newDocument();
    // HX-32: an Intel HEX or S-record file as the bytes it describes, in a new document in hex
    // at its base address; nullptr (with a message) when it is not one.
    DocumentTab* openRecords(const QString& path);
    // HX-23: where the hex editors look for templates of their own.
    void updateTemplateFolders();
    // MAC-03: asks for a name, creates the file in `dir` and opens it. False if cancelled or
    // the folder cannot take new files (reported).
    bool newFileIn(const QString& dir);
    // MAC-05: links /usr/local/bin/plumacode to the app's command (macOS asks for the password
    // when needed).
    void installCommand();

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
        QString windowFolder;  // WS-08: the folder of the window it was in ("" for none)
        bool hex = false;      // HX-10: in the hex editor; `text` are its bytes
        bool large = false;    // JS-05: in the large file view (never with `text`)
    };
    void restoreDocuments(const QList<RecoveredDocument>& recovered);

    // F-06: what the session keeps of each tab, to reopen it as it was.
    struct SessionTab {
        RecoveredDocument doc;  // the text only when `modified`
        bool modified = false;
        int markdownSource = -1;  // -1: not a Markdown view; 0: preview; 1: source
        TextTarget::ViewState view;
        int group = 0;          // U-05: the group it is in
        bool selected = false;  // the group's current tab
        bool isView = false;    // G-03: another view of the document of that file
        QList<plumacode::hextools::Bookmark> bookmarks;  // HX-17
        quint64 baseAddress = 0;                         // HX-26
        QString charTable;                               // HX-34: a .tbl file
        DocumentTab::History history;                    // UH-01: with hot exit
        int used = -1;  // RD-05: its place in the order of use (0: the last used); -1: never shown
    };
    // The tabs, left to right. Without `withUnsaved`, unsaved untitled documents are left out
    // and modified files are kept as their file.
    // `current` receives the index of the current tab among them (-1 if none).
    QList<SessionTab> sessionTabs(bool withUnsaved, int* current = nullptr) const;
    // Opens the tabs of a session before the ones already open. The current tab stays if files
    // were already open, else it becomes `current`. Files that no longer exist are skipped.
    void restoreSession(const QList<SessionTab>& tabs, int current);
    // Where the session is saved when the window closes (hot exit when the setting is on).
    void setSession(SessionStore* session) { session_ = session; }
    // U-06: the application's windows. Closing a window while others stay asks about its
    // unsaved changes; quitting (or closing the last window) keeps them with the session.
    void setManager(WindowManager* manager) { manager_ = manager; }
    WindowManager* manager() const { return manager_; }
    // Asks about each document with unsaved changes; false if the user cancelled.
    bool confirmCloseAll();
    // JS-05: a document in the large file view keeps no copy of its unsaved changes, so closing
    // with hot exit asks about those too.
    bool confirmCloseLarge();
    // From now on closes without asking: the session already has everything (quitting).
    void setClosingForQuit() { closingForQuit_ = true; }
    // WS-04: keeps the window's state (tabs, groups, side bar, size; with `withUnsaved` its
    // unsaved changes) with its folder, for the next time the folder opens in a window of its
    // own. False without a folder or a session, or if it cannot be written.
    bool saveFolderState(bool withUnsaved);
    // Brings back the state kept with the folder, once (it is then forgotten). False if none.
    bool restoreFolderState();
    // The window where it was, never in full screen: restored before it shows, macOS put it in
    // full screen without its title bar's buttons, with no way out (and the dialogs it opened
    // behind it, unseen). Full screen is entered again with View → Toggle Full Screen.
    void restoreWindowGeometry(const QByteArray& geometry);
    void setFullScreen(bool on);

    // F-08: the open folder, shown in the side bar; Goto Anything and Find in Files search it.
    // Opening another folder replaces it (each window has one).
    bool openFolder(const QString& path);
    void closeFolder();
    // R-01: File > Connect to Server…: asks for a server and a folder on it, and opens it.
    void connectToServer();
    // WS-02: a new window, shown and active (nullptr without a window manager).
    MainWindow* openNewWindow();
    // WS-02, WS-03: the folder in a new window, or in the window that has it already.
    void openFolderInNewWindow(const QString& folder);
    // WS-16: a folder opened from the menu, the start screen or the recent list: its window if
    // it has one; here if this window is empty (isEmptyWorkspace()); else a new window, as VS
    // Code does.
    void openFolderInWindow(const QString& folder);
    // No folder, and no document but untitled, unchanged ones: opening something may take it.
    bool isEmptyWorkspace() const;
    QString folder() const { return folder_; }
    SideBar* sideBar() const { return sideBar_; }
    bool isSideBarVisible() const;
    void setSideBarVisible(bool visible);
    // The files of the folder, listed in the background.
    plumacode::FileIndexer* fileIndex() const { return indexer_; }
    plumacode::FolderFilter folderFilter() const;

    // What the session keeps of the window besides its tabs.
    // G-01: groups of tabs in a grid of columns and rows, numbered in the grid's order.
    using Side = GroupGrid::Side;
    GroupGrid* grid() const { return grid_; }
    int groupCount() const { return grid_->count(); }
    QTabWidget* group(int index) const { return grid_->groups().value(index); }
    int activeGroup() const;
    QTabWidget* groupOf(const DocumentTab* tab) const;
    void focusGroup(int index);
    // G-05: the group next to the current one on `side`, if any.
    void focusSide(Side side);
    // Moves the tab to the group `index`; the one after the last is made at the right.
    void moveToGroup(DocumentTab* tab, int index);
    // Moves the tab to the group on `side`, making one there if there is none.
    void moveToSide(DocumentTab* tab, Side side);
    // G-02: a new group on `side` of the current one, with the current document.
    void splitGroup(Side side);
    // G-08: lays the groups out as `tree` (GroupGrid::save()'s format). The groups keep their
    // order; those the layout has no room for give their tabs to its last group.
    void applyLayout(const QJsonObject& tree);
    // G-07: closes the group's tabs (asking about unsaved changes) and the group.
    bool closeGroup(QTabWidget* group);
    // G-06: only the current group is shown, or all of them again.
    void toggleMaximizedGroup();
    // G-04: what dropping a dragged tab does: it moves into the group, or into a new group on
    // that side of it; with `copy`, another view of its document goes there instead (G-03).
    void dropTab(DocumentTab* tab, const GroupGrid::Drop& drop, bool copy);

    struct Workspace {
        QString folder;
        bool sideBar = true;
        int sideBarWidth = 0;
        QJsonObject grid;  // G-09: GroupGrid::save(); empty for one group
        std::optional<bool> wordWrap = std::nullopt;  // turned on or off in the window; none: the setting
        std::optional<bool> markdownDark = std::nullopt;  // MD-18: the preview light or dark; none: the theme's
        std::optional<bool> hexInspector = std::nullopt;  // HX-11, likewise
        std::optional<plumacode::hextools::Display> hexDisplay = std::nullopt;  // HX-18, likewise
        QStringList expanded;  // WS-04: the folders open in the side bar, relative to `folder`
        QString terminalSide;  // TM-02: "left", "right" or "top" (empty: the bottom)
    };
    Workspace workspace() const;
    void restoreWorkspace(const Workspace& workspace);

    // F-07: recently opened files, the most recent first, and recently used palette commands.
    QStringList recentFiles() const { return recentFiles_; }
    void setRecentFiles(const QStringList& files);
    void clearRecentFiles();
    // WS-10: opens a recent file or folder (a folder in its window, WS-03).
    void openRecent(const QString& path);
    // WS-10: in an empty window, a list to start from: new file, open, the recent folders and
    // files. It goes once something is open.
    void showStartScreen();
    void hideStartScreen();
    QWidget* startScreen() const { return startScreen_; }
    QDialog* aboutDialog() const { return aboutDialog_; }
    QStringList recentCommands() const { return recentCommands_; }
    void setRecentCommands(const QStringList& commands) { recentCommands_ = commands; }

    // F-05: compares open documents with their files and reacts (reload or ask).
    void checkAllDisks();

    DocumentTab* currentDocument() const;
    // The open documents, each once (without the views of G-03).
    QList<DocumentTab*> documents() const;
    // Every tab, the views of G-03 included.
    QList<DocumentTab*> allTabs() const;
    // The current group's tabs.
    QTabWidget* tabs() const { return tabs_; }
    StatusBar* statusBarWidget() const { return statusBar_; }
    PullComments* pullComments() const { return pullComments_; }
    QWidget* editorViewport() const;
    // Created the first time they are used, to keep them out of startup (NF-01).
    FindBar* findBar();
    void placeFindBar();
    bool placingFindBar_ = false;
    GoToLineBar* goToLineBar();
    // B-05: Find in Files (Cmd/Ctrl+Shift+F), under the documents.
    FindInFilesPanel* findInFilesPanel();
    // Opens `path` with the given match selected (`column` and `bytes` in UTF-8 bytes).
    bool openAt(const QString& path, int line, qsizetype column = 0, qsizetype bytes = 0);

    // Settings (C-01, U-03, U-04).
    SettingsStore* settings() const { return settings_; }
    // GT-05: the git repository of the window's folder, once found; nullptr if none. MR-02: in
    // a folder of several, the current document's (or the last one that had one).
    GitRepository* repository() const { return repository_; }
    // MR-01: the repositories of the window's folder.
    RepositorySet* repositories() const { return repositories_; }
    // Opens the user's settings file in a tab, creating it first if needed.
    bool openSettings();
    bool openDefaultSettings();
    // Opens the user's keybindings.jsonc (C-02), creating it first if needed.
    bool openKeybindings();
    // Every menu command, by id (B-04, C-02).
    const CommandRegistry& commands() const { return commands_; }
    // K-09: the menu bar inside the window: on macOS a copy of the system's, elsewhere the
    // window's own.
    QMenuBar* windowMenuBar();
    // K-01: opens the first menu, for the arrows and letters to go on (F10).
    void openMenuBar();
    // K-03: the window's zones, F6 goes through in this order (those that are shown).
    enum class Zone { SideBar, Editors, Panel, StatusBar };
    Zone zoneOf(const QWidget* w) const;
    QList<Zone> zones() const;
    // F6 (1) and Shift+F6 (-1): the next or previous zone; within the documents, group by group.
    void focusZone(int step);
    // K-06: the line of function keys (shown or not by "functionKeyBar").
    FunctionKeyBar* functionKeyBar() const { return functionKeys_; }
    MenuBarExtras* menuBarExtras() const { return menuBarExtras_; }
    // T-01 to T-08: the theme editor panel (created when first used), and editing the theme in
    // use with it. While it is open every window shows its theme (setThemePreview()).
    ThemeEditor* themeEditor();
    void editTheme();
    // T-18: View → Select Theme…: the themes there are (the built-in ones and those in the
    // settings' themes folder), each shown as the arrows reach it; Enter chooses it in the
    // settings, Esc goes back to the one in use.
    void showThemeSelector();
    QuickPanel* themeSelector() const { return themesPanel_; }
    QDockWidget* themeEditorPanel() const { return themeDock_; }
    // SYS-01: the System Integration panel, shown (made the first time).
    SystemIntegrationPanel* showSystemIntegration();
    QDockWidget* systemIntegrationPanel() const { return systemDock_; }
    // MAC-08: the first start's offer of Finder and the file types, in the window's bar.
    void offerSystemIntegration();
    InfoBar* windowMessage() const { return windowBar_; }
    static void setThemePreview(const std::optional<plumacode::Theme>& theme);
    // T-12: copies a theme file into themes/ next to the settings and chooses it.
    bool importTheme(const QString& path);
    // T-05: the theme entry that paints what is at `global` in `widget`.
    QStringList themePathAt(QWidget* widget, const QPoint& global) const;
    // WS-11: moves the tab's document to `target` (a new window if nullptr), unsaved changes
    // included, and closes it here without asking.
    bool moveToWindow(DocumentTab* tab, MainWindow* target);
    void showMoveToWindow();
    QuickPanel* moveToWindowPanel() const { return moveToWindowPanel_; }
    // WS-09: the next (1) or previous (-1) window, and a list of them all.
    void switchWindow(int step);
    void showWindowList();
    QuickPanel* windowListPanel() const { return windowsPanel_; }
    // K-11: the window's open documents in a list (F5).
    void showOpenDocuments();
    // RD-01: the window's documents by last use, as Atom's Ctrl+Tab; `step` 1 starts on the
    // one used before this, -1 on the least recent.
    void showRecentDocuments(int step);
    // DG-04: the caret to the next (or previous) changed lines.
    void goToChange(bool forward);
    // G-10: a preview of the current Markdown document in the group at the right (made if
    // needed), following it; the one it has, if any.
    DocumentTab* openPreviewToSide();
    // T-10: two new documents with every colour of the theme in use: code and Markdown.
    void openThemeSample();
    // DG-12: reads the folder's git status again and marks it in the side bar.
    void refreshTreeStatus();
    // GT-01, GT-05: the git repository of the window's folder (or of the current document):
    // its branch in the status bar, its window, a list to switch branches.
    void findRepository();
    void updateBranchStatus();
    // MR-02: the current repository again, from the current document.
    void chooseRepository();
    void repositoriesChanged();
    // MR-04: each repository's branch beside its folder in the side bar.
    void showRepositoryBranches();
    // MR-05: the side bar's view of the folder's repositories (made if needed).
    RepositoriesPanel* repositoriesPanel();
    void showRepositories();
    // MR-03: a list of the folder's repositories; `chosen` gets the one picked.
    void pickRepository(std::function<void(GitRepository*)> chosen);
    // GT-01: the repository window of `folder` (empty: this window's folder or document's).
    void openRepository(const QString& folder = {}, std::function<void(RepositoryWindow*)> then = {});
    // DG-12 (GT-44): the tree's git marks for a folder on a server, from its repository.
    void remoteTreeStatus();
    // GT-42: the current document's history, blame, and the history of the caret's line (or
    // the selected lines), in its repository's window.
    void gitFileHistory();
    void gitBlame();
    void gitLineHistory();
    // GT-43: the repositories opened lately (kept with the session).
    QStringList recentRepositories() const;
    void fillRecentRepositories(QMenu* menu);
    void switchBranch();
    void openFromRepository(const QString& path, int line);
    // G-12: `path` in the group at the right (made if needed), and the two scrolling together.
    bool compareWith(const QString& path);
    // DG-13: the document beside its base (git's or the saved), compared.
    bool compareWithBase();
    // HX-12: two documents in hex, compared byte by byte and scrolling together.
    void linkHexComparison(DocumentTab* left, DocumentTab* other);
    // DG-05: the original of the change at the caret, under it, with Revert, Previous, Next.
    void showChange();
    void closeChange();
    // GH-09: the pull request's comments on `line` (-1: the caret's, or the next with some)
    // under it, and in the bar: reply, resolve, the previous or next, close (Esc).
    void showPullComments(int line = -1);
    void goToPullComment(bool forward);
    QuickPanel* openDocumentsPanel() const { return documentsPanel_; }
    QuickPanel* recentDocumentsPanel() const { return recentPanel_; }
    // RD-01: the tabs by last use, the current one first (tests).
    QList<DocumentTab*> recentTabs() const;
    // K-10: the keys of the zone with the focus and of every command (F1).
    void showKeysHelp();
    void showAbout();
    void showResourceMonitor();  // RM-02
    QuickPanel* keysHelpPanel() const { return keysPanel_; }
    // B-04: every menu item, filtered as one types (Cmd/Ctrl+Shift+P).
    void showCommandPalette();
    QuickPanel* commandPalette() const { return palette_; }
    // B-03: the folder's files and the open documents, filtered as one types (Cmd/Ctrl+P).
    // "name:42" opens the file at line 42, ":42" goes to line 42 of the current document.
    void showGotoAnything();
    QuickPanel* gotoAnything() const { return goto_; }
    const plumacode::Theme& theme() const { return theme_; }
    void setZoom(int points);
    int zoom() const { return zoom_; }
    int terminalZoom() const { return terminalZoom_; }
    // Zoom In, Zoom Out and Actual Size: the terminal's when the focus is in one, else the
    // documents' (`step` 0: back to the size in the settings).
    void zoomBy(int step);
    // E-08: View > Word Wrap, for every document of the window. Until the window turns it on or
    // off, the "wordWrap" setting decides; after that the window's choice, kept in the session.
    void setWordWrap(bool on);
    // MD-18: the Markdown preview's colours light or dark in every document of the window,
    // whatever the theme says (none: the theme's); kept in the session. And the other one.
    void setMarkdownDark(std::optional<bool> dark);
    void toggleMarkdownAppearance();
    // HX-11: the data inspector in the window's hex editors.
    void setHexInspector(bool on);
    bool hexInspector() const;
    // HX-18: how the window's hex editors show the bytes.
    void setHexDisplay(const plumacode::hextools::Display& display);
    plumacode::hextools::Display hexDisplay() const;
    void applyHexDisplay();
    bool wordWrap() const;
    // E-30: View → Show Whitespace, for every document of the window; until the window turns
    // it on or off, the "renderWhitespace" setting decides.
    void setShowWhitespace(bool on);
    bool showWhitespace() const;

    // Markdown (MD-06): Cmd/Ctrl+E, remembered for each file while PlumaCode runs.
    bool toggleMarkdownMode();
    // IM-01: an image file between the preview and its code.
    bool toggleImagePreview();
    // LV-01, LV-02: the current document to the large file view (true) or to the code editor,
    // asking first when a line is too long for the code editor. False if it stayed.
    bool switchView(bool large);
    // MD-08: a link of `tab` (Cmd/Ctrl+click): web addresses go to the browser, local files
    // open in a tab (or in their application, if they are not text), "#heading" scrolls there.
    // MD-21: "other.md#heading" opens the other document at that heading; "/docs/x.md" is from
    // the root of the document's repository (or the window's folder), as on GitHub; a link
    // without extension finds the ".md" file, and one to a folder its README.
    void openLink(DocumentTab* tab, const QString& url);
    void alwaysLoadRemoteImages();
    // MD-11: the headings of the current Markdown document. Created when first shown.
    QDockWidget* outlinePanel();
    QTreeWidget* outlineTree() const { return outlineTree_; }
    // Reads the headings again now (it otherwise follows edits after a short pause).
    void refreshOutline();

    enum class Answer { Save, Discard, Cancel };
    // JS-04: a text file that would take most of the memory as text.
    enum class HugeFileAnswer { Large, Hex, Open, Cancel };
    // The computer's memory (bytes); tests give their own (0: the system's again).
    static qint64 physicalMemory();
    static void setPhysicalMemory(qint64 bytes);

signals:
    void documentAdded(DocumentTab* tab);
    // File > New Window, File > Quit: the window manager does them.
    void newWindowRequested();
    void quitRequested();
    // The window accepted to close.
    void closed();
    // The recent files or commands changed.
    void recentChanged();

protected:
    void showEvent(QShowEvent* event) override;
    void changeEvent(QEvent* event) override;
    // User prompts. Virtual so that tests can answer them.
    virtual Answer askToSave(DocumentTab* tab);
    virtual HugeFileAnswer askToOpenHuge(const QString& path, qint64 size, qint64 needed, qint64 memory);
    virtual bool askSaveAsUtf8(DocumentTab* tab, const QString& reason);
    virtual QString askSavePath(DocumentTab* tab);
    virtual QStringList askOpenPaths();
    virtual QString askOpenFolder();
    // R-01: a folder on a server ("ssh://…"), or "" if cancelled.
    virtual QString askRemoteFolder();
    // R-30: a folder in a WSL distribution ("wsl://…"), or "" if cancelled.
    virtual QString askWslFolder();
    // The file created in `dir` by the New File dialog, or "" if cancelled.
    virtual QString askNewFile(const QString& dir);
    virtual void showError(const QString& title, const QString& text);
    // Opens a URL or file in its application (the browser, an image viewer…).
    virtual void openExternal(const QUrl& url);
    // MD-08, MD-21: scrolls `tab` to the heading `anchor` names (GitHub's slug or its text).
    bool goToHeading(DocumentTab* tab, const QString& anchor);
    // T-07: the name of a new theme ("" if cancelled).
    virtual QString askThemeName(const QString& suggested);
    // T-12: a theme file to export to (`save`) or import ("" if cancelled).
    virtual QString askThemeFile(bool save, const QString& name);
    // T-17: which of a VS Code extension's themes to import (-1 if cancelled).
    virtual int askThemeChoice(const QStringList& labels);

    void closeEvent(QCloseEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void createMenus();
    // A new tab in `group`; with `viewOf`, another view of that document (G-03).
    DocumentTab* addTab(QTabWidget* group = nullptr, DocumentTab* viewOf = nullptr, bool preview = false);
    QTabWidget* createGroup();
    void setActiveGroup(QTabWidget* group);
    void showTab(DocumentTab* tab);  // makes it current in its group, and that group current
    DocumentTab* findTab(const QString& absolutePath) const;
    bool openRemoteFile(const QString& absolute);
    void openRemote(const QString& path);
    // The connection to the server of `path` (opened if it was not), or nullptr if it is local.
    plumacode::remote::Connection* connectionFor(const QString& path);
    bool writeTo(DocumentTab* tab, const QString& path);
    bool confirmClose(DocumentTab* tab);
    void currentChanged();
    void leaveStartScreenIfOpen();
    void markActiveGroup();
    void updateTabTitles();
    void updateTitle();
    void applyRemoteSettings();
    void checkDisk(DocumentTab* tab);
    void reactToDisk(DocumentTab* tab, DocumentTab::DiskState state);
    void syncWatchedFiles();
    plumacode::FileWatcher* watcherFor(plumacode::FileSystem* fileSystem);
    // Phase 7: a remote save that came back.
    void remoteSaveFinished(DocumentTab* tab, const QString& path, const plumacode::FileResult& result);
    void discardTab(DocumentTab* tab);
    void applySettings();
    void styleGroup(QTabWidget* group);
    void applyChrome();
    void resolveTheme();
    void showSettingsProblems();
    void uncommentSettings(DocumentTab* tab, const QList<plumacode::Settings::Commented>& settings);
    void applyKeymap();
    QStringList keymapProblems() const;
    QStringList keymapWarnings() const;
    bool systemIsDark() const;

    // The current group. Guarded: a timer that looks at the current document must not find a
    // group already deleted (a crash on closing the window).
    QPointer<QTabWidget> tabs_;
    GroupGrid* grid_ = nullptr;
    QList<QPointer<QTabWidget>> recentGroups_;
    QShortcut* restoreGroups_ = nullptr;  // Esc while a group is maximized
    QMenuBar* windowMenuBar_ = nullptr;   // K-09, macOS
    FunctionKeyBar* functionKeys_ = nullptr;
    MenuBarExtras* menuBarExtras_ = nullptr;  // MB-01
    QuickPanel* documentsPanel_ = nullptr;
    QuickPanel* recentPanel_ = nullptr;
    QAction* largeViewAction_ = nullptr;  // LV-01, checked for a document in the large file view
    QAction* hexAction_ = nullptr;  // HX-09, checked for a document in the hex editor
    QList<QPointer<DocumentTab>> recentTabs_;    // by last use, most recent first
    QList<QPointer<DocumentTab>> recentShown_;   // what recentPanel_ lists, by its ids
    QStringList recentClosed_;                   // RD-06: after them, recent files not open
    QuickPanel* windowsPanel_ = nullptr;
    QPointer<GitRepository> repository_;
    QPointer<QuickPanel> branchPanel_;
    QPointer<QuickPanel> repositoryPanel_;
    RepositorySet* repositories_ = nullptr;
    QTimer* rescanTimer_ = nullptr;
    QuickPanel* keysPanel_ = nullptr;
    QuickPanel* themesPanel_ = nullptr;
    QStringList themeValues_;
    bool themeSelectorPreviewing_ = false;  // T-18: the "theme" setting of each item of themesPanel_
    QWidget* startScreen_ = nullptr;
    QPointer<QDialog> aboutDialog_;  // AB-01
    static QString recentText(const QString& path);
    QPointer<DocumentTab> peekTab_;  // DG-05: the document showing a change's original
    QList<QPointer<QAction>> keysActions_;
    QList<MainWindow*> allWindows() const;
    // Every MainWindow of the application (allWindows() is the manager's, the visible ones).
    static QList<MainWindow*> appWindows();
    static void showAppMenuOf(MainWindow* active);
    QList<QAction*> appMenuActions_;  // MAC-09: those in macOS's application menu
    QList<MainWindow*> otherWindows() const;
    QuickPanel* moveToWindowPanel_ = nullptr;
    QList<std::pair<QPointer<DocumentTab>, QPointer<DocumentTab>>> comparisons_;  // G-13
    QTimer* statusTimer_ = nullptr;             // DG-12
    bool statusRunning_ = false;                // one refresh at a time
    bool statusAgain_ = false;                  // asked for while one ran: once more after it
    void linkComparison(DocumentTab* left, DocumentTab* right);
    QFileSystemWatcher* gitWatcher_ = nullptr;
    std::pair<MainWindow*, DocumentTab*> tabFromOtherWindow(const QMimeData* mime) const;
    ThemeEditor* themeEditor_ = nullptr;
    QDockWidget* themeDock_ = nullptr;
    SystemIntegrationPanel* systemPanel_ = nullptr;
    QDockWidget* systemDock_ = nullptr;
    InfoBar* windowBar_ = nullptr;
    bool whatIsThis_ = false;
    static std::optional<plumacode::Theme>& themePreview();
    void saveTheme();
    Zone zone_ = Zone::Editors;
    void zoneChanged();
    void announceZone();
    void applyFunctionKeyBar();
    void applyMenuBarExtras();
    void updateFunctionKeys();
    bool optionAlone_ = false;            // K-08: Option pressed, nothing else yet
    QMenu* mirrorMenu(QMenu* source, QWidget* parent);
    bool menuMnemonic(QMenu* menu, QKeyEvent* key);
    // G-04: dragging a tab out of its bar.
    void dragTab(DocumentTab* tab);
    QPoint tabPressPos_;
    QPointer<DocumentTab> tabPressed_;  // the groups used before the current one, latest first
    // Moves `tab` from its group to `to`, next to `to`'s current tab, and shows it there.
    void moveTab(DocumentTab* tab, QTabWidget* to);
    // G-07: a group left without tabs closes, unless it is the only one.
    void removeIfEmpty(QTabWidget* group);
    QSplitter* body_ = nullptr;  // the side bar and the documents
    QSplitter* docSplit_ = nullptr;  // the documents and the Find in Files panel
    FindInFilesPanel* findInFiles_ = nullptr;
    SideBar* sideBar_ = nullptr;
    // B-21: the side bar's views, as VS Code's: the folder (sideBar_) and Search (findInFiles_),
    // in a stack under a header that switches them.
    QWidget* sidePanel_ = nullptr;
    QStackedWidget* sideStack_ = nullptr;
    QToolButton* explorerButton_ = nullptr;
    QToolButton* searchButton_ = nullptr;
    // MR-05: in a folder of several repositories, a view of them all.
    QToolButton* repositoriesButton_ = nullptr;
    RepositoriesPanel* repositoriesPanel_ = nullptr;
    QWidget* sidePanel();
    void showSidePage(QWidget* page);
    // B-22: Find in Files' Replace (FindInFilesPanel::Replacer).
    int replaceInFile(const QString& path, const plumacode::TextSearch& search, const QString& replace,
                      const std::optional<QList<std::pair<int, qsizetype>>>& at);
    plumacode::FileIndexer* indexer_ = nullptr;
    QString folder_;
    int sideBarWidth_ = 220;  // while it is hidden
    void refreshIndexFor(const QString& savedPath);
    CommandRegistry commands_;
    QuickPanel* palette_ = nullptr;
    QList<QPointer<QAction>> paletteActions_;  // what the palette's items run, by id
    QuickPanel* goto_ = nullptr;
    // What Goto Anything's items open, by id: the open documents, then the folder's files.
    QStringList gotoPaths_;
    QStringList gotoFiles_;
    QList<QuickPanel::Item> gotoItems();
    void acceptGotoAnything(int id);
    QStringList recentCommands_;               // palette texts, the most recent first
    QStringList recentFiles_;
    SessionStore* session_ = nullptr;
    WindowManager* manager_ = nullptr;
    bool restoringWorkspace_ = false;  // opening the session's folder: not the folder's own state
    bool closingForQuit_ = false;
    bool acceptClose();
    QMenu* windowMenu_ = nullptr;
    QMenu* recentMenu_ = nullptr;
    void addRecentFile(const QString& path);
    void fillRecentMenu();
    QVBoxLayout* central_ = nullptr;
    FindBar* findBar_ = nullptr;
    GoToLineBar* goToLineBar_ = nullptr;
    SettingsStore* settings_ = nullptr;
    plumacode::Theme theme_;
    int zoom_ = 0;
    int terminalZoom_ = 0;  // TM-01: the terminals' own, with the focus in one
    std::optional<bool> wordWrap_;
    std::optional<bool> markdownDark_;
    std::optional<bool> hexInspector_;  // HX-11
    std::optional<plumacode::hextools::Display> hexDisplay_;  // HX-18
    QList<QAction*> hexGroupActions_;
    QList<QAction*> hexEncodingActions_;
    QAction* hexDecimalAction_ = nullptr;
    QAction* hexBinaryAction_ = nullptr;
    QAction* hexClassesAction_ = nullptr;
    QAction* hexInspectorAction_ = nullptr;
    QList<QAction*> hexActions_;  // HX-11..HX-15: only for a document in hex
    QAction* wordWrapAction_ = nullptr;
    void applyWordWrap();
    std::optional<bool> showWhitespace_;
    QAction* whitespaceAction_ = nullptr;
    void applyWhitespace();
    int whitespaceMode() const;
    // The light/dark appearance is the application's, shared by every window: whether a theme
    // set it (not the system), and whether a window is setting it now, when the appearance's
    // changes are its own and not the system's (T-19).
    static inline bool forcedColorScheme_ = false;
    static inline bool resolvingTheme_ = false;
    QPointer<InfoBar> settingsMessage_;  // where the settings problems are shown
    QHash<QString, bool> markdownSource_;  // file -> shown as source (MD-06)
    QDockWidget* outline_ = nullptr;
    // TM-02: the terminals of the window (made on first use).
    plumacode::Terminals* terminals_ = nullptr;
    Qt::DockWidgetArea terminalArea_ = Qt::BottomDockWidgetArea;  // until the panel is made
    void applyTerminalSettings();
    void applyTerminalKeys();
    // A terminal among the documents (its tab closed, renamed, taken out).
    bool closeTerminalTab(QWidget* page);

    // TK-01: the folder's tasks (.plumacode/tasks.jsonc), read when it opens and when it changes.
    QList<tasks::Task> tasks_;
    QStringList taskProblems_;
    QFileSystemWatcher* tasksWatcher_ = nullptr;
    QList<QAction*> taskActions_;  // one a task, with its keys, in the window
    QPointer<InfoBar> tasksMessage_;
    bool tasksRead_ = false;
    QString tasksPath_;                     // the file last read,
    std::optional<QByteArray> tasksContent_;  // and what it had (none: no file)
    QString lastTask_;  // TK-02: the one run last, for Run Last Task
    void loadTasks();
    void tasksRead(const QString& path, const std::optional<QByteArray>& content, const QString& readError);
    void updateLastTaskAction();
    void fillTasksMenu(QMenu* menu);
    void configureTasks();

public:
    plumacode::Terminals* terminals();
    const QList<tasks::Task>& tasks() const { return tasks_; }
    // Runs the task of that name; false if there is none (or no terminal on this system).
    bool runTask(const QString& name);
    // TK-02: the task run last, again (while the folder still has it).
    bool runLastTask();
    // TM-04: Find, Find Next and Find Previous in the terminal that has the focus (its find bar
    // included): 0 show, 1 next (older), 2 previous. False: no terminal has it.
    bool findInTerminal(int what);

private:
    QTreeWidget* outlineTree_ = nullptr;
    QTimer* outlineTimer_ = nullptr;
    int outlineGeneration_ = 0;
    void rememberMarkdownMode(DocumentTab* tab);
    void applyRememberedMarkdownMode(DocumentTab* tab);
    void showOutline(const QList<plumamd::OutlineHeading>& headings, bool markdown);
    StatusBar* statusBar_ = nullptr;
    LineBlame* lineBlame_ = nullptr;  // GT-45
    PullComments* pullComments_ = nullptr;  // GH-09
    int commentLine_ = -1;  // GH-09: the line whose comments peekTab_ shows; -1: none
    // F-05: one watcher for each file system with open documents (this machine, servers).
    QHash<plumacode::FileSystem*, plumacode::FileWatcher*> watchers_;
    QTimer* diskCheckTimer_ = nullptr;
    QSet<QString> pendingDiskChecks_;
    QMenu* viewMenu_ = nullptr;
    QAction* viewTabsSeparator_ = nullptr;
};

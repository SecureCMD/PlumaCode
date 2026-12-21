// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/MainWindow.h"

#include "pdf/PdfView.h"

#include "core/MathExpression.h"

#include <QApplication>
#include <QAccessible>
#include <QActionGroup>
#include <QBoxLayout>
#include <QCloseEvent>
#include <QCursor>
#include <QDir>
#include <QDrag>
#include <QPainter>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QClipboard>
#include <QGuiApplication>
#include <QTimer>
#include <QHash>
#include <QKeySequence>
#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMenuBar>
#include <QMessageBox>
#include <QProgressDialog>
#include <QMimeData>
#include <QPushButton>
#include <QSysInfo>
#include <QSvgRenderer>
#include <QGraphicsOpacityEffect>
#include <QDialog>
#include <QHBoxLayout>
#include <QPixmap>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScrollBar>
#include <QSet>
#include <QShortcut>
#include <QSplitter>
#include <QContextMenuEvent>
#include <QTabBar>
#include <QTabWidget>
#include <QToolButton>
#include <QLineEdit>
#include <QLabel>
#include <QListWidget>
#include <QVBoxLayout>

#include <Scintilla.h>

#include <QDesktopServices>
#include <QDockWidget>
#include <QHeaderView>
#include <QInputDialog>
#include <QPointer>
#include <QScopedValueRollback>
#include <QScrollArea>
#include <QLocale>
#include <QStackedWidget>
#include <QStyle>
#include <QStyleHints>
#include <QThreadPool>
#include <QTreeWidget>
#include <QUrl>

#include <algorithm>
#include <cstring>
#include <tuple>

#include "app/CommandLine.h"
#include "core/SystemMemory.h"
#include "app/GitBase.h"
#include "core/LineDiff.h"
#include "core/ThemeImport.h"
#include "core/Zip.h"
#include "app/SettingsStore.h"
#include "app/WindowManager.h"
#include "git/GitRepository.h"
#include "git/RepositorySet.h"
#include "ui/git/RepositoriesPanel.h"
#include "ui/git/RepositoryWindow.h"
#include "fs/FileSystem.h"
#include "editor/EditorView.h"
#include "editor/LargeTextView.h"
#include "markdown/MarkdownView.h"
#include "macos/MacWindows.h"
#ifdef PLUMACODE_TERMINAL
#include "terminal/TerminalSession.h"
#include "terminal/TerminalView.h"
#include "terminal/Terminals.h"
#endif
#include "markdown/MdOutline.h"
#include "markdown/MdTable.h"
#include "remote/Connection.h"
#include "remote/RemotePath.h"
#include "remote/Wsl.h"
#include "fs/Paths.h"
#include "search/FileIndexer.h"
#include "editor/PixelFonts.h"
#include "ui/ChangeMarkers.h"
#include "ui/Chrome.h"
#include "ui/DocumentTab.h"
#include "ui/DosFileDialog.h"
#include "ui/FindBar.h"
#include "shared/Search.h"
#include "ui/FindInFilesPanel.h"
#include "ui/FunctionKeyBar.h"
#include "ui/MenuBarExtras.h"
#include "ui/GoToLineBar.h"
#include "core/HexTools.h"
#include "ui/HexEditor.h"
#include "ui/HexView.h"
#include "ui/InfoBar.h"
#include "ui/NewFileDialog.h"
#include "ui/QuickPanel.h"
#include "ui/RemoteDialogs.h"
#include "app/SessionStore.h"
#include "ui/SideBar.h"
#include "ui/LineBlame.h"
#include "ui/PullComments.h"
#include "ui/git/PullRequestsView.h"
#include "ui/ResourceMonitor.h"
#include "ui/StatusBar.h"
#include "ui/SystemIntegrationPanel.h"
#include "ui/TabGroup.h"
#include "ui/ThemeEditor.h"

namespace {

// Calls `changed` when a widget is shown, moves, changes size or its contents' size.
class GeometryWatcher : public QObject {
public:
    GeometryWatcher(QObject* parent, std::function<void()> changed) : QObject(parent), changed_(std::move(changed)) {}

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        switch (event->type()) {
        case QEvent::Show:
        case QEvent::Move:
        case QEvent::Resize:
        case QEvent::LayoutRequest: changed_(); break;
        default: break;
        }
        return QObject::eventFilter(watched, event);
    }

private:
    std::function<void()> changed_;
};


// G-04: a tab being dragged, by the window it comes from.
const QString kTabMime = QStringLiteral("application/x-plumacode-tab");

// G-04: laid over the groups while a tab is dragged: it shows where the tab would go and takes
// the drop (the editors under it would take it as text).
class TabDropOverlay : public QWidget {
public:
    using At = std::function<GroupGrid::Drop(const QPoint&)>;
    using Area = std::function<QRect(const GroupGrid::Drop&)>;
    using Dropped = std::function<void(const GroupGrid::Drop&, bool copy)>;

    TabDropOverlay(QWidget* parent, QByteArray source, At at, Area area, Dropped dropped)
        : QWidget(parent), source_(std::move(source)), at_(std::move(at)), area_(std::move(area)),
          dropped_(std::move(dropped)) {
        setAcceptDrops(true);
        setAttribute(Qt::WA_NoSystemBackground);
    }
    void setColour(const QColor& colour) { colour_ = colour; }

protected:
    void dragEnterEvent(QDragEnterEvent* event) override {
        if (event->mimeData()->data(kTabMime) != source_) return;
        event->acceptProposedAction();
        show(event->position().toPoint());
    }
    void dragMoveEvent(QDragMoveEvent* event) override {
        event->acceptProposedAction();
        show(event->position().toPoint());
    }
    void dragLeaveEvent(QDragLeaveEvent*) override {
        shown_ = {};
        update();
    }
    void dropEvent(QDropEvent* event) override {
        shown_ = {};
        update();
        // Copying (another view, G-03): Option on macOS, Ctrl elsewhere.
#ifdef Q_OS_MACOS
        const bool copy = event->modifiers() & Qt::AltModifier;
#else
        const bool copy = event->modifiers() & Qt::ControlModifier;
#endif
        event->acceptProposedAction();
        dropped_(at_(event->position().toPoint()), copy);
    }
    void paintEvent(QPaintEvent*) override {
        if (shown_.isEmpty()) return;
        QPainter painter(this);
        QColor fill = colour_;
        fill.setAlpha(70);
        painter.fillRect(shown_, fill);
        painter.setPen(QPen(colour_, 2));
        painter.drawRect(shown_.adjusted(1, 1, -1, -1));
    }

private:
    void show(const QPoint& pos) {
        const QRect area = area_(at_(pos));
        if (area != shown_) {
            shown_ = area;
            update();
        }
    }

    QByteArray source_;
    At at_;
    Area area_;
    Dropped dropped_;
    QColor colour_ = Qt::cyan;
    QRect shown_;
};

QStringList localFiles(const QMimeData* mime) {
    QStringList files;
    if (!mime || !mime->hasUrls()) return files;
    for (const QUrl& url : mime->urls())
        if (url.isLocalFile()) files.append(url.toLocalFile());
    return files;
}

}  // namespace

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
    // Menus first: building the native menu bar is slow on macOS and does not need fonts,
    // so it overlaps with the font database warm-up started in main(). The first widget
    // created afterwards initializes the style and waits for the fonts (~40 ms if it comes
    // before the menus).
    createMenus();
#ifdef Q_OS_MACOS
    qApp->installEventFilter(this);  // K-08: Option on its own
#endif
    // Settings before the first document, so that it starts with them.
    settings_ = new SettingsStore(SettingsStore::userPath(), this);
    updateTemplateFolders();
    resolveTheme();
    applyChrome();
    applyRemoteSettings();
    wordWrapAction_->setChecked(wordWrap());
    if (hexInspectorAction_) hexInspectorAction_->setChecked(hexInspector());
    applyHexDisplay();
    connect(settings_, &SettingsStore::changed, this, [this] {
        applySettings();
        showSettingsProblems();
    });
    commands_.applyKeymap(settings_->keymap());
    connect(settings_, &SettingsStore::keymapChanged, this, &MainWindow::applyKeymap);
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, [this] {
        // The system switched between light and dark. Not the windows' own changes (T-19): each
        // window would answer the other's, without end.
        if (resolvingTheme_ || forcedColorScheme_) return;
        if (settings_->settings().theme == plumacode::Settings::ThemeChoice::System) applySettings();
    });
    statusBar_ = new StatusBar(this);
    // GT-45: who changed the caret's line, as VS Code; a click shows that commit.
    lineBlame_ = new LineBlame(this);
    connect(lineBlame_, &LineBlame::changed, this, [this] { statusBar_->setBlame(lineBlame_->text(), lineBlame_->toolTip()); });
    connect(statusBar_, &StatusBar::resourceUsageClicked, this, &MainWindow::showResourceMonitor);
    // GH-09: the comments of the branch's pull request in the margin; what is shown follows them.
    pullComments_ = new PullComments(this);
    connect(pullComments_, &PullComments::changed, this, [this] {
        if (commentLine_ < 0 || !peekTab_) return;
        if (pullComments_->threadsAt(commentLine_).isEmpty()) closeChange();
        else showPullComments(commentLine_);
    });
    connect(statusBar_, &StatusBar::blameClicked, this, [this] {
        const std::optional<plumacode::gitparse::BlameLine> line = lineBlame_->current();
        GitRepository* repository = lineBlame_->repository();
        if (!line || line->uncommitted() || !repository) return;
        const QString oid = line->oid;
        openRepository(repository->root(), [oid](RepositoryWindow* window) { window->showCommit(oid); });
    });
    for (QMenu* menu : {statusBar_->languageMenu(), statusBar_->indentationMenu(), statusBar_->lineEndingMenu(),
                        statusBar_->encodingMenu()})
        viewMenu_->insertMenu(viewTabsSeparator_, menu);

    // The tabs, and under them the find and go-to-line bars when they are open.
    auto* central = new QWidget(this);
    central_ = new QVBoxLayout(central);
    central_->setContentsMargins(0, 0, 0, 0);
    central_->setSpacing(0);
    // The documents, and under them the Find in Files panel once it is used.
    docSplit_ = new QSplitter(Qt::Vertical, central);
    docSplit_->setChildrenCollapsible(false);
    // G-01: the groups of tabs, in a grid of columns and rows.
    tabs_ = createGroup();
    grid_ = new GroupGrid(tabs_, docSplit_);
    docSplit_->addWidget(grid_->widget());
    central_->addWidget(docSplit_);
    // F-08: the side bar goes at the left of this, when a folder opens.
    body_ = new QSplitter(Qt::Horizontal, this);
    body_->setChildrenCollapsible(false);
    body_->setHandleWidth(1);
    body_->addWidget(central);
    auto* frame = new QWidget(this);
    auto* frameLayout = new QVBoxLayout(frame);
    frameLayout->setContentsMargins(0, 0, 0, 0);
    frameLayout->setSpacing(0);
#ifdef Q_OS_MACOS
    // K-09: a menu bar inside the window too, as on Windows and Linux, above everything else.
    frameLayout->addWidget(windowMenuBar());
#endif
    // MAC-08: messages for the whole window (not a document's), as the first start's offer.
    windowBar_ = new InfoBar(frame);
    frameLayout->addWidget(windowBar_);
    frameLayout->addWidget(body_, 1);
    // K-06: the function keys, at the bottom.
    functionKeys_ = new FunctionKeyBar(frame);
    functionKeys_->hide();
    frameLayout->addWidget(functionKeys_);
    applyFunctionKeyBar();
    // MB-01: at the right of the menu bar inside the window, which full screen keeps.
    menuBarExtras_ = new MenuBarExtras(windowMenuBar());
    windowMenuBar()->setCornerWidget(menuBarExtras_, Qt::TopRightCorner);
    applyMenuBarExtras();
    setCentralWidget(frame);
    indexer_ = new plumacode::FileIndexer(this);
    indexer_->setFilter(folderFilter());
    setStatusBar(statusBar_);
    setAcceptDrops(true);
    resize(1000, 700);

    // The group with the focus is the current one.
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget*, QWidget* now) {
        if (!now) return;
        if (isAncestorOf(now)) zoneChanged();
        for (QTabWidget* group : grid_->groups())
            if (group != tabs_ && group->isAncestorOf(now)) setActiveGroup(group);
    });
    connect(statusBar_, &StatusBar::markdownModeToggleRequested, this, &MainWindow::toggleMarkdownMode);
    connect(statusBar_, &StatusBar::viewSwitchRequested, this, &MainWindow::switchView);
    connect(statusBar_, &StatusBar::branchClicked, this, &MainWindow::switchBranch);
    connect(statusBar_, &StatusBar::reopenRequested, this, [this](plumacode::Encoding encoding) {
        if (DocumentTab* tab = currentDocument()) reopen(tab, encoding);
    });

    // F-05: changes on disk. Editors often save in several steps (write a temporary file,
    // delete, rename), so changes are looked at once things have settled.
    diskCheckTimer_ = new QTimer(this);
    diskCheckTimer_->setSingleShot(true);
    diskCheckTimer_->setInterval(200);
    watcherFor(plumacode::FileSystem::local());
    connect(diskCheckTimer_, &QTimer::timeout, this, [this] {
        const QSet<QString> paths = std::exchange(pendingDiskChecks_, {});
        for (DocumentTab* tab : documents())
            if (paths.contains(tab->path())) checkDisk(tab);
        syncWatchedFiles();  // a replaced or deleted file is no longer watched
    });
    // Watchers are not enough on their own: they miss changes on network drives, and on
    // Windows Qt only reports a file whose modification time it sees change, which can lag
    // behind the write. So the document on screen is also checked every two seconds (one
    // stat() call), every document when the application comes back to the front, and each
    // one when its tab is shown.
    auto* poll = new QTimer(this);
    poll->setInterval(2000);
    connect(poll, &QTimer::timeout, this, [this] {
        // A server tells of its changes itself (R-15): no need to ask it every two seconds.
        if (DocumentTab* tab = currentDocument(); tab && !plumacode::paths::isRemote(tab->path())) checkDisk(tab);
    });
    poll->start();
    connect(qApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        if (state != Qt::ApplicationActive) return;
        checkAllDisks();
        if (!folder_.isEmpty()) indexer_->refresh();  // files may have come or gone meanwhile
    });

    newDocument();
    showSettingsProblems();
}

MainWindow::~MainWindow() {
    // Destroying the tabs moves the focus: the window must not hear about it half destroyed.
    disconnect(qApp, nullptr, this, nullptr);
    // Nor when its docks are hidden as it closes (the theme editor's would act on it).
    if (themeDock_) disconnect(themeDock_, nullptr, this, nullptr);
    if (themeEditor_) disconnect(themeEditor_, nullptr, this, nullptr);
}

bool MainWindow::systemIsDark() const {
    const Qt::ColorScheme scheme = QGuiApplication::styleHints()->colorScheme();
    if (scheme != Qt::ColorScheme::Unknown) return scheme == Qt::ColorScheme::Dark;
    const QPalette p = palette();
    return p.color(QPalette::Window).lightness() < p.color(QPalette::WindowText).lightness();
}

// The theme from the settings, and the matching light or dark appearance for the rest of the
// window (tabs, menus, bars), which Qt takes from the system unless told otherwise.
void MainWindow::resolveTheme() {
    using Choice = plumacode::Settings::ThemeChoice;
    const plumacode::Settings& s = settings_->settings();
    QStyleHints* hints = QGuiApplication::styleHints();
    const QScopedValueRollback<bool> resolving(resolvingTheme_, true);
    // Back to the system's appearance first, if an earlier theme had set one.
    if (forcedColorScheme_) {
        hints->unsetColorScheme();
        forcedColorScheme_ = false;
    }
    if (s.theme == Choice::Light || s.theme == Choice::Dark) {
        hints->setColorScheme(s.theme == Choice::Dark ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light);
        forcedColorScheme_ = true;
    }
    theme_ = s.resolveTheme(systemIsDark(), settings_->folder());
    const std::optional<plumacode::Theme>& preview = themePreview();
    if (preview) theme_ = *preview;  // T-03
    if (preview || s.theme == Choice::File || s.theme == Choice::Dos || s.theme == Choice::Bundled) {
        hints->setColorScheme(theme_.dark ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light);
        forcedColorScheme_ = true;
    }
}

// U-03: the window around the editors, from the theme's "ui" section (the DOS theme's blue
// panes, cyan status bar and grey dialogs); without one, the system's style.
void MainWindow::applyChrome() {
    const QString sheet = chrome::styleSheet(theme_.ui);
    if (grid_)
        for (QTabWidget* group : grid_->groups()) styleGroup(group);
    if (findBar_ && findBar_->property("plain").toBool() == theme_.ui.styled) {
        findBar_->setProperty("plain", !theme_.ui.styled);  // B-20: its own background, or the theme's
        findBar_->style()->unpolish(findBar_);
        findBar_->style()->polish(findBar_);
    }
    if (sheet == styleSheet()) return;
    pixelfonts::ensureLoaded(theme_.ui.fontFamily);
    setStyleSheet(sheet);
}

// TT-02: the button of the tabs that do not fit, drawn as a tab, has a chevron of the tabs'
// colours (the system's without a "ui" section).
void MainWindow::styleGroup(QTabWidget* group) {
    auto* tabs = qobject_cast<TabGroup*>(group);
    if (!tabs) return;
    if (theme_.ui.styled) tabs->setTabTextColours(QColor::fromRgb(theme_.ui.text), QColor::fromRgb(theme_.ui.activeTabText));
    else tabs->setTabTextColours({}, {});
}

void MainWindow::applySettings() {
    resolveTheme();
    applyChrome();
    applyFunctionKeyBar();
    applyMenuBarExtras();
    for (DocumentTab* tab : allTabs()) tab->applySettings(settings_->settings(), theme_, zoom_);
    applyTerminalSettings();
    applyWordWrap();
    applyWhitespace();
    for (DocumentTab* tab : allTabs()) tab->setHexInspectorVisible(hexInspector());
    if (hexInspectorAction_) hexInspectorAction_->setChecked(hexInspector());
    applyHexDisplay();
    // RM-03.
    statusBar_->setResourceUsageVisible(settings_->settings().resourceUsageInStatusBar);
    // MA-01.
    statusBar_->setMath(settings_->settings().mathEvaluate,
                        settings_->settings().mathDecimalComma ? plumacode::math::Decimal::Comma : plumacode::math::Decimal::Point);
    if (isActiveWindow()) plumacode::ResourceMonitor::instance()->setStatusBarShown(settings_->settings().resourceUsageInStatusBar);
    indexer_->setFilter(folderFilter());
    if (findInFiles_) findInFiles_->setFolderFilter(folderFilter());
    if (sideBar_) sideBar_->setFilter(folderFilter());
    applyRemoteSettings();
    if (lineBlame_) {
        const plumacode::Settings& s = settings_->settings();
        LineBlame::Options options;
        options.enabled = s.gitBlameStatusBar;
        options.format = s.gitBlameStatusBarTemplate;
        options.program = s.gitPath;
        options.maxBytes = qint64(s.gutterDiffMaxSize) * 1024 * 1024;
        lineBlame_->setOptions(options);
    }
    if (pullComments_) {
        const plumacode::Settings& s = settings_->settings();
        PullComments::Options options;
        options.enabled = s.gitPullRequestComments;
        options.program = s.gitPath;
        options.maxBytes = qint64(s.gutterDiffMaxSize) * 1024 * 1024;
        pullComments_->setOptions(options);
    }
    // GT-01: the repository window follows the theme of the window that opened it.
    // MR-01: every repository of the folder (and the depth looked into, which may have changed).
    if (repositories_) {
        for (GitRepository* repository : repositories_->repositories()) {
            repository->setProgram(settings_->settings().gitPath);
            if (RepositoryWindow* w = RepositoryWindow::of(repository)) {
                const plumacode::Settings& s = settings_->settings();
                w->setAppearance(theme_, theme_.editor.fontFamily.isEmpty() ? s.fontFamily : theme_.editor.fontFamily,
                                 theme_.editor.fontSize > 0 ? theme_.editor.fontSize : s.fontSize);
                w->setRemoteOptions(s.gitPullRebase, s.gitAutoFetch);
            }
        }
        if (!folder_.isEmpty()) findRepository();
    }
    if (repositoriesPanel_) repositoriesPanel_->setPullRebase(settings_->settings().gitPullRebase);
}

// Phase 7: how connections run ssh. The same for every window (they read the same file).
void MainWindow::applyRemoteSettings() {
    plumacode::remote::Connection::Options options = plumacode::remote::Connection::options();
    const plumacode::Settings::Remote& remote = settings_->settings().remote;
    options.ssh = remote.ssh.isEmpty() ? QStringLiteral("ssh") : remote.ssh;
    options.agentDir = remote.agentDir;
    plumacode::remote::Connection::setOptions(options);
}

FindInFilesPanel* MainWindow::findInFilesPanel() {
    if (!findInFiles_) {
        // B-21: a view of the side bar, as VS Code's Search.
        sidePanel();
        findInFiles_ = new FindInFilesPanel(sideStack_);
        sideStack_->addWidget(findInFiles_);
        findInFiles_->setReplacer([this](const QString& path, const plumacode::TextSearch& search, const QString& replace,
                                         const std::optional<QList<std::pair<int, qsizetype>>>& at) {
            return replaceInFile(path, search, replace, at);
        });
        findInFiles_->setSource(folder_, [this] { return indexer_->files(); });
        findInFiles_->setFolderFilter(folderFilter());
        // Listing, or about to (the index starts once the side bar has the folder's first entries).
        findInFiles_->setListing(indexer_->isScanning() || (!folder_.isEmpty() && indexer_->root() != folder_));
        connect(indexer_, &plumacode::FileIndexer::listed, findInFiles_, [this] {
            findInFiles_->setListing(indexer_->isScanning());
            findInFiles_->filesListed();
        });
        connect(findInFiles_, &FindInFilesPanel::openRequested, this,
                [this](const QString& path, int line, qsizetype column, qsizetype bytes) { openAt(path, line, column, bytes); });
        connect(findInFiles_, &FindInFilesPanel::closed, this, [this] {
            if (DocumentTab* tab = currentDocument()) tab->setFocus();
        });
    }
    return findInFiles_;
}

namespace {

// The replacements of `search` in `text`: all, or with `at` only the matches at those lines
// (1-based) and byte columns.
QList<std::pair<plumacode::TextRange, QByteArray>> replacementsIn(QByteArrayView text, const plumacode::TextSearch& search,
                                                                  const QString& replace,
                                                                  const std::optional<QList<std::pair<int, qsizetype>>>& at) {
    QList<std::pair<plumacode::TextRange, QByteArray>> all = search.replacements(text, replace);
    if (!at) return all;
    // Only those at these lines and columns: their offsets, in one pass over the lines.
    QList<std::pair<int, qsizetype>> wanted = *at;
    std::sort(wanted.begin(), wanted.end());
    QSet<qsizetype> starts;
    qsizetype lineStart = 0;
    int line = 1;
    for (const auto& [atLine, column] : wanted) {
        for (; line < atLine && lineStart >= 0; ++line) {
            lineStart = text.indexOf('\n', lineStart);
            if (lineStart >= 0) ++lineStart;
        }
        if (lineStart < 0) break;
        starts.insert(lineStart + column);
    }
    all.removeIf([&starts](const auto& edit) { return !starts.contains(edit.first.start); });
    return all;
}

}  // namespace

int MainWindow::replaceInFile(const QString& path, const plumacode::TextSearch& search, const QString& replace,
                              const std::optional<QList<std::pair<int, qsizetype>>>& at) {
    // Open in a window: changed there, as one step to undo. Saved if it had nothing unsaved, so
    // that the file says what the editor does (Find in Files reads the files); otherwise its
    // own unsaved changes are not written for it.
    for (MainWindow* window : appWindows())
        for (DocumentTab* tab : window->documents()) {
            if (tab->path() != path) continue;
            TextTarget* target = tab->textTarget();
            if (!target || tab->isLoading() || target->isReadOnly()) return -1;
            const bool wasSaved = !tab->isModified();
            const auto edits = replacementsIn(target->text(), search, replace, at);
            if (edits.isEmpty()) return 0;
            target->replace(edits);
            if (wasSaved && tab->save(path) != DocumentTab::SaveResult::Ok) return -1;
            return int(edits.size());
        }
    // On a server, only open documents are changed.
    if (plumacode::paths::isRemote(path)) return -1;
    // On disk: the bytes that were searched, with only the matches changed.
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return -1;
    const QByteArray bytes = file.readAll();
    file.close();
    if (plumacode::shared::looksBinary(std::string_view(bytes.constData(), size_t(bytes.size())))) return -1;
    const auto edits = replacementsIn(bytes, search, replace, at);
    if (edits.isEmpty()) return 0;
    QByteArray out;
    out.reserve(bytes.size());
    qsizetype done = 0;
    for (const auto& [range, text] : edits) {
        out.append(bytes.constData() + done, range.start - done);
        out.append(text);
        done = range.end;
    }
    out.append(bytes.constData() + done, bytes.size() - done);
    QSaveFile save(path);
    if (!save.open(QIODevice::WriteOnly) || save.write(out) != out.size() || !save.commit()) return -1;
    return int(edits.size());
}

bool MainWindow::openAt(const QString& path, int line, qsizetype column, qsizetype bytes) {
    if (!openFile(path)) return false;
    DocumentTab* tab = currentDocument();
    auto go = [tab, line, column, bytes] {
        TextTarget* target = tab->textTarget();
        if (!target) return;
        target->goToLine(line, 1);
        const qsizetype start = target->selection().start + column;
        target->select({start, start + bytes});
    };
    if (tab->isLoading()) {
        connect(tab, &DocumentTab::loadFinished, this, [go](bool ok) {
            if (ok) go();
        }, Qt::SingleShotConnection);
    } else {
        go();
    }
    tab->setFocus();
    return true;
}

plumacode::FolderFilter MainWindow::folderFilter() const {
    plumacode::FolderFilter filter;
    filter.folderExcludes = settings_->settings().folderExcludePatterns;
    filter.fileExcludes = settings_->settings().fileExcludePatterns;
    return filter;
}

bool MainWindow::openFolder(const QString& path) {
    // R-30: Windows' share of a WSL distribution ("\\wsl.localhost\Ubuntu\…"): inside it, with its agent.
    if (const auto wsl = plumacode::remote::fromWslShare(path)) return openFolder(*wsl);
    if (plumacode::paths::isRemote(path)) {
        // Phase 7: the tree says so if it is not there (the server answers later).
        folder_ = plumacode::paths::absolute(path);
        connectionFor(folder_);
    } else {
        const QFileInfo info(path);
        if (!info.isDir()) {
            showError(tr("Open Folder"), tr("%1 is not a folder.").arg(QDir::toNativeSeparators(info.absoluteFilePath())));
            return false;
        }
        folder_ = QDir::cleanPath(info.absoluteFilePath());
    }
    if (!sideBar_) {
        sidePanel();
        sideBar_ = new SideBar(sideStack_);
        sideBar_->setFilter(folderFilter());
        sideStack_->insertWidget(0, sideBar_);
        connect(sideBar_, &SideBar::fileActivated, this, [this](const QString& file) { openFile(file); });
        sideBar_->tree()->installEventFilter(this);  // K-05: Esc goes back to the document
        connect(sideBar_, &SideBar::openInNewWindowRequested, this, [this](const QString& path, bool folder) {
            if (folder) openFolderInNewWindow(path);
            else if (MainWindow* window = openNewWindow()) window->openFiles({path});
        });
        // FT-01: a file renamed or moved in the tree is the same document, now there (a
        // folder's, under its new name); a deleted one's tab tells it is gone.
        connect(sideBar_, &SideBar::renamed, this, [this](const QString& from, const QString& to) {
            for (DocumentTab* tab : documents()) {
                if (tab->isUntitled() || tab->document() != tab) continue;
                if (tab->path() == from) tab->moved(to);
                else if (tab->path().startsWith(from + u'/')) tab->moved(to + tab->path().mid(from.size()));
            }
            updateTabTitles();
            updateTitle();
            syncWatchedFiles();
        });
        connect(sideBar_, &SideBar::removed, this, [this](const QString& path) {
            for (DocumentTab* tab : documents())
                if (!tab->isUntitled() && (tab->path() == path || tab->path().startsWith(path + u'/'))) checkDisk(tab);
        });
        // GT-01: the repository a file or folder of the tree is in.
        connect(sideBar_, &SideBar::openRepositoryRequested, this, [this](const QString& path) {
            // GT-44: on a server, finding the repository takes a file for its folder.
            if (plumacode::paths::isRemote(path)) openRepository(path);
            else openRepository(QFileInfo(path).isDir() ? path : QFileInfo(path).absolutePath());
        });
    }
    sideBar_->setRoot(folder_);
    showSidePage(sideBar_);
    // The index is listed once the tree has its first folder: both read the disk, and the
    // folder's first entries should not wait behind tens of thousands of files.
    indexer_->setRoot(QString());
    auto start = [this, folder = folder_] {
        if (folder_ == folder && indexer_->root() != folder) indexer_->setRoot(folder);
    };
    connect(sideBar_, &SideBar::rootLoaded, this, start, Qt::SingleShotConnection);
    QTimer::singleShot(1000, this, start);  // in case the tree says nothing
    // R-05, R-23: the server's name and connection in the status bar.
    statusBar_->setConnection(connectionFor(folder_));
    if (findInFiles_) {
        findInFiles_->setSource(folder_, [this] { return indexer_->files(); });
        findInFiles_->setListing(true);
    }
    addRecentFile(folder_);
    settings_->setWorkspaceFolder(folder_);  // WS-12: its own settings, if it has them
    loadTasks();                             // TK-01: and its tasks
    updateTemplateFolders();
    refreshTreeStatus();  // DG-12
    findRepository();     // GT-05
    hideStartScreen();
    updateTitle();
    // WS-04: a window that had nothing open yet takes the state kept with the folder.
    const QList<DocumentTab*> docs = documents();
    if (!restoringWorkspace_ && session_ && grid_->count() == 1 && docs.size() == 1 && docs.first()->isPristine())
        restoreFolderState();
    return true;
}

bool MainWindow::saveFolderState(bool withUnsaved) {
    if (folder_.isEmpty() || !session_) return false;
    SessionStore store(session_->folderRoot(folder_));
    return store.save(this, withUnsaved);
}

void MainWindow::restoreWindowGeometry(const QByteArray& geometry) {
    restoreGeometry(geometry);
    if (windowState() & Qt::WindowFullScreen) setWindowState(windowState() & ~Qt::WindowFullScreen);
}

void MainWindow::setFullScreen(bool on) {
    if (on == isFullScreen()) return;
    setWindowState(on ? windowState() | Qt::WindowFullScreen : windowState() & ~Qt::WindowFullScreen);
}

bool MainWindow::restoreFolderState() {
    if (folder_.isEmpty() || !session_) return false;
    const QString root = session_->folderRoot(folder_);
    const std::optional<SessionStore::Session> saved = SessionStore(root).load();
    if (!saved) return false;
    QDir(root).removeRecursively();  // once: a later close keeps a newer state
    if (!isVisible() && !saved->geometry.isEmpty()) restoreWindowGeometry(saved->geometry);
    Workspace w = saved->workspace;
    w.folder = folder_;
    restoreWorkspace(w);
    restoreSession(saved->tabs, saved->current);
    return true;
}

plumacode::remote::Connection* MainWindow::connectionFor(const QString& path) {
    const std::optional<plumacode::remote::RemotePath> remote = plumacode::remote::parse(path);
    if (!remote) return nullptr;
    plumacode::remote::Connection* connection = plumacode::remote::Connection::to(remote->destination);
    connection->open();  // nothing if connected or connecting already
    return connection;
}

MainWindow* MainWindow::openNewWindow() {
    if (!manager_) return nullptr;
    MainWindow* window = manager_->newWindow();
    window->show();
    window->raise();
    window->activateWindow();
    return window;
}

void MainWindow::openFolderInNewWindow(const QString& folder) {
    // WS-03: a folder that has a window already is shown there.
    if (manager_) {
        if (MainWindow* window = manager_->windowWithFolder(folder)) {
            window->raise();
            window->activateWindow();
            return;
        }
    }
    if (MainWindow* window = openNewWindow()) window->openFolder(folder);
}

void MainWindow::openFolderInWindow(const QString& folder) {
    if (!manager_ || isEmptyWorkspace()) {
        if (manager_)
            if (MainWindow* window = manager_->windowWithFolder(folder); window && window != this) {
                window->raise();
                window->activateWindow();
                return;
            }
        openFolder(folder);
        return;
    }
    openFolderInNewWindow(folder);  // or its window, if it has one
}

bool MainWindow::isEmptyWorkspace() const {
    if (!folder_.isEmpty()) return false;
    for (DocumentTab* tab : documents())
        if (!tab->isUntitled() || tab->isModified()) return false;
    return true;
}

void MainWindow::connectToServer() {
    if (const QString folder = askRemoteFolder(); !folder.isEmpty()) openFolderInWindow(folder);
}

QString MainWindow::askRemoteFolder() {
    // The servers of recent folders and files come first.
    QStringList recent;
    for (const QString& path : std::as_const(recentFiles_))
        if (const auto r = plumacode::remote::parse(path); r && !recent.contains(r->destination)) recent.append(r->destination);
    ConnectDialog connect(recent, this);
    if (connect.exec() != QDialog::Accepted) return {};
    RemoteFolderDialog folder(connect.destination(), this);
    return folder.exec() == QDialog::Accepted ? folder.folder() : QString();
}

// R-30: a folder in a WSL distribution of Windows: which one (if there are several), then its
// folders, as a server's.
QString MainWindow::askWslFolder() {
    const QStringList names = plumacode::remote::wsl::distributions();
    if (names.isEmpty()) {
        showError(tr("Open Folder in WSL"),
                  tr("There is no WSL distribution to open. Install one with “wsl --install” in a terminal."));
        return {};
    }
    QString name = names.first();
    if (names.size() > 1) {
        bool ok = false;
        name = QInputDialog::getItem(this, tr("Open Folder in WSL"), tr("Distribution:"), names, 0, false, &ok);
        if (!ok) return {};
    }
    RemoteFolderDialog folder(plumacode::remote::kWslPrefix.toString() + name, this);
    return folder.exec() == QDialog::Accepted ? folder.folder() : QString();
}

void MainWindow::closeFolder() {
    statusBar_->setConnection(nullptr);
    folder_.clear();
    settings_->setWorkspaceFolder(QString());
    loadTasks();
    updateTemplateFolders();
    indexer_->setRoot(QString());
    if (findInFiles_) findInFiles_->setSource(QString(), {});
    if (sideBar_) sideBar_->setRoot(QString());
    // The folder's view goes with it; Search stays, saying there is no folder.
    if (sidePanel_ && sideStack_->currentWidget() == sideBar_) sidePanel_->hide();
    if (explorerButton_) explorerButton_->setEnabled(false);
    updateTitle();
}

bool MainWindow::isSideBarVisible() const {
    return sidePanel_ && !sidePanel_->isHidden();
}

void MainWindow::setSideBarVisible(bool visible) {
    if (!sidePanel_ || visible == isSideBarVisible()) return;
    // Nothing to show without a folder, unless Search is the view.
    if (visible && folder_.isEmpty() && sideStack_->currentWidget() != findInFiles_) return;
    if (!visible && body_->sizes().value(0) > 0) sideBarWidth_ = body_->sizes().value(0);
    sidePanel_->setVisible(visible);
    if (visible) body_->setSizes({sideBarWidth_, std::max(width() - sideBarWidth_, 200)});
    if (!visible && sidePanel_->isAncestorOf(QApplication::focusWidget()))
        if (DocumentTab* tab = currentDocument()) tab->setFocus();
}

QWidget* MainWindow::sidePanel() {
    if (sidePanel_) return sidePanel_;
    sidePanel_ = new QWidget(body_);
    sidePanel_->setObjectName(QStringLiteral("sidePanel"));
    auto* layout = new QVBoxLayout(sidePanel_);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto* header = new QWidget(sidePanel_);
    header->setObjectName(QStringLiteral("sidePanelHeader"));
    header->setAttribute(Qt::WA_StyledBackground);
    auto* row = new QHBoxLayout(header);
    row->setContentsMargins(4, 2, 4, 2);
    row->setSpacing(2);
    auto view = [header, row](const QString& text, const QString& tip) {
        auto* button = new QToolButton(header);
        button->setText(text);
        button->setToolTip(tip);
        button->setCheckable(true);
        button->setAutoRaise(true);
        button->setFocusPolicy(Qt::NoFocus);
        row->addWidget(button);
        return button;
    };
    explorerButton_ = view(tr("Explorer"), tr("The folder's files (Cmd/Ctrl+Shift+E)"));
    searchButton_ = view(tr("Search"), tr("Find and replace in the folder's files (Cmd/Ctrl+Shift+F)"));
    repositoriesButton_ = view(tr("Repositories"), tr("The git repositories of the folder's projects"));
    repositoriesButton_->setVisible(repositories_ && repositories_->several());
    connect(repositoriesButton_, &QToolButton::clicked, this, &MainWindow::showRepositories);
    row->addStretch();
    connect(explorerButton_, &QToolButton::clicked, this, [this] {
        if (sideBar_ && !folder_.isEmpty()) showSidePage(sideBar_);
        else explorerButton_->setChecked(false);
    });
    connect(searchButton_, &QToolButton::clicked, this, [this] {
        showSidePage(findInFilesPanel());
        findInFiles_->open();
    });
    sideStack_ = new QStackedWidget(sidePanel_);
    layout->addWidget(header);
    layout->addWidget(sideStack_, 1);
    body_->insertWidget(0, sidePanel_);
    body_->setStretchFactor(0, 0);
    body_->setStretchFactor(1, 1);
    sidePanel_->hide();
    return sidePanel_;
}

void MainWindow::showSidePage(QWidget* page) {
    sidePanel();
    if (!page) return;
    sideStack_->setCurrentWidget(page);
    explorerButton_->setChecked(page == sideBar_);
    explorerButton_->setEnabled(sideBar_ && !folder_.isEmpty());
    searchButton_->setChecked(page == findInFiles_);
    repositoriesButton_->setChecked(page && page == repositoriesPanel_);
    if (sidePanel_->isHidden()) {
        sidePanel_->show();
        body_->setSizes({sideBarWidth_, std::max(width() - sideBarWidth_, 200)});
    }
}

MainWindow::Workspace MainWindow::workspace() const {
    Workspace w;
    w.folder = folder_;
    if (grid_->count() > 1) w.grid = grid_->save();
    if (sideBar_ && !folder_.isEmpty()) w.expanded = sideBar_->expandedFolders();
    w.wordWrap = wordWrap_;
    w.markdownDark = markdownDark_;
    w.hexInspector = hexInspector_;
    w.hexDisplay = hexDisplay_;
    // TM-02: the side of the Terminal panel.
    Qt::DockWidgetArea area = terminalArea_;
#ifdef PLUMACODE_TERMINAL
    if (terminals_ && terminals_->hasDock()) area = dockWidgetArea(terminals_->dock());
#endif
    w.terminalSide = area == Qt::LeftDockWidgetArea    ? QStringLiteral("left")
                     : area == Qt::RightDockWidgetArea ? QStringLiteral("right")
                     : area == Qt::TopDockWidgetArea   ? QStringLiteral("top")
                                                       : QString();
    if (sideBar_) {
        w.sideBar = isSideBarVisible();
        w.sideBarWidth = w.sideBar ? body_->sizes().value(0) : sideBarWidth_;
    }
    return w;
}

void MainWindow::restoreWorkspace(const Workspace& w) {
    terminalArea_ = w.terminalSide == QLatin1String("left")    ? Qt::LeftDockWidgetArea
                    : w.terminalSide == QLatin1String("right") ? Qt::RightDockWidgetArea
                    : w.terminalSide == QLatin1String("top")   ? Qt::TopDockWidgetArea
                                                               : Qt::BottomDockWidgetArea;
#ifdef PLUMACODE_TERMINAL
    if (terminals_ && terminals_->hasDock()) terminals_->moveTo(terminalArea_, false);
#endif
    if (!w.grid.isEmpty()) applyLayout(w.grid);
    if (w.wordWrap) setWordWrap(*w.wordWrap);
    if (w.markdownDark) setMarkdownDark(w.markdownDark);
    if (w.hexInspector) setHexInspector(*w.hexInspector);
    if (w.hexDisplay) setHexDisplay(*w.hexDisplay);
    // A folder given on the command line stays.
    if (folder_.isEmpty() && !w.folder.isEmpty() && (plumacode::paths::isRemote(w.folder) || QFileInfo(w.folder).isDir())) {
        restoringWorkspace_ = true;
        openFolder(w.folder);  // R-21: a server's folder reconnects
        restoringWorkspace_ = false;
    }
    if (sideBar_ && !folder_.isEmpty() && folder_ == w.folder) sideBar_->expandFolders(w.expanded);
    if (!sideBar_ || folder_.isEmpty()) return;
    if (w.sideBarWidth > 0) sideBarWidth_ = w.sideBarWidth;
    body_->setSizes({sideBarWidth_, std::max(width() - sideBarWidth_, 200)});
    setSideBarVisible(w.sideBar);
}

void MainWindow::refreshIndexFor(const QString& savedPath) {
    if (folder_.isEmpty() || !savedPath.startsWith(folder_ + u'/')) return;
    if (!indexer_->files().contains(savedPath.mid(folder_.size() + 1))) indexer_->refresh();  // a new file
}

void MainWindow::setZoom(int points) {
    zoom_ = std::clamp(points, -8, 30);
    for (DocumentTab* tab : allTabs()) tab->setZoom(zoom_);
}

void MainWindow::zoomBy(int step) {
#ifdef PLUMACODE_TERMINAL
    // With the focus in a terminal, its size (all the window's terminals), not the documents'.
    plumacode::TerminalView* view = nullptr;
    for (QWidget* w = QApplication::focusWidget(); w && !view; w = w->parentWidget()) view = qobject_cast<plumacode::TerminalView*>(w);
    if (view && view->window() == this) {
        terminalZoom_ = step == 0 ? 0 : std::clamp(terminalZoom_ + step, -8, 30);
        applyTerminalSettings();
        return;
    }
#endif
    setZoom(step == 0 ? 0 : zoom_ + step);
}

void MainWindow::setWordWrap(bool on) {
    wordWrap_ = on;
    applyWordWrap();
}

void MainWindow::setMarkdownDark(std::optional<bool> dark) {
    // The theme's own appearance needs no override: a theme changed later then shows as it is.
    if (dark && *dark == plumacode::markdownIsDark(theme_)) dark.reset();
    markdownDark_ = dark;
    for (DocumentTab* tab : allTabs()) tab->setMarkdownDark(markdownDark_);
}

void MainWindow::toggleMarkdownAppearance() {
    setMarkdownDark(!markdownDark_.value_or(plumacode::markdownIsDark(theme_)));
}

void MainWindow::setShowWhitespace(bool on) {
    showWhitespace_ = on;
    applyWhitespace();
}

bool MainWindow::showWhitespace() const {
    return showWhitespace_.value_or(settings_->settings().renderWhitespace != plumacode::Settings::Whitespace::None);
}

int MainWindow::whitespaceMode() const {
    if (!showWhitespace()) return SCWS_INVISIBLE;
    // Turned on in the window with the setting at "none": everywhere.
    return settings_->settings().renderWhitespace == plumacode::Settings::Whitespace::Leading ? SCWS_VISIBLEONLYININDENT
                                                                                              : SCWS_VISIBLEALWAYS;
}

void MainWindow::applyWhitespace() {
    const int mode = whitespaceMode();
    for (DocumentTab* tab : allTabs()) tab->editor()->setWhitespaceMode(mode);
    if (whitespaceAction_) whitespaceAction_->setChecked(showWhitespace());
}

bool MainWindow::wordWrap() const {
    return wordWrap_.value_or(settings_->settings().wordWrap);
}

void MainWindow::applyWordWrap() {
    const bool on = wordWrap();
    for (DocumentTab* tab : allTabs()) tab->setWordWrap(on);
    if (wordWrapAction_) wordWrapAction_->setChecked(on);
}

void MainWindow::setHexInspector(bool on) {
    hexInspector_ = on;
    for (DocumentTab* tab : allTabs()) tab->setHexInspectorVisible(on);
    if (hexInspectorAction_) hexInspectorAction_->setChecked(on);
}

void MainWindow::setHexDisplay(const plumacode::hextools::Display& display) {
    hexDisplay_ = display;
    applyHexDisplay();
}

plumacode::hextools::Display MainWindow::hexDisplay() const {
    return hexDisplay_.value_or(settings_->settings().hexDisplay);
}

void MainWindow::applyHexDisplay() {
    const plumacode::hextools::Display d = hexDisplay();
    if (grid_)  // not yet while the window is built
        for (DocumentTab* tab : allTabs()) tab->setHexDisplay(d);
    for (QAction* a : std::as_const(hexGroupActions_)) a->setChecked(a->data().toInt() == d.group);
    for (QAction* a : std::as_const(hexEncodingActions_)) a->setChecked(a->data().toInt() == int(d.encoding));
    if (hexDecimalAction_) hexDecimalAction_->setChecked(d.decimalOffsets);
    if (hexBinaryAction_) hexBinaryAction_->setChecked(d.binary);
    if (hexClassesAction_) hexClassesAction_->setChecked(d.byteClasses);
}

bool MainWindow::hexInspector() const {
    return hexInspector_.value_or(settings_->settings().hexInspector);
}

void MainWindow::rememberMarkdownMode(DocumentTab* tab) {
    if (tab->isMarkdownView() && !tab->isUntitled()) markdownSource_.insert(tab->path(), tab->markdownSourceMode());
}

void MainWindow::applyRememberedMarkdownMode(DocumentTab* tab) {
    if (!tab->isMarkdownView()) return;
    const auto it = markdownSource_.constFind(tab->path());
    if (it != markdownSource_.cend()) tab->setMarkdownSourceMode(*it);
}

bool MainWindow::toggleImagePreview() {
    DocumentTab* tab = currentDocument();
    if (!tab || !tab->toggleImagePreview()) return false;
    tab->setFocus();
    currentChanged();
    return true;
}

bool MainWindow::toggleMarkdownMode() {
    DocumentTab* tab = currentDocument();
    if (!tab) return false;
    // IM-01: an image goes between the preview and its code (Cmd/Ctrl+E too).
    if (tab->isImage()) return toggleImagePreview();
    if (tab->isView() || !tab->views().isEmpty()) {
        // G-03: the Markdown view shows a document once; its other views close first.
        if (!tab->isMarkdown()) return false;
        tab = tab->document();
        for (DocumentTab* view : tab->views()) discardTab(view);
        showTab(tab);
    }
    if (!tab->toggleMarkdownMode()) return false;
    rememberMarkdownMode(tab);
    tab->setFocus();
    return true;
}

bool MainWindow::goToHeading(DocumentTab* tab, const QString& anchor) {
    auto slug = [](const QString& text) {  // GitHub's anchors: "My Title!" -> "my-title"
        QString out;
        for (const QChar c : text.toLower()) {
            if (c.isLetterOrNumber() || c == u'-' || c == u'_') out += c;
            else if (c.isSpace()) out += u'-';
        }
        return out;
    };
    for (const plumamd::OutlineHeading& h : plumamd::outline(QString::fromUtf8(tab->content()))) {
        if (slug(h.text) == anchor.toLower() || h.text.compare(anchor, Qt::CaseInsensitive) == 0) {
            tab->textTarget()->goToLine(h.line + 1, 1);
            return true;
        }
    }
    tab->infoBar()->showMessage(tr("There is no heading \"%1\" in this document.").arg(anchor), {{tr("OK"), nullptr}});
    return false;
}

namespace {

// MD-21: where "/x.md" starts for a document: its repository's root, else the window's
// folder if the document is in it, else the document's own folder.
QString linkRoot(const QString& document, const QString& windowFolder) {
    const QString folder = QFileInfo(document).absolutePath();
    for (QDir dir(folder);; ) {
        if (QFileInfo::exists(dir.filePath(QStringLiteral(".git")))) return dir.absolutePath();
        if (!dir.cdUp()) break;
    }
    if (!windowFolder.isEmpty() && !plumacode::paths::isRemote(windowFolder)) {
        const QString root = QDir(windowFolder).absolutePath();
        if (folder == root || folder.startsWith(root + u'/')) return root;
    }
    return folder;
}

// MD-21: a link as Markdown writers mean it: "notes" for notes.md, a folder for its README.
QString linkTarget(const QString& path) {
    const QFileInfo info(path);
    if (info.isDir()) {
        for (const char* name : {"README.md", "readme.md", "Readme.md", "index.md"}) {
            const QString readme = QDir(path).filePath(QString::fromLatin1(name));
            if (QFileInfo(readme).isFile()) return readme;
        }
        return path;
    }
    if (!info.exists() && info.suffix().isEmpty()) {
        for (const char* suffix : {".md", ".markdown"}) {
            const QString file = path + QString::fromLatin1(suffix);
            if (QFileInfo(file).isFile()) return file;
        }
    }
    return path;
}

}  // namespace

void MainWindow::openLink(DocumentTab* tab, const QString& link) {
    const QString trimmed = link.trimmed();
    if (trimmed.isEmpty()) return;
    // A heading of this document.
    if (trimmed.startsWith(u'#')) {
        goToHeading(tab, QUrl::fromPercentEncoding(trimmed.mid(1).toUtf8()));
        return;
    }
    const QUrl url(trimmed);
    if (url.isValid() && !url.scheme().isEmpty() && !url.isLocalFile() && url.scheme().size() > 1) {
        openExternal(url);  // https:, mailto:… (a one-letter "scheme" is a Windows drive)
        return;
    }
    // A local file, relative to the document.
    QString path = url.isLocalFile() ? url.toLocalFile() : trimmed;
    const QString anchor = url.isLocalFile() ? url.fragment() : QUrl::fromPercentEncoding(path.section(u'#', 1).toUtf8());
    path = QUrl::fromPercentEncoding(path.section(u'#', 0, 0).section(u'?', 0, 0).toUtf8());
    if (path.isEmpty()) return;
    const bool fromRoot = !url.isLocalFile() && path.startsWith(u'/') && !QFileInfo::exists(path);
    if (QFileInfo(path).isRelative() || fromRoot) {
        if (tab->isUntitled()) {
            tab->infoBar()->showMessage(tr("Save the document first: %1 is relative to its folder.").arg(path), {{tr("OK"), nullptr}});
            return;
        }
        // A document on a server links to files there: they open in a tab (a server has no
        // application to show the others with).
        if (plumacode::paths::isRemote(tab->path())) {
            if (fromRoot) {
                const QString root = !folder_.isEmpty() && plumacode::paths::isRemote(folder_) ? folder_ : plumacode::paths::parent(tab->path());
                openRemote(root + path);
            } else {
                openRemote(plumacode::paths::parent(tab->path()) + u'/' + path);
            }
            return;
        }
        path = fromRoot ? linkRoot(tab->path(), folder_) + path : QFileInfo(tab->path()).dir().absoluteFilePath(path);
    }
    path = linkTarget(path);
    const QFileInfo info(path);
    if (!info.exists()) {
        tab->infoBar()->showMessage(tr("Cannot find %1.").arg(QDir::toNativeSeparators(info.absoluteFilePath())),
                                    {{tr("OK"), nullptr}});
        return;
    }
    QFile file(info.absoluteFilePath());
    const bool text = info.isFile() && file.open(QIODevice::ReadOnly) && !plumacode::looksBinary(file.peek(8192));
    if (!text) {
        openExternal(QUrl::fromLocalFile(info.absoluteFilePath()));  // folders, images, PDFs…
        return;
    }
    if (!openFile(info.absoluteFilePath())) return;
    DocumentTab* opened = currentDocument();
    if (!anchor.isEmpty() && opened && QFileInfo(opened->path()) == info) goToHeading(opened, anchor);
}

void MainWindow::openExternal(const QUrl& url) {
    QDesktopServices::openUrl(url);
}

QDockWidget* MainWindow::outlinePanel() {
    if (outline_) return outline_;
    outline_ = new QDockWidget(tr("Outline"), this);
    outline_->setObjectName(QStringLiteral("outline"));
    outline_->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
    outlineTree_ = new QTreeWidget(outline_);
    outlineTree_->setHeaderHidden(true);
    outlineTree_->setAccessibleName(tr("Outline"));
    outlineTree_->setUniformRowHeights(true);
    outlineTree_->setFrameShape(QFrame::NoFrame);
    outline_->setWidget(outlineTree_);
    addDockWidget(Qt::RightDockWidgetArea, outline_);
    outline_->hide();
    connect(outlineTree_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item) {
        const QVariant line = item->data(0, Qt::UserRole);
        DocumentTab* tab = currentDocument();
        if (!tab || !line.isValid()) return;
        tab->textTarget()->goToLine(line.toInt() + 1, 1);
        tab->setFocus();
    });
    connect(outlineTree_, &QTreeWidget::itemClicked, outlineTree_, &QTreeWidget::itemActivated);
    connect(outline_, &QDockWidget::visibilityChanged, this, [this](bool visible) {
        if (visible) refreshOutline();
    });
    outlineTimer_ = new QTimer(this);
    outlineTimer_->setSingleShot(true);
    outlineTimer_->setInterval(300);
    connect(outlineTimer_, &QTimer::timeout, this, &MainWindow::refreshOutline);
    return outline_;
}

void MainWindow::refreshOutline() {
    if (!outline_) return;
    outlineTimer_->stop();
    DocumentTab* tab = currentDocument();
    const bool markdown = tab && tab->language().lexer && qstrcmp(tab->language().lexer, "markdown") == 0;
    const int generation = ++outlineGeneration_;
    if (!markdown) {
        showOutline({}, false);
        return;
    }
    // Small documents at once; large ones on another thread, so that typing does not wait.
    const QString text = QString::fromUtf8(tab->content());
    if (text.size() < 200 * 1024) {
        showOutline(plumamd::outline(text), true);
        return;
    }
    QThreadPool::globalInstance()->start([text, generation, self = QPointer<MainWindow>(this)] {
        QList<plumamd::OutlineHeading> headings = plumamd::outline(text);
        QMetaObject::invokeMethod(QCoreApplication::instance(), [self, generation, headings] {
            if (self && self->outlineGeneration_ == generation) self->showOutline(headings, true);
        }, Qt::QueuedConnection);
    });
}

void MainWindow::showOutline(const QList<plumamd::OutlineHeading>& headings, bool markdown) {
    outlineTree_->clear();
    if (headings.isEmpty()) {
        auto* empty = new QTreeWidgetItem(outlineTree_, {markdown ? tr("No headings") : tr("Outlines show the headings of Markdown documents.")});
        empty->setFlags(Qt::NoItemFlags);
        return;
    }
    // Nested by level: each heading goes under the last one with a smaller level.
    QList<std::pair<int, QTreeWidgetItem*>> parents;
    for (const plumamd::OutlineHeading& h : headings) {
        while (!parents.isEmpty() && parents.last().first >= h.level) parents.removeLast();
        auto* item = parents.isEmpty() ? new QTreeWidgetItem(outlineTree_) : new QTreeWidgetItem(parents.last().second);
        item->setText(0, h.text.isEmpty() ? tr("(empty heading)") : h.text);
        item->setData(0, Qt::UserRole, h.line);
        item->setToolTip(0, tr("Line %1").arg(h.line + 1));
        parents.append({h.level, item});
    }
    outlineTree_->expandAll();
}

// C-05: as VS Code's, the user's settings, and the defaults to copy from in the group at the
// right, read-only.
bool MainWindow::openSettings() {
    QString error;
    if (!settings_->ensureFile(&error)) {
        showError(tr("Settings"), tr("Cannot create %1:\n%2").arg(QDir::toNativeSeparators(settings_->path()), error));
        return false;
    }
    const QString user = QFileInfo(settings_->path()).absoluteFilePath();
    // Where the settings are already, there; the defaults beside them.
    if (DocumentTab* open = findTab(user)) showTab(open);
    QTabWidget* from = tabs_;
    if (settings_->ensureDefaultsFile(&error)) {
        const QString defaults = QFileInfo(settings_->defaultsPath()).absoluteFilePath();
        if (DocumentTab* open = findTab(defaults); !open || groupOf(open) == from) {
            QTabWidget* right = grid_->neighbour(from, Side::Right);
            if (!right) {
                right = createGroup();
                grid_->split(from, right, Side::Right);
            }
            if (open) moveToGroup(open, grid_->groups().indexOf(right));
            setActiveGroup(right);
            openFile(defaults);
        }
        setActiveGroup(from);
    }
    if (!openFile(user)) return false;
    showSettingsProblems();  // next to the file, where they can be fixed
    return true;
}

bool MainWindow::openDefaultSettings() {
    QString error;
    if (!settings_->ensureDefaultsFile(&error)) {
        showError(tr("Default Settings"), tr("Cannot create %1:\n%2").arg(QDir::toNativeSeparators(settings_->defaultsPath()), error));
        return false;
    }
    return openFile(settings_->defaultsPath());
}

bool MainWindow::openKeybindings() {
    QString error;
    if (!settings_->ensureKeybindingsFile(&error)) {
        showError(tr("Key Bindings"), tr("Cannot create %1:\n%2").arg(QDir::toNativeSeparators(settings_->keybindingsPath()), error));
        return false;
    }
    if (!openFile(settings_->keybindingsPath())) return false;
    showSettingsProblems();
    return true;
}

QStringList MainWindow::keymapProblems() const {
    QStringList problems = settings_->keymapProblems();
    for (const Keymap::Binding& b : settings_->userBindings())
        if (!b.command.isEmpty() && !commands_.contains(b.command))
            problems << tr("binding %1: \"%2\" is not a command").arg(b.index).arg(b.command);
    return problems;
}

QStringList MainWindow::keymapWarnings() const {
    // K-07b: keys that take another's place. Not mistakes (the binding applies), but the user
    // should know what they lose.
    QStringList warnings;
    auto name = [](const QKeySequence& keys) { return keys.toString(QKeySequence::NativeText); };
    // Keys the system keeps for itself: PlumaCode may never see them.
    struct Reserved {
        const char* keys;
        const char* what;
    };
#if defined(Q_OS_MACOS)
    // On macOS, Qt's "Ctrl" is the Command key and "Meta" the Control key.
    static const Reserved reserved[] = {{"F11", QT_TR_NOOP("show the desktop")}, {"Meta+F2", QT_TR_NOOP("the menu bar")}, {"Meta+F3", QT_TR_NOOP("the Dock")},
                                        {"Ctrl+Space", QT_TR_NOOP("Spotlight")}, {"Ctrl+Tab", QT_TR_NOOP("switching applications")},
                                        {"Ctrl+H", QT_TR_NOOP("hiding PlumaCode")}};
#elif defined(Q_OS_WIN)
    static const Reserved reserved[] = {{"Alt+F4", QT_TR_NOOP("closing the window")}, {"Alt+Tab", QT_TR_NOOP("switching windows")},
                                        {"Ctrl+Esc", QT_TR_NOOP("the Start menu")}, {"Ctrl+Alt+Del", QT_TR_NOOP("the security screen")}};
#else
    static const Reserved reserved[] = {{"Alt+Tab", QT_TR_NOOP("switching windows")}, {"Ctrl+Alt+Del", QT_TR_NOOP("the session")},
                                        {"Ctrl+Alt+Backspace", QT_TR_NOOP("the session")}};
#endif
    const QList<Keymap::Binding>& user = settings_->userBindings();
    QHash<QKeySequence, int> seen;  // the user's keys, to the binding that used them first
    for (const Keymap::Binding& b : user) {
        if (const auto first = seen.constFind(b.keys); first != seen.cend())
            warnings << tr("bindings %1 and %2 both use %3: %2 applies").arg(first.value()).arg(b.index).arg(name(b.keys));
        else
            seen.insert(b.keys, b.index);
        if (b.command.isEmpty()) continue;  // the user took the keys away on purpose
        const QString before = Keymap::defaults().commandFor(b.keys);
        if (!before.isEmpty() && before != b.command)
            warnings << tr("binding %1: %2 runs \"%3\" instead of \"%4\"").arg(b.index).arg(name(b.keys), b.command, before);
    }
    for (const Reserved& r : reserved) {
        const QKeySequence keys(QString::fromLatin1(r.keys), QKeySequence::PortableText);
        const QString command = settings_->keymap().commandFor(keys);
        if (!command.isEmpty())
            warnings << tr("%1 (\"%2\") is the system's (%3): it may never reach PlumaCode")
                            .arg(name(keys), command, tr(r.what));
    }
    return warnings;
}

// C-05: the // in front of those lines goes, in the editor: saving applies them (and Undo puts
// it back). A line that is not what it was when the file was read is left alone.
void MainWindow::uncommentSettings(DocumentTab* tab, const QList<plumacode::Settings::Commented>& settings) {
    EditorView* editor = tab->editor();
    if (!editor || tab->isMarkdownView() || tab->isHexView()) return;
    static const QRegularExpression slashes(QStringLiteral(R"(^(\s*)//\s?)"));
    editor->send(SCI_BEGINUNDOACTION);
    for (const plumacode::Settings::Commented& c : settings) {
        const sptr_t start = editor->send(SCI_POSITIONFROMLINE, c.line - 1);
        const sptr_t end = editor->send(SCI_GETLINEENDPOSITION, c.line - 1);
        if (start < 0 || end < start) continue;
        const QString line = QString::fromUtf8(reinterpret_cast<const char*>(editor->send(SCI_GETRANGEPOINTER, start, end - start)), end - start);
        const QRegularExpressionMatch m = slashes.match(line);
        if (!m.hasMatch() || !line.contains(u'"' + c.key.section(u'.', -1) + u'"')) continue;
        const QByteArray indent = m.captured(1).toUtf8();
        editor->send(SCI_SETTARGETRANGE, start, start + m.capturedLength(0));  // ASCII: bytes as chars
        editor->send(SCI_REPLACETARGET, indent.size(), sptr_t(indent.constData()));
    }
    editor->send(SCI_ENDUNDOACTION);
    tab->setFocus();
}

// Problems in the settings or key bindings files show in a bar: on that file's tab when it is
// open, else on the current document. Fixing them hides it.
void MainWindow::showSettingsProblems() {
    const QStringList& problems = settings_->problems();
    const QStringList bindingProblems = keymapProblems();
    const QStringList bindingWarnings = keymapWarnings();
    if (settingsMessage_) settingsMessage_->dismiss();
    // C-05: settings commented out with a changed value: told only on the settings' tab (where
    // they were just saved or opened), as a note left on purpose would be told forever.
    DocumentTab* userTab = findTab(QFileInfo(settings_->path()).absoluteFilePath());
    const QList<plumacode::Settings::Commented> commented = userTab ? settings_->commentedOut() : QList<plumacode::Settings::Commented>();
    if (problems.isEmpty() && bindingProblems.isEmpty() && bindingWarnings.isEmpty() && commented.isEmpty()) return;
    DocumentTab* settingsTab = problems.isEmpty() && commented.isEmpty() ? nullptr : userTab;
    DocumentTab* bindingsTab = bindingProblems.isEmpty() && bindingWarnings.isEmpty()
                                   ? nullptr
                                   : findTab(QFileInfo(settings_->keybindingsPath()).absoluteFilePath());
    DocumentTab* tab = settingsTab ? settingsTab : bindingsTab ? bindingsTab : currentDocument();
    if (!tab) return;
    QStringList text;
    QList<InfoBar::Action> actions;
    if (!problems.isEmpty()) {
        text << tr("Problems in settings.jsonc (the other settings apply): %1").arg(problems.join(QStringLiteral("; ")));
        if (!settingsTab) actions.append({tr("Open Settings"), [this] { openSettings(); }});
    }
    if (!commented.isEmpty()) {
        QStringList items;
        bool nested = false;
        for (const plumacode::Settings::Commented& c : commented) {
            items << tr("\"%1\": %2 (line %3)").arg(c.key, c.value).arg(c.line);
            nested = nested || c.nested;
        }
        text << tr("These settings do not apply because they are commented out (the // in front): %1. "
                   "Remove the // to use them.")
                    .arg(items.join(QStringLiteral(", ")));
        // In an object that is commented out too, the object's lines need it as well: by hand.
        if (!nested && !settingsTab->isModified())
            actions.append({tr("Remove the //"), [this, tab = QPointer<DocumentTab>(settingsTab), commented] {
                if (tab) uncommentSettings(tab, commented);
            }});
    }
    if (!bindingProblems.isEmpty()) {
        text << tr("Problems in keybindings.jsonc (the other bindings apply): %1").arg(bindingProblems.join(QStringLiteral("; ")));
        if (!bindingsTab) actions.append({tr("Open Key Bindings"), [this] { openKeybindings(); }});
    }
    if (!bindingWarnings.isEmpty()) {
        text << tr("Keys in keybindings.jsonc that take another's place: %1").arg(bindingWarnings.join(QStringLiteral("; ")));
        if (!bindingsTab && bindingProblems.isEmpty()) actions.append({tr("Open Key Bindings"), [this] { openKeybindings(); }});
    }
    actions.append({tr("OK"), nullptr});
    tab->infoBar()->showMessage(text.join(u'\n'), actions);
    settingsMessage_ = tab->infoBar();
}

void MainWindow::createMenus() {
    // Every menu item is a command (B-04): its id names it in keybindings.jsonc, and its keys
    // come from the keymap (applyKeymap()), not from here.
    using Fn = std::function<void()>;
    auto command = [this](QMenu* menu, const char* id, const QString& text, Fn fn) {
        QAction* action = menu->addAction(text, this, std::move(fn));
        // On macOS, Qt moves an item whose text starts with "Config", "Options", "Setup",
        // "Settings", "Preferences", "About" or "Quit" to the application menu, in place of the
        // real one ("Configure Tasks…" took Settings…'s place). Only the items that say so go.
        action->setMenuRole(QAction::NoRole);
        commands_.add(QString::fromLatin1(id), action, menu->title().remove(u'&'));
        return action;
    };

    QMenu* file = menuBar()->addMenu(tr("&File"));
    command(file, "new_file", tr("&New File"), [this] { newDocument(); });
    command(file, "new_window", tr("New &Window"), [this] { emit newWindowRequested(); });
    command(file, "open_file", tr("&Open…"), [this] { openFiles(askOpenPaths()); });
    command(file, "prompt_open_folder", tr("Open &Folder…"), [this] {
        if (const QString path = askOpenFolder(); !path.isEmpty()) openFolderInWindow(path);
    });
    command(file, "connect_to_server", tr("Connect to Ser&ver…"), [this] { connectToServer(); });
    // R-30: only where there is WSL (Windows).
    if (plumacode::remote::wsl::available())
        command(file, "open_wsl_folder", tr("Open Folder in WSL…"), [this] {
            if (const QString folder = askWslFolder(); !folder.isEmpty()) openFolderInWindow(folder);
        });
    // WS-02: the same, in a window of their own.
    QMenu* inNewWindow = file->addMenu(tr("O&pen in New Window"));
    command(inNewWindow, "open_file_in_new_window", tr("&File…"), [this] {
        if (const QStringList paths = askOpenPaths(); !paths.isEmpty())
            if (MainWindow* w = openNewWindow()) w->openFiles(paths);
    });
    command(inNewWindow, "open_folder_in_new_window", tr("F&older…"), [this] {
        if (const QString path = askOpenFolder(); !path.isEmpty()) openFolderInNewWindow(path);
    });
    command(inNewWindow, "connect_to_server_in_new_window", tr("&Server…"), [this] {
        if (const QString folder = askRemoteFolder(); !folder.isEmpty()) openFolderInNewWindow(folder);
    });
    if (plumacode::remote::wsl::available())
        command(inNewWindow, "open_wsl_folder_in_new_window", tr("Folder in &WSL…"), [this] {
            if (const QString folder = askWslFolder(); !folder.isEmpty()) openFolderInNewWindow(folder);
        });
    // B-04: also in the status bar's server menu; here they are in the palette too.
    command(file, "reconnect", tr("R&econnect to Server"), [this] {
        if (plumacode::remote::Connection* server = connectionFor(folder_)) server->open();
    });
    command(file, "disconnect", tr("Disconnect fro&m Server"), [this] {
        if (plumacode::remote::Connection* server = connectionFor(folder_)) server->close();
    });
    // F-07: filled when shown.
    recentMenu_ = file->addMenu(tr("Open &Recent"));
    connect(recentMenu_, &QMenu::aboutToShow, this, &MainWindow::fillRecentMenu);
    file->addSeparator();
    command(file, "save", tr("&Save"), [this] {
        if (DocumentTab* tab = currentDocument()) save(tab);
    });
    command(file, "save_as", tr("Save &As…"), [this] {
        if (DocumentTab* tab = currentDocument()) saveAs(tab);
    });
    command(file, "save_all", tr("Save A&ll"), [this] { saveAll(); });
    file->addSeparator();
    command(file, "close_file", tr("&Close Tab"), [this] {
        // TT-06: with no tabs left, as in VS Code, it closes the window.
        if (DocumentTab* tab = currentDocument()) closeTab(tab);
        else if (tabs_ && closeTerminalTab(tabs_->currentWidget())) return;
        else if (allTabs().isEmpty()) close();
    });
    command(file, "close_folder", tr("Close Fol&der"), [this] { closeFolder(); });
    command(file, "close_window", tr("Close W&indow"), [this] { close(); });
    file->addSeparator();
    // On macOS this goes to the application menu ("PlumaCode → Settings…", Cmd+,).
    command(file, "edit_settings", tr("Se&ttings…"), [this] { openSettings(); })->setMenuRole(QAction::PreferencesRole);
    // C-05: on macOS next to Settings…, in the application menu.
    QAction* defaultSettings = command(file, "default_settings", tr("Default Settin&gs"), [this] { openDefaultSettings(); });
    defaultSettings
#ifdef Q_OS_MACOS
        ->setMenuRole(QAction::ApplicationSpecificRole);
#else
        ->setMenuRole(QAction::NoRole);
#endif
    command(file, "edit_keybindings", tr("&Key Bindings…"), [this] { openKeybindings(); })->setMenuRole(QAction::NoRole);
    // SYS-01: the file types PlumaCode opens, and on macOS Finder (MAC-02, MAC-03), in the
    // application menu there.
    QAction* systemIntegration = command(file, "system_integration", tr("S&ystem Integration…"), [this] { showSystemIntegration(); });
    systemIntegration
#ifdef Q_OS_MACOS
        ->setMenuRole(QAction::ApplicationSpecificRole);
#else
        ->setMenuRole(QAction::NoRole);
#endif
#ifdef Q_OS_MACOS
    // MAC-05.
    QAction* installCommand = command(file, "install_command", tr("Install 'plumacode' Command…"), [this] { this->installCommand(); });
    installCommand->setMenuRole(QAction::ApplicationSpecificRole);
    // MAC-09: Qt puts every window's into the one application menu; only the active window's
    // are shown (showAppMenuOf()).
    appMenuActions_ = {defaultSettings, systemIntegration, installCommand};
    for (MainWindow* other : appWindows())
        if (other != this) {
            for (QAction* action : appMenuActions_) action->setVisible(false);
            break;
        }
#endif
    command(file, "exit", tr("&Quit"), [this] {
        if (manager_) emit quitRequested();
        else close();
    })->setMenuRole(QAction::QuitRole);

    auto* edit = menuBar()->addMenu(tr("&Edit"));
    // Edit actions go to the find field when it has the focus, else to the document's view.
    using FieldFn = std::function<void(QLineEdit*)>;
    using ViewFn = std::function<void(QTextEdit*)>;
    using EditorFn = std::function<void(EditorView*)>;
    using HexFn = std::function<void(HexView*)>;
    using LargeFn = std::function<void(LargeTextView*)>;
    auto editCommand = [this, edit, command](const char* id, const QString& text, FieldFn field, ViewFn markdown, EditorFn code, HexFn hex,
                                             LargeFn large) {
        command(edit, id, text, [this, field, markdown, code, hex, large] {
            if (auto* line = qobject_cast<QLineEdit*>(QApplication::focusWidget())) {
                field(line);
            } else if (DocumentTab* tab = currentDocument()) {
                if (LargeTextView* l = tab->largeView()) large(l);  // JS-05
                else if (HexEditor* h = tab->hexEditor()) hex(h->view());
                else if (plumamd::MarkdownView* view = tab->markdownView()) markdown(view);
                else code(tab->editor());
            }
        });
    };
    auto message = [](int message) { return [message](EditorView* e) { e->send(message); }; };
    editCommand("undo", tr("&Undo"), &QLineEdit::undo, &QTextEdit::undo,
                [this](EditorView* e) {
                    // JS-06: at the start of a text formatted from the large file view, back to it.
                    if (DocumentTab* tab = currentDocument(); tab && tab->undoIntoLarge()) return;
                    e->send(SCI_UNDO);
                },
                &HexView::undo, &LargeTextView::undo);
    editCommand("redo", tr("&Redo"), &QLineEdit::redo, &QTextEdit::redo, message(SCI_REDO), &HexView::redo, &LargeTextView::redo);
    edit->addSeparator();
    // As in Sublime, with nothing selected they cut or copy the whole line (and pasting it
    // then inserts it as a line above the caret).
    // TB-10: in Markdown, selected cells by themselves (the pipes stay).
    editCommand("cut", tr("Cu&t"), &QLineEdit::cut, [](QTextEdit* v) { static_cast<plumamd::MarkdownView*>(v)->cutText(); },
                &EditorView::cut, &HexView::cut, &LargeTextView::cut);
    editCommand("copy", tr("&Copy"), &QLineEdit::copy, [](QTextEdit* v) { static_cast<plumamd::MarkdownView*>(v)->copyText(); },
                &EditorView::copy, &HexView::copy, &LargeTextView::copy);
    editCommand("paste", tr("&Paste"), &QLineEdit::paste, &QTextEdit::paste, &EditorView::paste, &HexView::paste, &LargeTextView::paste);
    edit->addSeparator();
    editCommand("select_all", tr("Select &All"), &QLineEdit::selectAll, &QTextEdit::selectAll, message(SCI_SELECTALL), &HexView::selectAll, &LargeTextView::selectAll);
    edit->addSeparator();
    // Commands of the code editor; the Markdown view does not have them.
    using CodeFn = std::function<void(EditorView*)>;
    auto codeCommand = [this, command](QMenu* menu, const char* id, const QString& text, CodeFn fn) {
        return command(menu, id, text, [this, fn] {
            DocumentTab* tab = currentDocument();
            if (tab && !tab->isMarkdownView() && !tab->isHexView() && !tab->isLargeView()) fn(tab->editor());
        });
    };
    codeCommand(edit, "toggle_comment", tr("Toggle Comme&nt"), &EditorView::toggleComment);

    // E-05.
    QMenu* line = edit->addMenu(tr("&Line"));
    codeCommand(line, "indent", tr("&Indent"), &EditorView::indentLines);
    codeCommand(line, "unindent", tr("&Unindent"), &EditorView::outdentLines);
    line->addSeparator();
    codeCommand(line, "duplicate_line", tr("&Duplicate Line"), &EditorView::duplicateLines);
    codeCommand(line, "delete_line", tr("D&elete Line"), &EditorView::deleteLines);
    codeCommand(line, "join_lines", tr("&Join Lines"), &EditorView::joinLines);
    line->addSeparator();
    codeCommand(line, "swap_line_up", tr("Move Line U&p"), [](EditorView* e) { e->moveLines(-1); });
    codeCommand(line, "swap_line_down", tr("Move Line Do&wn"), [](EditorView* e) { e->moveLines(1); });
    line->addSeparator();
    codeCommand(line, "insert_line_before", tr("Insert Line &Before"), [](EditorView* e) { e->insertLine(true); });
    codeCommand(line, "insert_line_after", tr("Insert Line &After"), [](EditorView* e) { e->insertLine(false); });
    // E-07.
    QMenu* folding = edit->addMenu(tr("Code &Folding"));
    codeCommand(folding, "fold", tr("&Fold"), &EditorView::fold);
    codeCommand(folding, "unfold", tr("&Unfold"), &EditorView::unfold);
    codeCommand(folding, "fold_all", tr("Fold &All"), &EditorView::foldAll);
    codeCommand(folding, "unfold_all", tr("Unfold A&ll"), &EditorView::unfoldAll);
    // E-06.
    codeCommand(edit, "move_to_brackets", tr("Go to &Matching Bracket"), &EditorView::goToMatchingBracket);
    // JS-03: only on JSON (moving whitespace would break other code).
    auto reformatJson = [this](bool minify) {
        return [this, minify](EditorView* editor) {
            if (!editor->language().lexer || std::strcmp(editor->language().lexer, "json") != 0) {
                statusBar_->showMessage(tr("Only a JSON document can be formatted or minified."), 5000);
                return;
            }
            currentDocument()->reformatJson(minify);
        };
    };
    codeCommand(edit, "format_json", tr("Format &JSON"), reformatJson(false));
    codeCommand(edit, "minify_json", tr("Minif&y JSON"), reformatJson(true));
    // MA-03: the result of the selected expression, copied or in place of it.
    auto selectionResult = [this]() -> std::optional<QString> {
        DocumentTab* tab = currentDocument();
        const QStringList pieces = tab ? tab->selectedTextPieces(1 << 20) : QStringList();
        const QString expression = plumacode::math::selectionExpression(pieces);
        const auto decimal = settings_->settings().mathDecimalComma ? plumacode::math::Decimal::Comma : plumacode::math::Decimal::Point;
        const plumacode::math::Result r = expression.isEmpty() ? plumacode::math::Result{0, 1} : plumacode::math::evaluate(expression, decimal);
        if (!r.ok()) {
            statusBar_->showMessage(expression.isEmpty() ? tr("Select an expression first.")
                                                         : tr("The selection is not an expression (column %1).").arg(r.error),
                                    5000);
            return std::nullopt;
        }
        return plumacode::math::format(r, plumacode::math::Output::Decimal, decimal);
    };
    command(edit, "math_copy_result", tr("Copy Result of Selection"), [this, selectionResult] {
        if (const auto result = selectionResult()) {
            QApplication::clipboard()->setText(*result);
            statusBar_->showMessage(tr("Copied %1").arg(*result), 3000);
        }
    });
    command(edit, "math_replace_with_result", tr("Replace Selection with Result"), [this, selectionResult] {
        DocumentTab* tab = currentDocument();
        const auto result = selectionResult();
        if (!tab || !result) return;
        if (plumamd::MarkdownView* view = tab->markdownView()) {
            QTextCursor c = view->textCursor();
            c.insertText(*result);
            view->setTextCursor(c);
            return;
        }
        // Every selection becomes the one result, in one undo step.
        EditorView* e = tab->editor();
        const QByteArray text = result->toUtf8();
        std::vector<std::pair<sptr_t, sptr_t>> ranges;
        for (sptr_t i = 0; i < e->send(SCI_GETSELECTIONS); ++i)
            ranges.emplace_back(e->send(SCI_GETSELECTIONNSTART, i), e->send(SCI_GETSELECTIONNEND, i));
        std::sort(ranges.begin(), ranges.end());
        const sptr_t first = ranges.front().first;
        e->send(SCI_BEGINUNDOACTION);
        for (auto it = ranges.rbegin(); it != ranges.rend(); ++it) {  // from the end: the others stay put
            e->send(SCI_SETTARGETRANGE, it->first, it->second);
            e->send(SCI_REPLACETARGET, text.size(), reinterpret_cast<sptr_t>(text.constData()));
        }
        e->send(SCI_ENDUNDOACTION);
        e->send(SCI_SETSEL, first + text.size(), first + text.size());
    });
    // TB-11: a new table where the caret is, in a Markdown document (in the preview, at its
    // first cell; in the source, its Markdown after the current line).
    command(edit, "insert_table", tr("&Insert Table"), [this] {
        DocumentTab* tab = currentDocument();
        if (!tab || !tab->isMarkdown() || tab->isHexView() || tab->isLargeView()) {
            statusBar_->showMessage(tr("A table can only be inserted in a Markdown document."), 5000);
            return;
        }
        if (plumamd::MarkdownView* view = tab->markdownView()) {
            view->insertTable();
            view->setFocus();
            return;
        }
        EditorView* e = tab->editor();
        const sptr_t lineNumber = e->send(SCI_LINEFROMPOSITION, e->send(SCI_GETCURRENTPOS));
        const sptr_t start = e->send(SCI_POSITIONFROMLINE, lineNumber);
        const sptr_t end = e->send(SCI_GETLINEENDPOSITION, lineNumber);
        QByteArray bytes(int(end - start), Qt::Uninitialized);
        Sci_TextRangeFull range{{start, end}, bytes.data()};
        if (end > start) e->send(SCI_GETTEXTRANGEFULL, 0, reinterpret_cast<sptr_t>(&range));
        const QString line = QString::fromUtf8(bytes.constData(), int(end - start));
        const QString prefix = plumamd::table::linePrefix(line);
        const QString table = plumamd::table::newTable(3, 2, prefix, [](int n) { return tr("Column %1").arg(n); }).join(u'\n');
        const bool empty = line.trimmed().isEmpty() || line == prefix;
        const QByteArray text = (empty ? table + u'\n' : u'\n' + prefix + u'\n' + table).toUtf8();
        const sptr_t at = empty ? start : end;
        e->send(SCI_BEGINUNDOACTION);
        if (empty) e->send(SCI_DELETERANGE, start, end - start);
        e->send(SCI_INSERTTEXT, at, reinterpret_cast<sptr_t>(text.constData()));
        e->send(SCI_ENDUNDOACTION);
        // The first header selected, to type over.
        const sptr_t header = lineNumber + (empty ? 0 : 2);
        const sptr_t cell = e->send(SCI_POSITIONFROMLINE, header) + prefix.toUtf8().size() + 2;
        e->send(SCI_SETSEL, cell, cell + tr("Column %1").arg(1).toUtf8().size());
        e->setFocus();
    });

    // HX-13..HX-15: the hex editor's tools on the selected bytes; only there.
    using HexToolFn = std::function<void(HexEditor*)>;
    auto hexCommand = [this, command](QMenu* menu, const char* id, const QString& text, HexToolFn fn) {
        QAction* action = command(menu, id, text, [this, fn] {
            if (DocumentTab* tab = currentDocument(); tab && tab->hexEditor()) fn(tab->hexEditor());
        });
        action->setEnabled(false);
        hexActions_.append(action);
        return action;
    };
    QMenu* bytes = edit->addMenu(tr("&Bytes"));
    // HX-11: the data inspector beside the hex view, in all the window's documents.
    hexInspectorAction_ = command(bytes, "toggle_hex_inspector", tr("&Data Inspector"), [this] { setHexInspector(!hexInspector()); });
    hexInspectorAction_->setCheckable(true);  // checked once the settings are read
    bytes->addSeparator();
    using CodeFormat = plumacode::hextools::CodeFormat;
    QMenu* copyAs = bytes->addMenu(tr("Copy &As"));
    hexCommand(copyAs, "hex_copy_as_hex", tr("&Hex Digits"), [](HexEditor* h) { h->copyAs(CodeFormat::Hex); });
    hexCommand(copyAs, "hex_copy_as_c", tr("&C Array"), [](HexEditor* h) { h->copyAs(CodeFormat::C); });
    hexCommand(copyAs, "hex_copy_as_python", tr("&Python Bytes"), [](HexEditor* h) { h->copyAs(CodeFormat::Python); });
    hexCommand(copyAs, "hex_copy_as_base64", tr("&Base64"), [](HexEditor* h) { h->copyAs(CodeFormat::Base64); });
    hexCommand(copyAs, "hex_copy_as_escaped", tr("&Escaped String"), [](HexEditor* h) { h->copyAs(CodeFormat::Escaped); });
    bytes->addSeparator();
    using Tool = HexEditor::BytesTool;
    hexCommand(bytes, "hex_fill", tr("&Fill Selection…"), [](HexEditor* h) { h->openBytesBar(Tool::Fill); });
    hexCommand(bytes, "hex_insert", tr("&Insert Bytes…"), [](HexEditor* h) { h->openBytesBar(Tool::Insert); });
    hexCommand(bytes, "hex_operation", tr("&Operation on Selection…"), [](HexEditor* h) { h->openBytesBar(Tool::Xor); });
    // HX-29.
    hexCommand(bytes, "hex_xor_key", tr("Find XOR &Key…"), &HexEditor::showXorKeys);
    // HX-34.
    hexCommand(bytes, "hex_relative_search", tr("Relative Searc&h…"), &HexEditor::showRelativeSearch);
    // HX-27.
    hexCommand(bytes, "hex_yara", tr("&YARA Rules…"), &HexEditor::showYara);
    bytes->addSeparator();
    hexCommand(bytes, "hex_reverse", tr("&Reverse Bytes"), &HexEditor::reverseSelection);
    hexCommand(bytes, "hex_swap_16", tr("Swap Byte Order, &16-bit"), [](HexEditor* h) { h->swapSelection(2); });
    hexCommand(bytes, "hex_swap_32", tr("Swap Byte Order, &32-bit"), [](HexEditor* h) { h->swapSelection(4); });
    hexCommand(bytes, "hex_swap_64", tr("Swap Byte Order, &64-bit"), [](HexEditor* h) { h->swapSelection(8); });
    // HX-28: the result in a new document.
    QMenu* convert = bytes->addMenu(tr("Con&vert"));
    QMenu* decodeMenu = convert->addMenu(tr("&Decode or Decompress"));
    QMenu* encodeMenu = convert->addMenu(tr("&Encode or Compress"));
    auto openConverted = [this](HexEditor* h, std::optional<plumacode::codecs::Codec> codec, bool decode) {
        plumacode::codecs::Codec used{};
        const std::optional<QByteArray> result = h->convert(codec, decode, &used);
        if (!result) {
            statusBar_->showMessage(h->message()->text(), 5000);
            return;
        }
        const QString source = currentDocument() ? currentDocument()->fileName() : QString();
        DocumentTab* tab = newDocument();
        tab->setUntitledName(decode ? tr("%1, %2 decoded").arg(source, plumacode::codecs::codecName(used))
                                    : tr("%1, %2").arg(source, plumacode::codecs::codecName(used)));
        tab->startNewHex(*result);
        updateTabTitles();
    };
    hexCommand(decodeMenu, "hex_decode_auto", tr("&Automatic, from the First Bytes"),
               [openConverted](HexEditor* h) { openConverted(h, std::nullopt, true); });
    decodeMenu->addSeparator();
    {
        using plumacode::codecs::Codec;
        const std::pair<Codec, QString> codecTexts[] = {
            {Codec::Zlib, tr("&zlib")},     {Codec::Deflate, tr("&Deflate (Raw)")}, {Codec::Gzip, tr("&gzip")},
            {Codec::Xz, tr("&xz")},         {Codec::Lzma, tr("&LZMA (.lzma)")},     {Codec::Base64, tr("&Base64")},
            {Codec::HexText, tr("&Hex Digits")},
        };
        for (const auto& [codec, text] : codecTexts) {
            const Codec c = codec;
            const QByteArray id = plumacode::codecs::codecId(c).toLatin1();
            hexCommand(decodeMenu, QByteArray("hex_decode_" + id).constData(), text, [openConverted, c](HexEditor* h) { openConverted(h, c, true); });
            hexCommand(encodeMenu, QByteArray("hex_encode_" + id).constData(), text, [openConverted, c](HexEditor* h) { openConverted(h, c, false); });
        }
    }
    // HX-33.
    QMenu* files = bytes->addMenu(tr("Fil&es and Patches"));
    hexCommand(files, "hex_insert_file", tr("&Insert File…"), [this](HexEditor* h) {
        const QString path = QFileDialog::getOpenFileName(this, tr("Insert File"));
        if (!path.isEmpty() && !h->insertFile(path)) statusBar_->showMessage(h->message()->text(), 5000);
    });
    hexCommand(files, "hex_save_selection", tr("&Save Selection As…"), [this](HexEditor* h) {
        if (h->view()->selection().second <= h->view()->selection().first) {
            statusBar_->showMessage(tr("Select the bytes first."), 3000);
            return;
        }
        const QString path = QFileDialog::getSaveFileName(this, tr("Save Selection As"));
        if (!path.isEmpty() && !h->saveSelection(path)) statusBar_->showMessage(h->message()->text(), 5000);
    });
    files->addSeparator();
    auto exportPatch = [this](HexEditor* h, plumacode::patches::Format format) {
        const bool ips = format == plumacode::patches::Format::Ips;
        DocumentTab* tab = currentDocument();
        const QString base = tab && !tab->path().isEmpty() ? QFileInfo(tab->path()).completeBaseName() : QStringLiteral("changes");
        const QString path = QFileDialog::getSaveFileName(this, ips ? tr("Create IPS Patch") : tr("Create BPS Patch"),
                                                          base + (ips ? QStringLiteral(".ips") : QStringLiteral(".bps")),
                                                          ips ? tr("IPS patches (*.ips)") : tr("BPS patches (*.bps)"));
        if (!path.isEmpty() && !h->exportPatch(path, format)) statusBar_->showMessage(h->message()->text(), 5000);
    };
    hexCommand(files, "hex_create_ips", tr("Create I&PS Patch…"), [exportPatch](HexEditor* h) { exportPatch(h, plumacode::patches::Format::Ips); });
    hexCommand(files, "hex_create_bps", tr("Create &BPS Patch…"), [exportPatch](HexEditor* h) { exportPatch(h, plumacode::patches::Format::Bps); });
    hexCommand(files, "hex_apply_patch", tr("&Apply Patch…"), [this](HexEditor* h) {
        const QString path = QFileDialog::getOpenFileName(this, tr("Apply Patch"), {}, tr("Patches (*.ips *.bps);;All files (*)"));
        if (!path.isEmpty() && !h->applyPatch(path)) statusBar_->showMessage(h->message()->text(), 5000);
    });
    // HX-32: firmware files as the bytes they describe, and back.
    files->addSeparator();
    command(files, "hex_open_records", tr("&Open Intel HEX or S-Record…"), [this] {
        const QString path = QFileDialog::getOpenFileName(this, tr("Open Intel HEX or S-Record"), {},
                                                          tr("Firmware (*.hex *.ihex *.ihx *.srec *.s19 *.s28 *.s37 *.mot);;All files (*)"));
        if (!path.isEmpty()) openRecords(path);
    });
    auto exportRecords = [this](HexEditor* h, plumacode::records::Format format) {
        const bool intel = format == plumacode::records::Format::IntelHex;
        QString suggested = h->recordsPath();
        if (suggested.isEmpty() || h->recordsFormat() != format) {
            DocumentTab* tab = currentDocument();
            const QString base = tab && !tab->path().isEmpty() ? QFileInfo(tab->path()).completeBaseName() : QStringLiteral("firmware");
            suggested = base + (intel ? QStringLiteral(".hex") : QStringLiteral(".srec"));
        }
        const QString path = QFileDialog::getSaveFileName(this, intel ? tr("Export as Intel HEX") : tr("Export as S-Record"), suggested);
        if (!path.isEmpty() && !h->exportRecords(path, format)) statusBar_->showMessage(h->message()->text(), 5000);
    };
    hexCommand(files, "hex_export_ihex", tr("Export as Intel &HEX…"), [exportRecords](HexEditor* h) { exportRecords(h, plumacode::records::Format::IntelHex); });
    hexCommand(files, "hex_export_srec", tr("Export as S-Re&cord…"), [exportRecords](HexEditor* h) { exportRecords(h, plumacode::records::Format::SRecord); });
    bytes->addSeparator();
    hexCommand(bytes, "hex_checksums", tr("&Checksums…"), &HexEditor::showChecksums);
    // HX-20.
    hexCommand(bytes, "hex_statistics", tr("Byte S&tatistics…"), &HexEditor::showStatistics);
    hexCommand(bytes, "hex_strings", tr("E&xtract Strings"), &HexEditor::showStrings);
    // HX-16.
    hexCommand(bytes, "hex_structure", tr("Str&ucture"), &HexEditor::showStructure);
    // HX-17.
    bytes->addSeparator();
    hexCommand(bytes, "hex_add_bookmark", tr("Add &Bookmark…"), &HexEditor::openBookmarkBar);
    hexCommand(bytes, "hex_next_bookmark", tr("&Next Bookmark"), [this](HexEditor* h) {
        if (!h->view()->goToBookmark(true)) statusBar_->showMessage(tr("No more bookmarks."), 3000);
    });
    hexCommand(bytes, "hex_prev_bookmark", tr("&Previous Bookmark"), [this](HexEditor* h) {
        if (!h->view()->goToBookmark(false)) statusBar_->showMessage(tr("No more bookmarks."), 3000);
    });
    hexCommand(bytes, "hex_clear_bookmarks", tr("C&lear Bookmarks"), [](HexEditor* h) { h->view()->setBookmarks({}); });
    // HX-26: addresses and pointers.
    QMenu* addresses = bytes->addMenu(tr("Addre&sses"));
    hexCommand(addresses, "hex_base_address", tr("Set &Base Address…"), &HexEditor::openBaseAddress);
    addresses->addSeparator();
    hexCommand(addresses, "hex_follow_16", tr("Follow &16-bit Pointer"), [](HexEditor* h) { h->followPointer(2); });
    hexCommand(addresses, "hex_follow_32", tr("Follow &32-bit Pointer"), [](HexEditor* h) { h->followPointer(4); });
    hexCommand(addresses, "hex_follow_64", tr("Follow &64-bit Pointer"), [](HexEditor* h) { h->followPointer(8); });
    addresses->addSeparator();
    hexCommand(addresses, "hex_back", tr("Go Bac&k"), [this](HexEditor* h) {
        if (!h->view()->back()) statusBar_->showMessage(tr("Nowhere to go back to."), 3000);
    });
    hexCommand(addresses, "hex_forward", tr("Go &Forward"), [this](HexEditor* h) {
        if (!h->view()->forward()) statusBar_->showMessage(tr("Nowhere to go forward to."), 3000);
    });
    // HX-18: how the window's hex editors show the bytes.
    bytes->addSeparator();
    QMenu* show = bytes->addMenu(tr("Sho&w"));
    QMenu* group = show->addMenu(tr("&Group By"));
    auto* groups = new QActionGroup(group);
    for (const auto& [n, id, text] : {std::tuple{1, "hex_group_1", tr("&1 Byte")}, std::tuple{2, "hex_group_2", tr("&2 Bytes")},
                                      std::tuple{4, "hex_group_4", tr("&4 Bytes")}, std::tuple{8, "hex_group_8", tr("&8 Bytes")}}) {
        const int size = n;  // not the binding itself: lambdas capture bindings only since C++20
        QAction* a = hexCommand(group, id, text, [this, size](HexEditor*) {
            plumacode::hextools::Display d = hexDisplay();
            d.group = size;
            setHexDisplay(d);
        });
        a->setCheckable(true);
        a->setData(size);
        groups->addAction(a);
        hexGroupActions_.append(a);
    }
    hexDecimalAction_ = hexCommand(show, "hex_decimal_offsets", tr("Decimal Off&sets"), [this](HexEditor*) {
        plumacode::hextools::Display d = hexDisplay();
        d.decimalOffsets = !d.decimalOffsets;
        setHexDisplay(d);
    });
    hexDecimalAction_->setCheckable(true);
    QMenu* encoding = show->addMenu(tr("Text &Encoding"));
    auto* encodings = new QActionGroup(encoding);
    using plumacode::hextools::TextEncoding;
    for (const auto& [e, id, text] : {std::tuple{TextEncoding::Ascii, "hex_encoding_ascii", tr("&ASCII")},
                                      std::tuple{TextEncoding::Latin1, "hex_encoding_latin1", tr("&Latin-1")},
                                      std::tuple{TextEncoding::Utf8, "hex_encoding_utf8", tr("&UTF-8")},
                                      std::tuple{TextEncoding::Ebcdic, "hex_encoding_ebcdic", tr("&EBCDIC (037)")}}) {
        const TextEncoding chosen = e;
        QAction* a = hexCommand(encoding, id, text, [this, chosen](HexEditor*) {
            plumacode::hextools::Display d = hexDisplay();
            d.encoding = chosen;
            setHexDisplay(d);
        });
        a->setCheckable(true);
        a->setData(int(chosen));
        encodings->addAction(a);
        hexEncodingActions_.append(a);
    }
    // HX-37, HX-35.
    hexBinaryAction_ = hexCommand(show, "hex_binary", tr("&Bits"), [this](HexEditor*) {
        plumacode::hextools::Display d = hexDisplay();
        d.binary = !d.binary;
        setHexDisplay(d);
    });
    hexBinaryAction_->setCheckable(true);
    hexClassesAction_ = hexCommand(show, "hex_byte_colours", tr("Colour by Byte &Kind"), [this](HexEditor*) {
        plumacode::hextools::Display d = hexDisplay();
        d.byteClasses = !d.byteClasses;
        setHexDisplay(d);
    });
    hexClassesAction_->setCheckable(true);
    // HX-34: per document.
    show->addSeparator();
    hexCommand(show, "hex_char_table", tr("Character &Table…"), [this](HexEditor* h) {
        const QString path = QFileDialog::getOpenFileName(this, tr("Character Table"), {}, tr("Character tables (*.tbl);;All files (*)"));
        if (!path.isEmpty() && !h->loadCharTable(path)) statusBar_->showMessage(h->message()->text(), 5000);
    });
    hexCommand(show, "hex_no_char_table", tr("&No Character Table"), [](HexEditor* h) { h->view()->setCharTable(nullptr); });
    // HX-31.
    show->addSeparator();
    hexCommand(show, "hex_picture", tr("Bytes as &Image"), &HexEditor::showPicture);
    hexCommand(show, "hex_disassemble", tr("&Disassemble"), &HexEditor::showDisassembly);  // HX-24

    // E-02. Esc goes back to a single selection (Scintilla's own key).
    QMenu* selection = menuBar()->addMenu(tr("&Selection"));
    codeCommand(selection, "find_under_expand", tr("Add &Next Occurrence"), &EditorView::addNextOccurrence);
    codeCommand(selection, "find_under_expand_skip", tr("&Skip Occurrence"), &EditorView::skipOccurrence);
    codeCommand(selection, "find_all_under", tr("Select All &Occurrences"), &EditorView::selectAllOccurrences);
    selection->addSeparator();
    codeCommand(selection, "split_selection_into_lines", tr("Split into &Lines"), &EditorView::splitSelectionIntoLines);
    codeCommand(selection, "add_caret_above", tr("Add Caret &Above"), [](EditorView* e) { e->addCaret(-1); });
    codeCommand(selection, "add_caret_below", tr("Add Caret &Below"), [](EditorView* e) { e->addCaret(1); });
    selection->addSeparator();
    codeCommand(selection, "expand_selection_to_line", tr("Expand to Lin&e"), &EditorView::expandSelectionToLine);

    QMenu* find = menuBar()->addMenu(tr("F&ind"));
    // HX-07: in the hex editor, its own bar finds bytes.
    auto hex = [this]() -> HexEditor* {
        DocumentTab* tab = currentDocument();
        return tab ? tab->hexEditor() : nullptr;
    };
    // JS-05: and in the large file view, its own.
    auto large = [this]() -> LargeTextView* {
        DocumentTab* tab = currentDocument();
        return tab ? tab->largeView() : nullptr;
    };
    command(find, "show_find", tr("&Find…"), [this, hex, large] {
        if (findInTerminal(0)) return;
        if (DocumentTab* tab = currentDocument(); tab && tab->pdfView()) return tab->pdfView()->focusFind();  // PDF-01
        if (LargeTextView* l = large()) l->showFindBar();
        else if (HexEditor* h = hex()) h->openFind();
        else findBar()->showFind();
    });
    command(find, "find_next", tr("Find &Next"), [this, hex, large] {
        if (findInTerminal(1)) return;
        if (DocumentTab* tab = currentDocument(); tab && tab->pdfView()) return tab->pdfView()->findNext(false);
        if (LargeTextView* l = large()) {
            l->findAgain(true);
        } else if (HexEditor* h = hex()) {
            if (!h->findNext(true)) h->openFind();
        } else if (findBar()->findField()->text().isEmpty()) {
            findBar()->showFind();
        } else {
            findBar()->findNext();
        }
    });
    command(find, "find_prev", tr("Find &Previous"), [this, hex, large] {
        if (findInTerminal(2)) return;
        if (DocumentTab* tab = currentDocument(); tab && tab->pdfView()) return tab->pdfView()->findNext(true);
        if (LargeTextView* l = large()) {
            l->findAgain(false);
        } else if (HexEditor* h = hex()) {
            if (!h->findNext(false)) h->openFind();
        } else if (findBar()->findField()->text().isEmpty()) {
            findBar()->showFind();
        } else {
            findBar()->findPrevious();
        }
    });
    command(find, "show_replace", tr("&Replace…"), [this, hex] {
        if (HexEditor* h = hex()) h->openReplace();  // HX-19
        else findBar()->showReplace();
    });
    find->addSeparator();
    // B-05: a selection within one line becomes what to find.
    command(find, "show_find_in_files", tr("Find in F&iles…"), [this] {
        QString text;
        if (DocumentTab* tab = currentDocument(); tab && tab->textTarget()) {
            TextTarget* target = tab->textTarget();
            const plumacode::TextRange sel = target->selection();
            const QByteArrayView bytes = target->text().sliced(sel.start, sel.end - sel.start);
            if (!bytes.isEmpty() && !bytes.contains('\n')) text = QString::fromUtf8(bytes);
        }
        showSidePage(findInFilesPanel());
        findInFiles_->open(text);
    });
    // DG-04: from change to change (the marks in the margin).
    command(find, "next_change", tr("Next &Change"), [this] { goToChange(true); });
    command(find, "show_change", tr("&Show Change"), [this] { showChange(); });
    command(find, "compare_with_base", tr("Compare &with the Original"), [this] { compareWithBase(); });
    command(find, "prev_change", tr("Previous C&hange"), [this] { goToChange(false); });
    command(find, "next_result", tr("Next Resul&t"), [this] {
        if (findInFiles_) findInFiles_->showResult(1);
    });
    command(find, "prev_result", tr("Previous Res&ult"), [this] {
        if (findInFiles_) findInFiles_->showResult(-1);
    });
    find->addSeparator();
    command(find, "goto_anything", tr("Goto &Anything…"), [this] { showGotoAnything(); });
    command(find, "goto_line", tr("&Go to Line…"), [this, hex, large] {
        if (LargeTextView* l = large()) l->showGoToBar();
        else if (HexEditor* h = hex()) h->openGoTo();  // HX-08: an offset
        else goToLineBar()->open();
    });

    QMenu* view = menuBar()->addMenu(tr("&View"));
    viewMenu_ = view;
    command(view, "show_command_palette", tr("Command &Palette…"), [this] { showCommandPalette(); });
    view->addSeparator();
    // F-08.
    command(view, "toggle_side_bar", tr("Toggle Side &Bar"), [this] { setSideBarVisible(!isSideBarVisible()); });
    // K-01, K-03, K-11: the menus, the zones and the open documents from the keyboard.
    command(view, "show_menu_bar", tr("Go to the &Menu Bar"), [this] { openMenuBar(); });
    // G-10: the Markdown preview beside the document, following it.
    command(view, "markdown_preview_side", tr("Open Preview to the &Side"), [this] { openPreviewToSide(); });
    // G-12: another file beside this one, scrolling together.
    command(view, "compare_with", tr("&Compare With…"), [this] {
        if (const QStringList paths = askOpenPaths(); !paths.isEmpty()) compareWith(paths.first());
    });
    // T-18: every theme there is, shown as one goes through them.
    command(view, "select_theme", tr("Select Theme…"), [this] { showThemeSelector(); });
    // T-01: the theme editor, at the right of the window.
    command(view, "edit_theme", tr("T&heme Editor…"), [this] { editTheme(); });
    // T-17: a theme of PlumaCode, VS Code (.json, or the extension, .vsix) or TextMate.
    command(view, "import_theme", tr("Import Theme…"), [this] {
        const QString path = askThemeFile(false, {});
        if (!path.isEmpty()) importTheme(path);
    });
    command(view, "next_zone", tr("Next &Zone"), [this] { focusZone(1); });
    command(view, "prev_zone", tr("Pre&vious Zone"), [this] { focusZone(-1); });
    command(view, "show_open_documents", tr("Open &Documents…"), [this] { showOpenDocuments(); });
    // RM-02: what PlumaCode uses, CPU, memory, disk, and the git and ssh it runs.
    command(view, "show_resource_monitor", tr("Resource Monitor"), [this] { showResourceMonitor(); });
    // HX-09: the document in the hex editor, or back as text.
    hexAction_ = command(view, "toggle_hex", tr("Hexadecimal"), [this] {
        DocumentTab* tab = currentDocument();
        if (!tab) return;
        QString error;
        if (!tab->toggleHexMode(&error)) showError(tr("Hexadecimal"), error);
        currentChanged();
    });
    hexAction_->setCheckable(true);
    // JS-05: the file in the large file view, or back in the code editor.
    // LV-01: also the status bar's switch.
    largeViewAction_ = command(view, "toggle_large_view", tr("Large File View"), [this] {
        if (DocumentTab* tab = currentDocument()) switchView(!tab->isLargeView());
    });
    largeViewAction_->setCheckable(true);
    // HX-05: writing over the bytes or inserting them (Insert, where there is that key); in the
    // code editor, over the text.
    command(view, "toggle_overwrite", tr("Overwrite"), [this, hex] {
        if (HexEditor* h = hex()) h->view()->setOverwriteMode(!h->view()->overwriteMode());
        else if (DocumentTab* tab = currentDocument(); tab && !tab->isMarkdownView()) tab->editor()->send(SCI_EDITTOGGLEOVERTYPE);
    });
    // RD-01: as Atom's and VS Code's Ctrl+Tab: hold Ctrl, Tab to go on, let go to choose.
    command(view, "show_recent_documents", tr("Recent Documents…"), [this] { showRecentDocuments(1); });
    command(view, "show_recent_documents_back", tr("Recent Documents, Least Recent First…"), [this] { showRecentDocuments(-1); });
    command(view, "focus_side_bar", tr("Focus Side Bar"), [this] {
        if (!sideBar_ || folder_.isEmpty()) return;
        showSidePage(sideBar_);
        QTreeView* tree = sideBar_->tree();
        if (!tree->currentIndex().isValid()) tree->setCurrentIndex(tree->model()->index(0, 0, tree->rootIndex()));
        tree->setFocus();
    });
    // WS-17: Cmd/Ctrl+Shift+E, as VS Code: the side bar shown with the current file selected in
    // it, and the keys in the tree (arrows, Return), even when there is no file to show.
    command(view, "reveal_in_side_bar", tr("Reveal in Side Bar"), [this] {
        if (!sideBar_ || folder_.isEmpty()) return;
        showSidePage(sideBar_);
        DocumentTab* tab = currentDocument();
        if (tab && !tab->isUntitled()) sideBar_->reveal(tab->path());
        QTreeView* tree = sideBar_->tree();
        if (!tree->currentIndex().isValid()) tree->setCurrentIndex(tree->model()->index(0, 0, tree->rootIndex()));
        tree->setFocus();
    });
    view->addSeparator();
    viewTabsSeparator_ = view->addSeparator();  // the status bar's menus go before it
    // MD-06, MD-11.
    command(view, "toggle_markdown_preview", tr("Toggle Mar&kdown Preview"), [this] { toggleMarkdownMode(); });
    // IM-01: Cmd/Ctrl+E does it too, on an image.
    command(view, "toggle_image_preview", tr("Toggle Image Preview"), [this] { toggleImagePreview(); });
    // MD-18: also the round button at the top right of the preview.
    command(view, "toggle_markdown_appearance", tr("Light or Dark Preview"), [this] { toggleMarkdownAppearance(); });
    command(view, "toggle_outline", tr("&Outline"), [this] {
        QDockWidget* panel = outlinePanel();
        panel->setVisible(panel->isHidden());
        if (!panel->isHidden()) refreshOutline();
    });
    // MD-07: the remote images of the current Markdown document, or of every document.
    command(view, "load_remote_images", tr("Load &Remote Images"), [this] {
        if (DocumentTab* tab = currentDocument(); tab && tab->markdownView()) tab->markdownView()->loadRemoteImages();
    });
    command(view, "always_load_remote_images", tr("Always Load Remote Images"), [this] { alwaysLoadRemoteImages(); });
    // E-08: long lines wrap at the edge of the window.
    wordWrapAction_ = command(view, "toggle_word_wrap", tr("&Word Wrap"), [this] { setWordWrap(!wordWrap()); });
    wordWrapAction_->setCheckable(true);  // checked once the settings are read
    // E-30: spaces as dots and tabs as lines.
    whitespaceAction_ = command(view, "toggle_whitespace", tr("Show Whitespace"), [this] { setShowWhitespace(!showWhitespace()); });
    whitespaceAction_->setCheckable(true);
    view->addSeparator();
    // U-04: zoom, for every document, until the window closes (the size itself is a setting).
    command(view, "zoom_in", tr("Zoom I&n"), [this] { zoomBy(1); });
    command(view, "zoom_out", tr("Zoom O&ut"), [this] { zoomBy(-1); });
    command(view, "reset_zoom", tr("&Actual Size"), [this] { zoomBy(0); });
    view->addSeparator();
    // Always a way out of full screen, also when the title bar's buttons do not show.
    command(view, "toggle_full_screen", tr("Toggle &Full Screen"), [this] { setFullScreen(!isFullScreen()); });
    view->addSeparator();
    // U-05.
    // G-01 to G-08: groups of tabs in columns and rows.
    QMenu* layout = view->addMenu(tr("La&yout"));
    command(layout, "layout_single", tr("&Single"), [this] { applyLayout(GroupGrid::columns(1)); });
    command(layout, "layout_columns", tr("Two &Columns"), [this] { applyLayout(GroupGrid::columns(2)); });
    command(layout, "layout_three_columns", tr("&Three Columns"), [this] { applyLayout(GroupGrid::columns(3)); });
    command(layout, "layout_rows", tr("Two &Rows"), [this] { applyLayout(GroupGrid::rows(2)); });
    command(layout, "layout_grid", tr("&Grid of Four"), [this] { applyLayout(GroupGrid::grid2x2()); });
    command(layout, "layout_column_and_rows", tr("&One Column and Two Rows"), [this] { applyLayout(GroupGrid::columnAndTwoRows()); });
    layout->addSeparator();
    command(layout, "split_right", tr("Split R&ight"), [this] { splitGroup(Side::Right); });
    command(layout, "split_down", tr("Split &Down"), [this] { splitGroup(Side::Down); });
    command(layout, "split_left", tr("Split &Left"), [this] { splitGroup(Side::Left); });
    command(layout, "split_up", tr("Split &Up"), [this] { splitGroup(Side::Up); });
    layout->addSeparator();
    QMenu* focusMenu = layout->addMenu(tr("&Focus Group"));
    QMenu* moveMenu = layout->addMenu(tr("&Move File to Group"));
    for (int n = 1; n <= 9; ++n) {
        command(focusMenu, QStringLiteral("focus_group_%1").arg(n).toLatin1().constData(), tr("Group &%1").arg(n),
                [this, n] { focusGroup(n - 1); });
        command(moveMenu, QStringLiteral("move_to_group_%1").arg(n).toLatin1().constData(), tr("Group &%1").arg(n),
                [this, n] { moveToGroup(currentDocument(), n - 1); });
    }
    focusMenu->addSeparator();
    moveMenu->addSeparator();
    const struct {
        Side side;
        const char* focusId;
        QString focusText;
        const char* moveId;
        QString moveText;
    } sides[] = {
        {Side::Left, "focus_left_group", tr("Group on the &Left"), "move_to_left_group", tr("Group on the &Left")},
        {Side::Right, "focus_right_group", tr("Group on the &Right"), "move_to_right_group", tr("Group on the &Right")},
        {Side::Up, "focus_above_group", tr("Group &Above"), "move_to_above_group", tr("Group &Above")},
        {Side::Down, "focus_below_group", tr("Group &Below"), "move_to_below_group", tr("Group &Below")},
    };
    for (const auto& s : sides) {
        const Side side = s.side;
        command(focusMenu, s.focusId, s.focusText, [this, side] { focusSide(side); });
        command(moveMenu, s.moveId, s.moveText, [this, side] { moveToSide(currentDocument(), side); });
    }
    layout->addSeparator();
    command(layout, "grow_group", tr("&Enlarge Group"), [this] { grid_->resize(tabs_, 60); });
    command(layout, "shrink_group", tr("Shrin&k Group"), [this] { grid_->resize(tabs_, -60); });
    command(layout, "equalize_groups", tr("E&qual Sizes"), [this] { grid_->equalize(); });
    command(layout, "toggle_maximize_group", tr("Ma&ximize Group"), [this] { toggleMaximizedGroup(); });
    command(layout, "close_group", tr("Close Group"), [this] { closeGroup(tabs_); });
    command(view, "next_tab", tr("Ne&xt Tab"), [this] {
        if (tabs_->count() > 1) tabs_->setCurrentIndex((tabs_->currentIndex() + 1) % tabs_->count());
    });
    command(view, "prev_tab", tr("Previous &Tab"), [this] {
        if (tabs_->count() > 1) tabs_->setCurrentIndex((tabs_->currentIndex() + tabs_->count() - 1) % tabs_->count());
    });

    // MAC-06: on macOS, the system lists the windows here and adds its tab commands (Show Tab
    // Bar, Merge All Windows…).
    // GT-01, GT-05: the repository window (as Tower) and switching branches from here.
    QMenu* gitMenu = menuBar()->addMenu(tr("&Git"));
    command(gitMenu, "open_repository", tr("Open &Repository"), [this] { openRepository(); });
    command(gitMenu, "switch_branch", tr("Switch &Branch…"), [this] { switchBranch(); });
    command(gitMenu, "show_repositories", tr("Repositories of the &Folder"), [this] { showRepositories(); });
    gitMenu->addSeparator();
    command(gitMenu, "git_file_history", tr("File &History"), [this] { gitFileHistory(); });
    command(gitMenu, "git_blame", tr("Bl&ame"), [this] { gitBlame(); });
    command(gitMenu, "git_line_history", tr("Who Changed This &Line"), [this] { gitLineHistory(); });
    command(gitMenu, "git_pull_request_comments", tr("Pull Request &Comments"), [this] { showPullComments(); });
    gitMenu->addSeparator();
    QMenu* recentRepos = gitMenu->addMenu(tr("Recent Re&positories"));
    recentRepos->setObjectName(QStringLiteral("recentRepositories"));
    connect(recentRepos, &QMenu::aboutToShow, this, [this, recentRepos] { fillRecentRepositories(recentRepos); });

#ifdef PLUMACODE_TERMINAL
    // TM-01, TM-02: the integrated terminal, in a panel at any side or among the documents.
    QMenu* terminalMenu = menuBar()->addMenu(tr("&Terminal"));
    command(terminalMenu, "new_terminal", tr("&New Terminal"), [this] { terminals()->newTerminal(); });
    command(terminalMenu, "toggle_terminal", tr("&Toggle Terminal"), [this] { terminals()->toggle(); });
    terminalMenu->addSeparator();
    command(terminalMenu, "terminal_panel_bottom", tr("Move to &Bottom Panel"), [this] { terminals()->moveTo(Qt::BottomDockWidgetArea); });
    command(terminalMenu, "terminal_panel_left", tr("Move to &Left Panel"), [this] { terminals()->moveTo(Qt::LeftDockWidgetArea); });
    command(terminalMenu, "terminal_panel_right", tr("Move to &Right Panel"), [this] { terminals()->moveTo(Qt::RightDockWidgetArea); });
    command(terminalMenu, "terminal_panel_top", tr("Move to T&op Panel"), [this] { terminals()->moveTo(Qt::TopDockWidgetArea); });
    terminalMenu->addSeparator();
    command(terminalMenu, "terminal_to_tab", tr("Move to &Editor Tabs"), [this] { terminals()->moveToTab(); });
    command(terminalMenu, "terminal_to_panel", tr("Move Back to &Panel"), [this] {
        plumacode::TerminalView* view = plumacode::Terminals::terminalOf(tabs_ ? tabs_->currentWidget() : nullptr);
        if (!view) view = terminals()->current();
        if (view) terminals()->moveToPanel(view);
    });
    // TK-01: the folder's tasks.
    terminalMenu->addSeparator();
    QMenu* tasksMenu = terminalMenu->addMenu(tr("Run Tas&k"));
    tasksMenu->setObjectName(QStringLiteral("tasksMenu"));
    connect(tasksMenu, &QMenu::aboutToShow, this, [this, tasksMenu] { fillTasksMenu(tasksMenu); });
    // TK-02: the task run last, again.
    command(terminalMenu, "run_last_task", tr("Run Last T&ask"), [this] { runLastTask(); });
    command(terminalMenu, "configure_tasks", tr("&Configure Tasks…"), [this] { configureTasks(); });
    updateLastTaskAction();
#endif
    QMenu* windowMenu = menuBar()->addMenu(tr("&Window"));
    windowMenu_ = windowMenu;
    command(windowMenu, "minimize", tr("&Minimize"), [this] { showMinimized(); });
    // WS-09: from window to window with the keyboard, or from a list of them.
    command(windowMenu, "next_window", tr("&Next Window"), [this] { switchWindow(1); });
    command(windowMenu, "prev_window", tr("&Previous Window"), [this] { switchWindow(-1); });
    command(windowMenu, "switch_window", tr("&Switch Window…"), [this] { showWindowList(); });
    // WS-11: the current file to another window, or to a new one.
    command(windowMenu, "move_to_window", tr("Move File to &Window…"), [this] { showMoveToWindow(); });
    command(windowMenu, "zoom_window", tr("&Zoom"), [this] { isMaximized() ? showNormal() : showMaximized(); });
#ifdef Q_OS_MACOS
    windowMenu->addSeparator();
    command(windowMenu, "bring_all_to_front", tr("Bring All to Front"), [this] {
        const QList<MainWindow*> all = manager_ ? manager_->windows() : QList<MainWindow*>{this};
        for (MainWindow* w : all)
            if (w != this && !w->isMinimized()) w->raise();
        raise();
        activateWindow();
    });
#endif

    // K-10: the keys (for now, the command palette: every command with its keys). Last, as
    // macOS puts it.
    QMenu* help = menuBar()->addMenu(tr("&Help"));
    command(help, "show_keys", tr("&Keys and Commands…"), [this] { showKeysHelp(); });
    // T-10: every colour of the theme at once, to see it while editing it.
    command(help, "theme_sample", tr("Theme &Sample"), [this] { openThemeSample(); });
    // AB-01: the version, in Help on every system (NoRole: macOS would move it out by its
    // text); on macOS also where its apps have it, the application menu.
    help->addSeparator();
    command(help, "about", tr("&About PlumaCode"), [this] { showAbout(); })->setMenuRole(QAction::NoRole);
#ifdef Q_OS_MACOS
    help->addAction(tr("About PlumaCode"), this, [this] { showAbout(); })->setMenuRole(QAction::AboutRole);
#endif
}

void MainWindow::showResourceMonitor() {
    auto* monitor = plumacode::ResourceMonitor::instance();
    monitor->setStatusBarShown(settings_->settings().resourceUsageInStatusBar);
    // The box writes the setting, which every window reads again.
    const QPointer<MainWindow> self(this);
    monitor->setStatusBarToggler([self](bool on) {
        if (!self) return;
        QString error;
        if (!self->settings_->setValue({QStringLiteral("resourceUsageInStatusBar")}, on, &error))
            self->showError(tr("Resource Monitor"), error);
    });
    plumacode::ResourceMonitor::showMonitor();
}

QString MainWindow::aboutText() {
    const QString version = QCoreApplication::applicationVersion().isEmpty() ? QStringLiteral(PLUMACODE_VERSION)
                                                                             : QCoreApplication::applicationVersion();
    return QStringLiteral("PlumaCode %1 (Qt %2, %3, %4)")
        .arg(version, QString::fromLatin1(qVersion()), QSysInfo::prettyProductName(), QSysInfo::currentCpuArchitecture());
}

void MainWindow::showAbout() {
    // A window of its own, as macOS apps have it, not modal: one at a time.
    if (aboutDialog_) {
        aboutDialog_->raise();
        aboutDialog_->activateWindow();
        return;
    }
    auto* dialog = new QDialog(this);
    aboutDialog_ = dialog;
    dialog->setObjectName(QStringLiteral("aboutDialog"));
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("About PlumaCode"));
    auto* layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(40, 32, 40, 24);
    layout->setSpacing(0);

    // The logo, drawn from its SVG at the screen's resolution.
    const int side = 128;
    const qreal ratio = devicePixelRatioF();
    QPixmap logo(QSize(side, side) * ratio);
    logo.fill(Qt::transparent);
    {
        QPainter painter(&logo);
        painter.setRenderHint(QPainter::Antialiasing);
        QSvgRenderer(QStringLiteral(":/logo/plumacode.svg")).render(&painter);
    }
    logo.setDevicePixelRatio(ratio);
    auto* icon = new QLabel(dialog);
    icon->setPixmap(logo);
    icon->setAlignment(Qt::AlignCenter);
    icon->setAccessibleName(QStringLiteral("PlumaCode"));
    layout->addWidget(icon);
    layout->addSpacing(16);

    // Sizes in each label's own style sheet: the theme's (U-03) sets the window's font and
    // would win over setFont().
    const qreal base = dialog->font().pointSizeF() > 0 ? dialog->font().pointSizeF() : 13;
    auto* name = new QLabel(QStringLiteral("PlumaCode"), dialog);
    name->setStyleSheet(QStringLiteral("font-size: %1pt; font-weight: 600;").arg(base * 1.9));
    name->setAlignment(Qt::AlignCenter);
    layout->addWidget(name);
    layout->addSpacing(4);

    const QString version = QCoreApplication::applicationVersion().isEmpty() ? QStringLiteral(PLUMACODE_VERSION)
                                                                             : QCoreApplication::applicationVersion();
    auto* versionLabel = new QLabel(tr("Version %1").arg(version), dialog);
    versionLabel->setObjectName(QStringLiteral("aboutVersion"));
    versionLabel->setStyleSheet(QStringLiteral("font-size: %1pt;").arg(base * 1.15));
    versionLabel->setAlignment(Qt::AlignCenter);
    versionLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(versionLabel);
    layout->addSpacing(18);

    // The details, quieter (by opacity: the theme sets the colours).
    auto addQuiet = [&](const QString& text) {
        auto* label = new QLabel(text, dialog);
        label->setStyleSheet(QStringLiteral("font-size: %1pt;").arg(base * 0.9));
        auto* faint = new QGraphicsOpacityEffect(label);
        faint->setOpacity(0.6);
        label->setGraphicsEffect(faint);
        label->setAlignment(Qt::AlignCenter);
        label->setTextInteractionFlags(Qt::TextSelectableByMouse);
        layout->addWidget(label);
        return label;
    };
    addQuiet(tr("Qt %1 · %2 · %3").arg(QString::fromLatin1(qVersion()), QSysInfo::prettyProductName(), QSysInfo::currentCpuArchitecture()));
    layout->addSpacing(4);
    addQuiet(QStringLiteral("© 2026 SECURE CODE METADYNAMICS SL · MIT"));
    layout->addSpacing(24);

    // For a bug report: the version and where it runs, as one line of text.
    auto* buttons = new QHBoxLayout;
    buttons->addStretch();
    auto* copy = new QPushButton(tr("Copy"), dialog);
    copy->setObjectName(QStringLiteral("aboutCopy"));
    copy->setAutoDefault(false);
    connect(copy, &QPushButton::clicked, dialog, [copy] {
        QGuiApplication::clipboard()->setText(aboutText());
        copy->setText(tr("Copied"));
        QTimer::singleShot(1500, copy, [copy] { copy->setText(tr("Copy")); });
    });
    auto* close = new QPushButton(tr("OK"), dialog);
    close->setDefault(true);
    connect(close, &QPushButton::clicked, dialog, &QDialog::accept);
    for (QPushButton* button : {copy, close}) button->setMinimumWidth(96);
    buttons->setSpacing(10);
    buttons->addWidget(copy);
    buttons->addWidget(close);
    buttons->addStretch();
    layout->addLayout(buttons);

    dialog->setMinimumWidth(380);
    dialog->layout()->setSizeConstraint(QLayout::SetFixedSize);
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
}

QMenuBar* MainWindow::windowMenuBar() {
#ifdef Q_OS_MACOS
    if (!windowMenuBar_) {
        windowMenuBar_ = new QMenuBar(this);
        windowMenuBar_->setNativeMenuBar(false);
        windowMenuBar_->setAccessibleName(tr("Menu bar"));
        for (QAction* top : menuBar()->actions())
            if (QMenu* menu = top->menu()) windowMenuBar_->addMenu(mirrorMenu(menu, windowMenuBar_));
    }
    return windowMenuBar_;
#else
    return menuBar();
#endif
}

QMenu* MainWindow::mirrorMenu(QMenu* source, QWidget* parent) {
    // The same actions as `source`, gathered each time it opens: menus that change (Open Recent,
    // the Window menu) are shown as they are now.
    auto* mirror = new QMenu(source->title(), parent);
    mirror->installEventFilter(this);  // K-01: letters choose without Alt (menuMnemonic())
    connect(mirror, &QMenu::aboutToShow, this, [this, mirror, source = QPointer<QMenu>(source)] {
        if (!source) return;
        mirror->clear();
        emit source->aboutToShow();
        for (QAction* action : source->actions()) {
            // AB-02: Help has its own About for the window; the other one is the application
            // menu's (macOS moves it there).
            if (action->menuRole() == QAction::AboutRole) continue;
            if (QMenu* sub = action->menu()) mirror->addMenu(mirrorMenu(sub, mirror));
            else mirror->addAction(action);
        }
    });
    return mirror;
}

MainWindow::Zone MainWindow::zoneOf(const QWidget* w) const {
    if (!w) return Zone::Editors;
    if (sidePanel_ && sidePanel_->isAncestorOf(w)) return Zone::SideBar;
    if (statusBar_->isAncestorOf(w) || w == statusBar_) return Zone::StatusBar;
    for (QWidget* panel : {static_cast<QWidget*>(findBar_), static_cast<QWidget*>(goToLineBar_)})
        if (panel && (panel == w || panel->isAncestorOf(w))) return Zone::Panel;
    return Zone::Editors;
}

QList<MainWindow::Zone> MainWindow::zones() const {
    QList<Zone> list;
    if (isSideBarVisible()) list << Zone::SideBar;
    list << Zone::Editors;
    if ((findBar_ && findBar_->isVisible()) || (goToLineBar_ && goToLineBar_->isVisible()))
        list << Zone::Panel;
    if (statusBar_->isVisible()) list << Zone::StatusBar;
    return list;
}

void MainWindow::focusZone(int step) {
    // K-03: F6 goes zone by zone (side bar, the groups one by one, the panel, the status bar),
    // Shift+F6 back.
    const Zone current = zoneOf(QApplication::focusWidget());
    const QList<QTabWidget*> groups = grid_->groups();
    if (current == Zone::Editors) {
        const int next = activeGroup() + step;
        if (next >= 0 && next < groups.size()) {
            focusGroup(next);
            announceZone();
            return;
        }
    }
    const QList<Zone> list = zones();
    const qsizetype at = std::max<qsizetype>(0, list.indexOf(current));
    const Zone target = list[(at + step + list.size()) % list.size()];
    switch (target) {
    case Zone::SideBar: {
        if (findInFiles_ && sideStack_->currentWidget() == findInFiles_) {
            findInFiles_->findField()->setFocus();
            break;
        }
        if (repositoriesPanel_ && sideStack_->currentWidget() == repositoriesPanel_) {
            QTreeWidget* list = repositoriesPanel_->list();
            if (!list->currentItem() && list->topLevelItemCount() > 0) list->setCurrentItem(list->topLevelItem(0));
            list->setFocus();
            break;
        }
        QTreeView* tree = sideBar_->tree();
        if (!tree->currentIndex().isValid()) tree->setCurrentIndex(tree->model()->index(0, 0, tree->rootIndex()));
        tree->setFocus();
        break;
    }
    case Zone::Editors:
        focusGroup(step > 0 ? 0 : int(groups.size()) - 1);
        break;
    case Zone::Panel:
        if (findBar_ && findBar_->isVisible()) findBar_->setFocus();
        else if (goToLineBar_) goToLineBar_->setFocus();
        break;
    case Zone::StatusBar:
        for (QToolButton* button : statusBar_->findChildren<QToolButton*>()) {
            if (!button->isVisible()) continue;
            button->installEventFilter(this);  // K-04, K-05: arrows and Esc
            button->setFocus();
            break;
        }
        break;
    }
    announceZone();
}

void MainWindow::announceZone() {
    // K-14: the zone's name, for screen readers.
    QString name;
    switch (zoneOf(QApplication::focusWidget())) {
    case Zone::SideBar: name = tr("Side bar"); break;
    case Zone::Panel: name = tr("Panel"); break;
    case Zone::StatusBar: name = tr("Status bar"); break;
    case Zone::Editors: {
        const DocumentTab* tab = currentDocument();
        name = tr("Group %1 of %2").arg(activeGroup() + 1).arg(groupCount());
        if (tab) name += QStringLiteral(": ") + tab->fileName();
        break;
    }
    }
    QAccessibleAnnouncementEvent event(this, name);
    QAccessible::updateAccessibility(&event);
}

void MainWindow::zoneChanged() {
    // K-03: the zone with the focus is framed apart (the style sheet's zoneFocus).
    const Zone zone = zoneOf(QApplication::focusWidget());
    for (QWidget* w : {static_cast<QWidget*>(sideBar_), static_cast<QWidget*>(statusBar_), static_cast<QWidget*>(findInFiles_),
                       static_cast<QWidget*>(repositoriesPanel_)}) {
        if (!w) continue;
        const bool focused = zoneOf(QApplication::focusWidget()) != Zone::Editors && w->isAncestorOf(QApplication::focusWidget());
        if (w->property("zoneFocus").toBool() == focused) continue;
        w->setProperty("zoneFocus", focused);
        w->style()->unpolish(w);
        w->style()->polish(w);
        w->update();
    }
    if (zone != zone_) {
        zone_ = zone;
        markActiveGroup();
        updateFunctionKeys();
    }
}

void MainWindow::applyFunctionKeyBar() {
    const plumacode::Settings& s = settings_->settings();
    const bool shown = s.functionKeyBar.value_or(s.theme == plumacode::Settings::ThemeChoice::Dos);
    functionKeys_->setVisible(shown);
    updateFunctionKeys();
}

void MainWindow::applyMenuBarExtras() {
    if (!menuBarExtras_) return;
    const plumacode::Settings& s = settings_->settings();
    menuBarExtras_->setItems(s.menuBarItems, s.clockFormat);
    // The corner widget is laid out with the bar: tell it the size changed.
    windowMenuBar()->adjustSize();
    windowMenuBar()->updateGeometry();
}

void MainWindow::updateFunctionKeys() {
    if (!functionKeys_ || functionKeys_->isHidden()) return;
    // A command's function key if it has one (Save has Cmd/Ctrl+S and F2: F2), else its first.
    auto key = [this](const char* id, const QString& label) -> std::optional<FunctionKeyBar::Key> {
        QAction* action = commands_.action(QString::fromLatin1(id));
        if (!action || action->shortcuts().isEmpty()) return std::nullopt;
        QKeySequence chosen = action->shortcuts().first();
        for (const QKeySequence& k : action->shortcuts())
            if (k.count() == 1 && k[0].keyboardModifiers() == Qt::NoModifier && k[0].key() >= Qt::Key_F1 && k[0].key() <= Qt::Key_F35) {
                chosen = k;
                break;
            }
        return FunctionKeyBar::Key{chosen.toString(QKeySequence::NativeText), label, action};
    };
    QList<FunctionKeyBar::Key> keys;
    auto add = [&](const char* id, const QString& label) {
        if (auto k = key(id, label)) keys.append(*k);
    };
    auto tell = [&](const QString& k, const QString& label) { keys.append({k, label, nullptr}); };
    add("show_keys", tr("Help"));
    switch (zone_) {
    case Zone::Editors:
        add("save", tr("Save"));
        add("find_next", tr("Next"));
        add("show_open_documents", tr("Documents"));
        add("next_zone", tr("Zone"));
        add("show_find", tr("Find"));
        add("split_right", tr("Split"));
        add("open_file", tr("Open"));
        break;
    case Zone::SideBar:
        tell(tr("Enter"), tr("Open"));
        add("show_open_documents", tr("Documents"));
        add("next_zone", tr("Zone"));
        add("show_find_in_files", tr("Find"));
        tell(tr("Esc"), tr("Editor"));
        break;
    case Zone::Panel:
        tell(tr("Enter"), tr("Go"));
        add("next_result", tr("Next"));
        add("next_zone", tr("Zone"));
        tell(tr("Esc"), tr("Close"));
        break;
    case Zone::StatusBar:
        tell(QStringLiteral("← →"), tr("Move"));
        tell(tr("Enter"), tr("Choose"));
        add("next_zone", tr("Zone"));
        tell(tr("Esc"), tr("Editor"));
        break;
    }
    add("show_menu_bar", tr("Menu"));
    functionKeys_->setKeys(keys);
}

std::optional<plumacode::Theme>& MainWindow::themePreview() {
    static std::optional<plumacode::Theme> preview;
    return preview;
}

void MainWindow::setThemePreview(const std::optional<plumacode::Theme>& theme) {
    // T-03: every window shows the theme being edited, at once.
    themePreview() = theme;
    for (QWidget* w : QApplication::topLevelWidgets())
        if (auto* window = qobject_cast<MainWindow*>(w)) window->applySettings();
}

void MainWindow::showThemeSelector() {
    using Choice = plumacode::Settings::ThemeChoice;
    if (!themesPanel_) {
        themesPanel_ = new QuickPanel(this);
        // The theme of an item, from its value of the setting as the settings would read it.
        auto themeOf = [this](int id) -> std::optional<plumacode::Theme> {
            if (id < 0 || id >= themeValues_.size()) return std::nullopt;
            const QByteArray json = QJsonDocument(QJsonObject{{QStringLiteral("theme"), themeValues_[id]}}).toJson();
            QStringList problems;
            std::optional<plumacode::Settings> s = plumacode::Settings::fromJsonc(json, settings_->settings(), &problems);
            if (!s) return std::nullopt;
            return s->resolveTheme(systemIsDark(), settings_->folder());
        };
        connect(themesPanel_, &QuickPanel::highlighted, this, [this, themeOf](int id) {
            if (!themeSelectorPreviewing_) return;
            if (std::optional<plumacode::Theme> theme = themeOf(id)) setThemePreview(*theme);
        });
        // Esc or a click elsewhere: back to the theme in use. After an Enter, accepted() comes
        // next and the preview goes once the setting is written, without showing the old one.
        connect(themesPanel_, &QuickPanel::closed, this, [this] {
            QTimer::singleShot(0, this, [this] {
                if (themeSelectorPreviewing_) {
                    themeSelectorPreviewing_ = false;
                    setThemePreview(std::nullopt);
                }
            });
        });
        connect(themesPanel_, &QuickPanel::accepted, this, [this](int id) {
            if (id < 0 || id >= themeValues_.size()) return;
            QString error;
            if (!settings_->setValue({QStringLiteral("theme")}, themeValues_[id], &error)) {
                showError(tr("Select Theme"), error);
                return;
            }
            settings_->reload();
            themeSelectorPreviewing_ = false;
            setThemePreview(std::nullopt);
        });
    }
    const plumacode::Settings& s = settings_->settings();
    const QDir folder(settings_->folder());
    QList<QuickPanel::Item> items;
    themeValues_.clear();
    int current = -1;
    auto add = [&](const QString& name, const QString& detail, const QString& value, bool inUse) {
        if (inUse) current = int(items.size());
        items.append({name, inUse ? tr("in use") : detail, int(themeValues_.size()), 0, 0});
        themeValues_.append(value);
    };
    add(tr("System"), tr("light or dark, as the system"), QStringLiteral("system"), s.theme == Choice::System);
    add(tr("Light"), tr("built in"), QStringLiteral("light"), s.theme == Choice::Light);
    add(tr("Dark"), tr("built in"), QStringLiteral("dark"), s.theme == Choice::Dark);
    add(tr("DOS"), tr("built in"), QStringLiteral("dos"), s.theme == Choice::Dos);
    // T-20: the popular ones that come with PlumaCode.
    for (const plumacode::Theme::Bundled& b : plumacode::Theme::bundledThemes())
        add(b.name, b.dark ? tr("dark, built in") : tr("light, built in"), b.id, s.theme == Choice::Bundled && s.themeFile == b.id);
    // Those imported or saved (the settings' themes folder), and the one in use if elsewhere.
    QStringList files;
    for (const QFileInfo& info : QDir(folder.filePath(QStringLiteral("themes")))
                                     .entryInfoList({QStringLiteral("*.jsonc"), QStringLiteral("*.json")}, QDir::Files, QDir::Name))
        files << info.absoluteFilePath();
    const QString inUseFile = s.theme == Choice::File ? QFileInfo(folder.absoluteFilePath(QDir::fromNativeSeparators(s.themeFile))).absoluteFilePath() : QString();
    if (!inUseFile.isEmpty() && !files.contains(inUseFile)) files << inUseFile;
    for (const QString& path : files) {
        const std::optional<plumacode::Theme> theme = plumacode::Theme::load(path, nullptr, systemIsDark());
        if (!theme) continue;
        add(theme->name.isEmpty() ? QFileInfo(path).completeBaseName() : theme->name, plumacode::paths::fileName(path),
            folder.relativeFilePath(path), path == inUseFile);
    }
    themeSelectorPreviewing_ = false;
    themesPanel_->open(items, tr("Theme"));
    if (current >= 0) themesPanel_->setCurrentRow(current);
    themeSelectorPreviewing_ = true;  // from here on, what is highlighted is shown
}

// SYS-01: a panel at the right, as the theme editor.
SystemIntegrationPanel* MainWindow::showSystemIntegration() {
    if (!systemPanel_) {
        systemDock_ = new QDockWidget(tr("System Integration"), this);
        systemDock_->setObjectName(QStringLiteral("systemIntegration"));
        systemDock_->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
        // In a scroll area: on a short window the list keeps its height and the panel scrolls.
        auto* scroll = new QScrollArea(systemDock_);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        systemPanel_ = new SystemIntegrationPanel(scroll);
        scroll->setWidget(systemPanel_);
        systemDock_->setWidget(scroll);
        addDockWidget(Qt::RightDockWidgetArea, systemDock_);
        // Wide enough to read it and see the list: a narrow dock wrapped every word in its line.
        const int column = fontMetrics().horizontalAdvance(QLatin1Char('x'));
        systemDock_->setMinimumWidth(column * 40);
        systemDock_->show();
        QTimer::singleShot(0, this, [this, column] {
            if (systemDock_) resizeDocks({systemDock_}, {qMin(column * 56, width() / 2)}, Qt::Horizontal);
        });
    } else {
        systemPanel_->refresh();
    }
    systemDock_->show();
    systemDock_->raise();
    windowBar_->dismiss();
    return systemPanel_;
}

// MAC-08: on the first start, in the window (a dialog of its own could stay behind it).
void MainWindow::offerSystemIntegration() {
    windowBar_->showMessage(tr("PlumaCode can add “Open in PlumaCode” to Finder, and open your text and code files when you "
                               "double-click them."),
                            {{tr("Set Up…"), [this] { showSystemIntegration(); }}, {tr("Not Now"), nullptr}});
}

ThemeEditor* MainWindow::themeEditor() {
    if (themeEditor_) return themeEditor_;
    // D2-3: a panel at the right that can be taken out of the window.
    themeDock_ = new QDockWidget(tr("Theme"), this);
    themeDock_->setObjectName(QStringLiteral("themeEditor"));
    themeDock_->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
    themeEditor_ = new ThemeEditor(themeDock_);
    themeDock_->setWidget(themeEditor_);
    addDockWidget(Qt::RightDockWidgetArea, themeDock_);
    themeDock_->hide();
    connect(themeEditor_, &ThemeEditor::previewChanged, this, [](const plumacode::Theme& theme) { setThemePreview(theme); });
    connect(themeEditor_, &ThemeEditor::closeRequested, themeDock_, &QDockWidget::close);
    connect(themeEditor_, &ThemeEditor::saveRequested, this, &MainWindow::saveTheme);
    // T-12: a theme as one file, to give and to take.
    connect(themeEditor_, &ThemeEditor::exportRequested, this, [this] {
        const QString path = askThemeFile(true, themeEditor_->theme().name);
        if (path.isEmpty()) return;
        QString error;
        if (!themeEditor_->exportTo(path, &error)) showError(tr("Export Theme"), error);
        else statusBar_->showMessage(tr("Theme exported: %1").arg(QDir::toNativeSeparators(path)), 5000);
    });
    connect(themeEditor_, &ThemeEditor::importRequested, this, [this] {
        const QString path = askThemeFile(false, {});
        if (!path.isEmpty()) importTheme(path);
    });
    connect(themeEditor_, &ThemeEditor::whatIsThisRequested, this, [this] {
        whatIsThis_ = true;
        qApp->installEventFilter(this);
        statusBar_->showMessage(tr("Click what you want to change."), 5000);
    });
    // Closed without saving: the theme in use comes back (T-06).
    connect(themeDock_, &QDockWidget::visibilityChanged, this, [this](bool visible) {
        if (!visible && !themeDock_->isVisible() && themePreview()) setThemePreview(std::nullopt);
    });
    return themeEditor_;
}

void MainWindow::editTheme() {
    using Choice = plumacode::Settings::ThemeChoice;
    const plumacode::Settings& s = settings_->settings();
    ThemeEditor* editor = themeEditor();
    if (!themeDock_->isVisible()) {
        setThemePreview(std::nullopt);  // the theme in use, not an earlier preview
        const QString file = s.theme == Choice::File ? QDir(settings_->folder()).absoluteFilePath(s.themeFile) : QString();
        const QString builtin = s.theme == Choice::Dos    ? QStringLiteral("dos")
                                : theme_.dark             ? QStringLiteral("dark")
                                                          : QStringLiteral("light");
        editor->start(theme_, file, builtin, systemIsDark());
    }
    themeDock_->show();
    themeDock_->raise();
    editor->list()->setFocus();
}

void MainWindow::saveTheme() {
    ThemeEditor* editor = themeEditor();
    QString name;
    if (editor->file().isEmpty()) {
        name = askThemeName(editor->theme().name + QStringLiteral(" ") + tr("(mine)"));
        if (name.isEmpty()) return;
    }
    const bool newFile = editor->file().isEmpty();
    QString error;
    const QString path = editor->save(settings_->folder(), name, &error);
    if (path.isEmpty()) {
        showError(tr("Save Theme"), tr("The theme could not be saved: %1").arg(error));
        return;
    }
    // T-07: a new theme is chosen in the settings, by its path from there.
    if (newFile && !settings_->setValue({QStringLiteral("theme")}, QDir(settings_->folder()).relativeFilePath(path), &error)) {
        showError(tr("Save Theme"), tr("The theme was saved as %1, but the settings could not be changed: %2")
                                        .arg(QDir::toNativeSeparators(path), error));
        return;
    }
    settings_->reload();
    setThemePreview(std::nullopt);  // the file is the theme now
    statusBar_->showMessage(tr("Theme saved: %1").arg(QDir::toNativeSeparators(path)), 5000);
}

bool MainWindow::importTheme(const QString& path) {
    // Checked, copied into themes/ next to the settings (T-13: converted, if it is a VS Code or
    // TextMate theme; T-17: taken out of a VS Code extension), and chosen.
    QString error;
    QFile in(path);
    if (!in.open(QIODevice::ReadOnly)) {
        showError(tr("Import Theme"), tr("%1 could not be read: %2").arg(QDir::toNativeSeparators(path), in.errorString()));
        return false;
    }
    QByteArray data = in.readAll();
    QString base = QFileInfo(path).completeBaseName();
    QString themePath = path;  // where the theme is, for what it includes
    plumacode::themeimport::Loader load = [](const QString& file) -> std::optional<QByteArray> {
        QFile f(file);
        if (!f.open(QIODevice::ReadOnly)) return std::nullopt;
        return f.readAll();
    };
    // T-17: a VS Code extension (.vsix, a zip): its themes, one of them chosen.
    QHash<QString, QByteArray> files;
    if (data.startsWith("PK\x03\x04")) {
        const auto read = plumacode::zip::read(data, [](const QString& name) {
            return name.startsWith(QLatin1String("extension/")) &&
                   (name.endsWith(QLatin1String(".json"), Qt::CaseInsensitive) || name.endsWith(QLatin1String(".jsonc"), Qt::CaseInsensitive) ||
                    name.endsWith(QLatin1String(".tmTheme"), Qt::CaseInsensitive));
        }, &error);
        if (!read) {
            showError(tr("Import Theme"), tr("%1 cannot be read: %2").arg(QDir::toNativeSeparators(path), error));
            return false;
        }
        files = *read;
        const QList<plumacode::themeimport::ExtensionTheme> themes =
            plumacode::themeimport::extensionThemes(files.value(QStringLiteral("extension/package.json")), QStringLiteral("extension"));
        QList<plumacode::themeimport::ExtensionTheme> found;
        for (const auto& t : themes)
            if (files.contains(t.path)) found.append(t);
        if (found.isEmpty()) {
            showError(tr("Import Theme"), tr("%1 has no colour themes.").arg(QDir::toNativeSeparators(path)));
            return false;
        }
        int chosen = 0;
        if (found.size() > 1) {
            QStringList labels;
            for (const auto& t : found) labels << t.label;
            chosen = askThemeChoice(labels);
            if (chosen < 0 || chosen >= found.size()) return false;
        }
        data = files.value(found[chosen].path);
        base = found[chosen].label;
        base.replace(QRegularExpression(QStringLiteral(R"([\\/:*?"<>|])")), QStringLiteral("-"));
        themePath = found[chosen].path;
        load = [files](const QString& file) -> std::optional<QByteArray> {
            if (const auto it = files.constFind(file); it != files.cend()) return *it;
            return std::nullopt;
        };
    }
    const std::optional<QByteArray> converted = plumacode::themeimport::convert(data, base, &error, themePath, load);
    if (!converted && !error.isEmpty()) {
        showError(tr("Import Theme"), tr("%1 is not a theme: %2").arg(QDir::toNativeSeparators(path), error));
        return false;
    }
    const QByteArray text = converted ? *converted : data;
    const std::optional<plumacode::Theme> theme = plumacode::Theme::fromJsonc(text, &error);
    if (!theme) {
        showError(tr("Import Theme"), tr("%1 is not a theme: %2").arg(QDir::toNativeSeparators(path), error));
        return false;
    }
    const QString dir = settings_->folder() + QStringLiteral("/themes");
    QDir().mkpath(dir);
    QString target = dir + u'/' + base + QStringLiteral(".jsonc");
    const bool same = QFileInfo(target).canonicalFilePath() == QFileInfo(path).canonicalFilePath();
    for (int n = 2; !same && QFileInfo::exists(target); ++n) target = dir + u'/' + base + QStringLiteral("-%1.jsonc").arg(n);
    if (!same) {
        QSaveFile out(target);
        if (!out.open(QIODevice::WriteOnly) || out.write(text) != text.size() || !out.commit()) {
            showError(tr("Import Theme"), tr("%1 could not be copied.").arg(QDir::toNativeSeparators(path)));
            return false;
        }
    }
    if (!settings_->setValue({QStringLiteral("theme")}, QDir(settings_->folder()).relativeFilePath(target), &error)) {
        showError(tr("Import Theme"), error);
        return false;
    }
    settings_->reload();
    setThemePreview(std::nullopt);
    if (themeDock_ && themeDock_->isVisible()) {
        themeDock_->hide();
        editTheme();  // now editing the imported theme
    }
    statusBar_->showMessage(tr("Theme imported: %1").arg(theme->name), 5000);
    return true;
}

QString MainWindow::askThemeFile(bool save, const QString& name) {
    if (save)
        return QFileDialog::getSaveFileName(this, tr("Export Theme"), name + QStringLiteral(".jsonc"), tr("Themes (*.jsonc *.json)"));
    return QFileDialog::getOpenFileName(this, tr("Import Theme"), QString(),
                                        tr("Themes and VS Code extensions (*.jsonc *.json *.tmTheme *.vsix)"));
}

int MainWindow::askThemeChoice(const QStringList& labels) {
    bool ok = false;
    const QString label = QInputDialog::getItem(this, tr("Import Theme"), tr("The extension has several themes. Which one?"), labels, 0, false, &ok);
    return ok ? int(labels.indexOf(label)) : -1;
}

QString MainWindow::askThemeName(const QString& suggested) {
    return QInputDialog::getText(this, tr("Save Theme"), tr("A name for your theme:"), QLineEdit::Normal, suggested).trimmed();
}

QStringList MainWindow::themePathAt(QWidget* widget, const QPoint& global) const {
    // T-05: what part of the theme paints what is under the mouse.
    for (QWidget* w = widget; w; w = w->parentWidget()) {
        if (qobject_cast<QScrollBar*>(w)) return {QStringLiteral("ui"), QStringLiteral("scrollBar")};
        if (auto* editor = qobject_cast<EditorView*>(w)) {
            const QPoint at = editor->viewport()->mapFromGlobal(global);
            if (at.x() < 0) return {QStringLiteral("editor"), QStringLiteral("lineNumber")};
            const sptr_t pos = editor->send(SCI_POSITIONFROMPOINTCLOSE, at.x(), at.y());
            if (pos < 0) return {QStringLiteral("editor"), QStringLiteral("background")};
            const plumacode::Token token = editor->tokenAt(pos);
            static const char* const names[] = {"default", "comment",      "keyword", "string",   "number",
                                                "operator", "preprocessor", "heading", "emphasis", "link"};
            if (token == plumacode::Token::Default) return {QStringLiteral("editor"), QStringLiteral("foreground")};
            return {QStringLiteral("syntax"), QString::fromLatin1(names[int(token)]), QStringLiteral("color")};
        }
        if (qobject_cast<QMenuBar*>(w) || qobject_cast<QMenu*>(w)) return {QStringLiteral("ui"), QStringLiteral("menu")};
        if (qobject_cast<QTabBar*>(w)) return {QStringLiteral("ui"), QStringLiteral("activeTab")};
        if (qobject_cast<FunctionKeyBar*>(w)) return {QStringLiteral("ui"), QStringLiteral("highlight")};
        if (w == statusBar_) return {QStringLiteral("ui"), QStringLiteral("statusBar")};
        if (w == sideBar_) return {QStringLiteral("ui"), QStringLiteral("background")};
        if (qobject_cast<plumamd::MarkdownView*>(w)) return {QStringLiteral("markdown"), QStringLiteral("colors"), QStringLiteral("text")};
        if (w == findBar_ || w == goToLineBar_ || w == findInFiles_) return {QStringLiteral("ui"), QStringLiteral("panel")};
    }
    return {QStringLiteral("ui"), QStringLiteral("background")};
}

void MainWindow::openThemeSample() {
    // Code with every syntax category, and Markdown with every element of the preview.
    static const char* const code =
        "// Theme sample: a comment, and below each kind of text the editor colours.\n"
        "#include <cstdio>\n"
        "\n"
        "/* A block comment. */\n"
        "int main(int argc, char** argv) {\n"
        "    const char* text = \"a string\";\n"
        "    double ratio = 4.5 * argc + 0x2A;\n"
        "    if (argc > 1 && ratio != 0) return 1;\n"
        "    std::printf(\"%s %f\\n\", text, ratio);\n"
        "    return 0;\n"
        "}\n";
    static const char* const markdown =
        "# A heading\n\nText with *emphasis*, **strong** words, `code` and a [link](https://example.com).\n\n"
        "> A quote.\n\n- [x] A task done\n- [ ] One to do\n\n| Table | Header |\n|---|---|\n| a | b |\n\n"
        "```cpp\nint shown = 1;\n```\n";
    const QString titles[] = {tr("Theme Sample (code)"), tr("Theme Sample (Markdown)")};
    int n = 0;
    for (const auto& [name, text] : {std::pair{"sample.cpp", code}, std::pair{"sample.md", markdown}}) {
        DocumentTab* current = currentDocument();
        DocumentTab* tab = current && current->isPristine() && documents().size() == 1 ? current : newDocument();
        tab->setUntitledName(titles[n++]);
        tab->setLanguage(LanguageRegistry::forPath(QString::fromLatin1(name)));
        tab->editor()->setContent(QByteArray(text));
        if (tab->isMarkdown()) tab->toggleMarkdownMode();
    }
    updateTabTitles();
}

DocumentTab* MainWindow::openPreviewToSide() {
    DocumentTab* current = currentDocument();
    if (!current || !current->document()->isMarkdown()) return nullptr;
    DocumentTab* doc = current->document();
    QTabWidget* from = groupOf(current);
    // One preview per document: shown again if there is one.
    for (DocumentTab* p : doc->previews()) {
        showTab(p);
        return p;
    }
    QTabWidget* right = grid_->neighbour(from, Side::Right);
    if (!right) {
        right = createGroup();
        grid_->split(from, right, Side::Right);
    }
    DocumentTab* preview = addTab(right, doc, true);
    if (!preview) return nullptr;
    right->setCurrentWidget(preview);
    showTab(current);  // the focus stays in the document
    current->setFocus();
    updateTabTitles();
    return preview;
}

bool MainWindow::compareWith(const QString& path) {
    DocumentTab* left = currentDocument();
    if (!left || left->isMarkdownView()) return false;
    QTabWidget* from = tabs_;
    QTabWidget* right = grid_->neighbour(from, Side::Right);
    if (!right) {
        right = createGroup();
        grid_->split(from, right, Side::Right);
    }
    setActiveGroup(right);
    if (!openFile(path)) return false;
    DocumentTab* other = currentDocument();
    if (!other || other == left || other->isMarkdownView()) return false;
    // HX-12: when either is in hex (a binary file), both, compared byte by byte.
    if (left->isHexView() || other->isHexView()) {
        for (DocumentTab* tab : {left, other}) {
            QString error;
            if (!tab->isHexView() && !tab->toggleHexMode(&error)) {
                showError(tr("Compare With"), error);
                return false;
            }
        }
        currentChanged();
        linkHexComparison(left, other);
        return true;
    }
    linkComparison(left, other);
    return true;
}

void MainWindow::linkHexComparison(DocumentTab* left, DocumentTab* other) {
    HexView* a = left->hexEditor()->view();
    HexView* b = other->hexEditor()->view();
    a->setPartner(b);
    // HX-25: aligned, so that inserted or deleted bytes do not make the rest differ.
    const qint64 larger = std::max(a->buffer().size(), b->buffer().size());
    if (larger <= HexView::alignLimit() && a->buffer().isComplete() && b->buffer().isComplete()) {
        std::unique_ptr<QProgressDialog> progress;
        const qint64 total = b->buffer().size();
        const bool aligned = a->alignWithPartner([&](qint64 at) {
            if (!progress) {
                progress = std::make_unique<QProgressDialog>(tr("Aligning the two files…"), tr("Cancel"), 0, 1000, this);
                progress->setWindowModality(Qt::WindowModal);
                progress->setMinimumDuration(400);
            }
            progress->setValue(int(total > 0 ? at * 1000 / total : 0));
            return !progress->wasCanceled();
        });
        if (aligned) {
            const HexView::DiffSummary d = a->diffSummary();
            if (d.changed == 0 && d.deleted == 0 && d.inserted == 0) statusBar_->showMessage(tr("The two are the same, byte for byte."), 8000);
            else
                statusBar_->showMessage(tr("Changed: %1 bytes; only at the left: %2; only at the right: %3. Find → Next Change goes from one to the next.")
                                            .arg(QLocale().toString(d.changed), QLocale().toString(d.deleted), QLocale().toString(d.inserted)),
                                        10000);
            return;
        }
    }
    // How much they differ, offset by offset, when it is quick to know.
    constexpr qint64 kCountLimit = 256 << 20;
    if (larger <= kCountLimit) {
        const qint64 n = a->differenceCount();
        statusBar_->showMessage(n == 0 ? tr("The two are the same, byte for byte.")
                                       : tr("Bytes that differ: %1. Find → Next Change goes from one to the next.").arg(QLocale().toString(n)),
                                8000);
    }
}

bool MainWindow::compareWithBase() {
    // DG-13: the document's base (its version in git, or as saved) at the left, read-only, and
    // the document at the right, compared as Compare With… does.
    DocumentTab* doc = currentDocument();
    if (!doc || doc->isMarkdownView() || !doc->changeMarkers()) return false;
    ChangeMarkers* markers = doc->changeMarkers();
    if (markers->isReadingBase()) {
        // Just opened (or the repository just changed): git is still being read. The comparison
        // opens when it has been, if the document is still the current one.
        statusBar_->showMessage(tr("Reading the original…"), 3000);
        connect(markers, &ChangeMarkers::baseReady, this, [this, doc = QPointer<DocumentTab>(doc)] {
            if (doc && currentDocument() == doc) compareWithBase();
        }, Qt::SingleShotConnection);
        return true;
    }
    const QByteArray base = markers->baseText();
    if (markers->base() == ChangeMarkers::Base::None) {
        statusBar_->showMessage(tr("There is no version to compare with: the file is new or git does not follow it."), 6000);
        return false;
    }
    QTabWidget* from = groupOf(doc);
    QTabWidget* left = grid_->neighbour(from, Side::Left);
    if (!left) {
        left = createGroup();
        grid_->split(from, left, Side::Left);
    }
    DocumentTab* original = addTab(left);
    original->startNew();
    original->setLanguage(doc->language());
    original->editor()->setContent(base);
    original->editor()->send(SCI_SETREADONLY, 1);
    const QString what = markers->base() == ChangeMarkers::Base::Git ? tr("in git") : tr("saved");
    original->setUntitledName(tr("%1 (%2)").arg(doc->fileName(), what));
    updateTabTitles();
    showTab(doc);
    linkComparison(original, doc);
    return true;
}

void MainWindow::linkComparison(DocumentTab* left, DocumentTab* other) {
    // The two scroll together, line for line, until one of them closes.
    EditorView* a = left->editor();
    EditorView* b = other->editor();
    auto follow = [](EditorView* from, EditorView* to) {
        return [from, to](Scintilla::Update updated) {
            if (!(int(updated) & SC_UPDATE_V_SCROLL)) return;
            const sptr_t line = from->send(SCI_GETFIRSTVISIBLELINE);
            if (to->send(SCI_GETFIRSTVISIBLELINE) != line) to->send(SCI_SETFIRSTVISIBLELINE, line);
        };
    };
    connect(a, &ScintillaEditBase::updateUi, b, follow(a, b));
    connect(b, &ScintillaEditBase::updateUi, a, follow(b, a));
    b->send(SCI_SETFIRSTVISIBLELINE, a->send(SCI_GETFIRSTVISIBLELINE));
    // G-13: the lines only one side has, tinted (the left's in the deleted colour, the right's
    // in the added one), again after each pause in typing on either side.
    auto* timer = new QTimer(b);
    timer->setSingleShot(true);
    timer->setInterval(300);
    auto mark = [a = QPointer<EditorView>(a), b = QPointer<EditorView>(b)] {
        if (!a || !b) return;
        for (EditorView* e : {a.data(), b.data()}) {
            e->send(SCI_MARKERDELETEALL, EditorView::kCompareRemoved);
            e->send(SCI_MARKERDELETEALL, EditorView::kCompareAdded);
        }
        const QByteArray left = a->content();
        const QByteArray right = b->content();
        if (left.size() > 8 * 1024 * 1024 || right.size() > 8 * 1024 * 1024) return;
        const auto changes = plumacode::diffLines(left, right);
        if (!changes) return;
        for (const plumacode::LineChange& c : *changes) {
            for (qsizetype l = c.baseLine; l < c.baseLine + c.baseCount; ++l) a->send(SCI_MARKERADD, l, EditorView::kCompareRemoved);
            for (qsizetype l = c.line; l < c.line + (c.kind == plumacode::LineChange::Kind::Deleted ? 0 : c.count); ++l)
                b->send(SCI_MARKERADD, l, EditorView::kCompareAdded);
        }
    };
    connect(timer, &QTimer::timeout, b, mark);
    connect(left, &DocumentTab::contentChanged, timer, qOverload<>(&QTimer::start));
    connect(other, &DocumentTab::contentChanged, timer, qOverload<>(&QTimer::start));
    // Ended when one of them closes (discardTab()): the other's tint goes.
    comparisons_.append(std::pair{QPointer<DocumentTab>(left), QPointer<DocumentTab>(other)});
    mark();
}

void MainWindow::findRepository() {
    // GT-05: off the GUI thread; the window does not wait for it. On servers too (GT-44).
    // MR-01: in a folder of projects, the repositories of its subfolders.
    if (!repositories_) {
        repositories_ = new RepositorySet(this);
        connect(repositories_, &RepositorySet::changed, this, &MainWindow::repositoriesChanged);
        connect(repositories_, &RepositorySet::repositoryChanged, this, [this](GitRepository* repository) {
            // Its branch in the tree. Not the whole of repositoriesChanged(): that reads the status
            // of them all again, which refreshes repository_, which says it changed, and so on.
            if (repositories_->several()) showRepositoryBranches();
            else if (plumacode::paths::isRemote(folder_)) remoteTreeStatus();
            if (repository == repository_) updateBranchStatus();
        });
        // A project cloned into the folder, or removed: looked for again once things settle.
        rescanTimer_ = new QTimer(this);
        rescanTimer_->setSingleShot(true);
        rescanTimer_->setInterval(2000);
        connect(rescanTimer_, &QTimer::timeout, repositories_, &RepositorySet::rescan);
        connect(indexer_, &plumacode::FileIndexer::filesChanged, this, [this] {
            if (repositories_->several()) rescanTimer_->start();
        });
    }
    const plumacode::Settings& s = settings_->settings();
    RepositorySet::Options options;
    options.depth = s.gitRepositoryScanDepth;
    options.folderExcludes = s.folderExcludePatterns;
    repositories_->setFolder(folder_, s.gitPath, options);
}

void MainWindow::repositoriesChanged() {
    if (!repositories_ || repositories_->folder() != folder_) return;
    chooseRepository();
    // MR-05: the view of them all, in a folder of several.
    if (repositoriesButton_) repositoriesButton_->setVisible(repositories_->several());
    if (!repositories_->several() && repositoriesPanel_ && sideStack_->currentWidget() == repositoriesPanel_ && sideBar_)
        showSidePage(sideBar_);
    showRepositoryBranches();
    if (plumacode::paths::isRemote(folder_)) remoteTreeStatus();
    else if (repositories_->several() && statusTimer_) statusTimer_->start();  // the colours of the new ones
    else if (repositories_->several()) refreshTreeStatus();
}

void MainWindow::showRepositoryBranches() {
    if (sideBar_ && repositories_) {
        // MR-04: each one's branch beside its folder (the folder's own is the window's title).
        QStringList roots;
        QHash<QString, QString> branches;
        for (const RepositorySet::Entry& e : repositories_->entries()) {
            if (!e.repository) continue;
            roots.append(e.path);
            if (e.path == folder_ || !e.repository->loaded()) continue;
            const plumacode::gitparse::Status& status = e.repository->status();
            branches.insert(e.path.mid(folder_.size() + 1), status.branch.isEmpty() ? status.oid.left(7) : status.branch);
        }
        sideBar_->setRepositories(roots, branches);
    }
}

void MainWindow::chooseRepository() {
    // MR-02: the current document's repository; in a folder of several, the last one stays
    // while the document is in none.
    GitRepository* chosen = nullptr;
    if (repositories_ && repositories_->folder() == folder_) {
        const QList<GitRepository*> all = repositories_->repositories();
        if (!repositories_->several()) {
            chosen = all.value(0);
        } else {
            if (DocumentTab* tab = currentDocument(); tab && !tab->path().isEmpty()) chosen = repositories_->repositoryOf(tab->path());
            if (!chosen && repository_ && all.contains(repository_.data())) chosen = repository_;
            if (!chosen && all.size() == 1 && !repositories_->searching()) chosen = all.first();
        }
    }
    if (chosen == repository_) return;
    // QA-02: the window's own, held while it is (it may stay when the side bar's set lets it go).
    if (repository_) repository_->release(this);
    repository_ = chosen;
    if (repository_) repository_->hold(this);
    updateBranchStatus();
}

void MainWindow::updateBranchStatus() {
    if (!repository_ || !repository_->loaded()) {
        statusBar_->setBranch({}, {});
        return;
    }
    const plumacode::gitparse::Status& status = repository_->status();
    // MR-02: in a folder of several, which one.
    const bool several = repositories_ && repositories_->several();
    QString name;
    if (several) {
        const QString path = repositories_->pathOf(repository_);
        name = path.isEmpty() || path == folder_ ? repository_->name() : path.mid(folder_.size() + 1);
    }
    QString text = QStringLiteral("⎇ ") + (several ? name + QStringLiteral(": ") : QString())
                   + (status.branch.isEmpty() ? status.oid.left(7) : status.branch);
    // A dot when there are changes not yet in a commit; how far from the remote branch.
    if (!status.files.isEmpty()) text += QStringLiteral(" ●");
    if (status.ahead > 0) text += QStringLiteral(" ↑%1").arg(status.ahead);
    if (status.behind > 0) text += QStringLiteral(" ↓%1").arg(status.behind);
    QString tip = status.branch.isEmpty() ? tr("No branch: HEAD is at commit %1").arg(status.oid.left(7))
                                          : tr("Branch %1").arg(status.branch);
    if (several) tip = tr("Repository %1").arg(plumacode::paths::display(repository_->root())) + u'\n' + tip;
    if (!status.files.isEmpty()) tip += u'\n' + tr("Files changed: %1").arg(status.files.size());
    if (!status.upstream.isEmpty()) tip += u'\n' + tr("Follows %1").arg(status.upstream);
    tip += u'\n' + tr("Click to switch branch");
    statusBar_->setBranch(text, tip);
}

void MainWindow::switchBranch() {
    if (!repository_) {
        // MR-03: in a folder of several, which one first.
        if (repositories_ && repositories_->several() && !repositories_->repositories().isEmpty()) {
            pickRepository([this](GitRepository* repository) { RepositoryWindow::pickBranch(this, branchPanel_, repository); });
            return;
        }
        openRepository();  // says why there is none
        return;
    }
    RepositoryWindow::pickBranch(this, branchPanel_, repository_);
}

void MainWindow::pickRepository(std::function<void(GitRepository*)> chosen) {
    if (!repositoryPanel_) repositoryPanel_ = new QuickPanel(this);
    auto repositories = std::make_shared<QList<QPointer<GitRepository>>>();
    QList<QuickPanel::Item> items;
    for (const RepositorySet::Entry& e : repositories_->entries()) {
        if (!e.repository) continue;
        const QString name = e.path == folder_ ? e.repository->name() : e.path.mid(folder_.size() + 1);
        QStringList detail;
        if (e.repository->loaded()) {
            const plumacode::gitparse::Status& status = e.repository->status();
            detail << QStringLiteral("⎇ ") + (status.branch.isEmpty() ? status.oid.left(7) : status.branch);
            if (!status.files.isEmpty()) detail << QStringLiteral("●");
            if (status.ahead > 0) detail << QStringLiteral("↑%1").arg(status.ahead);
            if (status.behind > 0) detail << QStringLiteral("↓%1").arg(status.behind);
        }
        // The current one first: Enter takes it.
        items.append({name, detail.join(u' '), int(repositories->size()), e.repository == repository_ ? 1 : 0,
                      int(name.lastIndexOf(u'/') + 1)});
        repositories->append(e.repository);
    }
    disconnect(repositoryPanel_, &QuickPanel::accepted, nullptr, nullptr);
    connect(repositoryPanel_, &QuickPanel::accepted, this, [repositories, chosen](int id) {
        if (id < 0 || id >= repositories->size() || !repositories->at(id)) return;
        chosen(repositories->at(id));
    });
    repositoryPanel_->open(items, tr("Repository"));
}

RepositoriesPanel* MainWindow::repositoriesPanel() {
    if (!repositoriesPanel_) {
        sidePanel();
        repositoriesPanel_ = new RepositoriesPanel(sideStack_);
        sideStack_->addWidget(repositoriesPanel_);
        repositoriesPanel_->list()->installEventFilter(this);  // K-05: Esc goes back to the document
        repositoriesPanel_->setRepositories(repositories_);
        repositoriesPanel_->setPullRebase(settings_->settings().gitPullRebase);
        connect(repositoriesPanel_, &RepositoriesPanel::openRequested, this,
                [this](GitRepository* repository) { openRepository(repository->root()); });
        connect(repositoriesPanel_, &RepositoriesPanel::revealRequested, this, [this](const QString& path) {
            if (!sideBar_ || path.isEmpty()) return;
            showSidePage(sideBar_);
            sideBar_->reveal(path);
        });
    }
    return repositoriesPanel_;
}

void MainWindow::showRepositories() {
    // MR-05: only a folder of several has them; a repository's folder opens its window.
    if (!repositories_ || !repositories_->several() || repositories_->folder() != folder_) {
        openRepository();
        return;
    }
    showSidePage(repositoriesPanel());
    QTreeWidget* list = repositoriesPanel_->list();
    if (!list->currentItem() && list->topLevelItemCount() > 0) list->setCurrentItem(list->topLevelItem(0));
    list->setFocus();
}

void MainWindow::openRepository(const QString& from, std::function<void(RepositoryWindow*)> then) {
    // MR-03: in a folder of several, a list of them (the current one first).
    if (from.isEmpty() && repositories_ && repositories_->several() && repositories_->folder() == folder_) {
        if (!repositories_->repositories().isEmpty()) {
            pickRepository([this, then](GitRepository* repository) { openRepository(repository->root(), then); });
        } else if (repositories_->searching()) {
            showError(tr("Open Repository"), tr("PlumaCode is still looking for git repositories in the folder. Try again in a moment."));
        } else {
            showError(tr("Open Repository"),
                      tr("There is no git repository in the folder or in its subfolders. The \"gitRepositoryScanDepth\" setting "
                         "says how many levels of subfolders are looked into."));
        }
        return;
    }
    // The window's folder, or the current document's.
    QString folder = from.isEmpty() ? folder_ : from;
    if (folder.isEmpty() && currentDocument() && !currentDocument()->path().isEmpty())
        folder = plumacode::paths::parent(currentDocument()->path());
    if (folder.isEmpty()) {
        showError(tr("Open Repository"), tr("Open a folder that is in a git repository first."));
        return;
    }
    GitRepository::find(folder, settings_->settings().gitPath, this, [this, then, folder](GitRepository* repository, const QString& error) {
        if (!repository) {
            showError(tr("Open Repository"), error.contains(QStringLiteral("installed")) && !plumacode::paths::isRemote(folder)
                                                  ? tr("git is not installed, or the path in the \"gitPath\" setting is wrong. "
                                                       "You can get it from https://git-scm.com.")
                                                  : error);
            return;
        }
        RepositoryWindow* window = RepositoryWindow::of(repository);
        if (!window) {
            window = new RepositoryWindow(repository);
            connect(window, &RepositoryWindow::openRequested, this, &MainWindow::openFromRepository);
            // GT-43: a submodule or another worktree, in a window of its own.
            connect(window, &RepositoryWindow::openRepositoryRequested, this, [this](const QString& path) { openRepository(path); });
            // Its size, columns and options, kept with the editor's session.
            if (session_) {
                const QByteArray hash = QCryptographicHash::hash(repository->root().toUtf8(), QCryptographicHash::Sha1).toHex().left(20);
                window->setStateFile(session_->root() + QStringLiteral("/Git/") + QString::fromLatin1(hash) + QStringLiteral(".json"));
            }
            const plumacode::Settings& s = settings_->settings();
            window->setAppearance(theme_, theme_.editor.fontFamily.isEmpty() ? s.fontFamily : theme_.editor.fontFamily,
                                  theme_.editor.fontSize > 0 ? theme_.editor.fontSize : s.fontSize);
            window->setRemoteOptions(s.gitPullRebase, s.gitAutoFetch);
            if (!window->restoredGeometry()) window->move(geometry().center() - window->rect().center());
        }
        if (window->isMinimized()) window->showNormal();
        window->show();
        window->raise();
        window->activateWindow();
        // GT-43: kept for Git → Recent Repositories.
        if (session_) {
            const QString file = session_->root() + QStringLiteral("/Git/recent.json");
            QStringList recent = recentRepositories();
            recent.removeAll(repository->root());
            recent.prepend(repository->root());
            while (recent.size() > 12) recent.removeLast();
            QDir().mkpath(QFileInfo(file).absolutePath());
            QSaveFile f(file);
            if (f.open(QIODevice::WriteOnly)) {
                f.write(QJsonDocument(QJsonArray::fromStringList(recent)).toJson());
                f.commit();
            }
        }
        if (then) then(window);
    });
}

QStringList MainWindow::recentRepositories() const {
    QStringList list;
    if (!session_) return list;
    QFile f(session_->root() + QStringLiteral("/Git/recent.json"));
    if (!f.open(QIODevice::ReadOnly)) return list;
    for (const QJsonValue& v : QJsonDocument::fromJson(f.readAll()).array())
        if (plumacode::paths::isRemote(v.toString()) || QFileInfo(v.toString()).isDir()) list << v.toString();
    return list;
}

void MainWindow::fillRecentRepositories(QMenu* menu) {
    menu->clear();
    const QStringList recent = recentRepositories();
    for (const QString& root : recent)
        menu->addAction(QFileInfo(root).fileName() + QStringLiteral("  —  ") + plumacode::paths::display(root), this, [this, root] { openRepository(root); });
    if (recent.isEmpty()) menu->addAction(tr("(none yet)"))->setEnabled(false);
}

namespace {

// The current document's path from its repository's root, or empty.
QString inRepository(const RepositoryWindow* window, const QString& path) {
    if (!window || !window->repository() || path.isEmpty()) return {};
    return window->repository()->relativePath(path);
}

}  // namespace

void MainWindow::gitFileHistory() {
    DocumentTab* doc = currentDocument();
    if (!doc || doc->path().isEmpty()) return;
    const QString path = doc->path();
    openRepository(plumacode::paths::parent(path), [path](RepositoryWindow* window) {
        if (const QString relative = inRepository(window, path); !relative.isEmpty()) window->showFileHistory(relative);
    });
}

void MainWindow::gitBlame() {
    DocumentTab* doc = currentDocument();
    if (!doc || doc->path().isEmpty()) return;
    const QString path = doc->path();
    const int line = doc->editor()->caretLine();
    openRepository(plumacode::paths::parent(path), [path, line](RepositoryWindow* window) {
        if (const QString relative = inRepository(window, path); !relative.isEmpty()) window->blame(relative, line);
    });
}

void MainWindow::gitLineHistory() {
    DocumentTab* doc = currentDocument();
    if (!doc || doc->path().isEmpty()) return;
    const QString path = doc->path();
    EditorView* e = doc->editor();
    const auto first = int(e->send(SCI_LINEFROMPOSITION, e->send(SCI_GETSELECTIONSTART))) + 1;
    const auto last = int(e->send(SCI_LINEFROMPOSITION, e->send(SCI_GETSELECTIONEND))) + 1;
    openRepository(plumacode::paths::parent(path), [path, first, last](RepositoryWindow* window) {
        if (const QString relative = inRepository(window, path); !relative.isEmpty()) window->showLineHistory(relative, first, last);
    });
}

void MainWindow::openFromRepository(const QString& path, int line) {
    // GT-08: in the window of its folder (this one, if it has it), brought to the front.
    MainWindow* window = this;
    if (!plumacode::paths::isRemote(path) && QFileInfo(path).isDir()) {
        if (folder_ != QDir::cleanPath(path)) {
            MainWindow* other = manager_ ? manager_->windowWithFolder(path) : nullptr;
            if (!other) {
                openFolderInNewWindow(path);
                return;
            }
            window = other;
        }
    } else {
        if (manager_) window = manager_->windowForFile(path);
        if (!window) return;
        if (line > 0) window->openAt(path, line);
        else window->openFile(path);
    }
    if (window->isMinimized()) window->showNormal();
    window->raise();
    window->activateWindow();
}

void MainWindow::refreshTreeStatus() {
    // DG-12: the files git sees changed, marked in the side bar; read off the GUI thread, again
    // when the repository or the folder's files change, and after saving.
    chooseRepository();  // MR-02: saved under another name, in another repository
    if (repository_) repository_->refresh();  // GT-05: the dot of changes in the status bar
    if (!sideBar_) return;
    const plumacode::Settings& s = settings_->settings();
    if (folder_.isEmpty() || !s.gutterDiff) {
        sideBar_->setStatus({}, {}, {});
        return;
    }
    if (plumacode::paths::isRemote(folder_)) {
        // DG-12 (GT-44): from the repository's status, which the server's git gave; shown again
        // each time the repository is read (findRepository()).
        remoteTreeStatus();
        return;
    }
    if (!statusTimer_) {
        statusTimer_ = new QTimer(this);
        statusTimer_->setSingleShot(true);
        statusTimer_->setInterval(400);
        connect(statusTimer_, &QTimer::timeout, this, &MainWindow::refreshTreeStatus);
        connect(indexer_, &plumacode::FileIndexer::filesChanged, statusTimer_, qOverload<>(&QTimer::start));
    }
    // One at a time: a refresh can take long (hashing large files), and the changes it hears of
    // meanwhile would start more, each reading every repository again. Once more after it.
    if (statusRunning_) {
        statusAgain_ = true;
        return;
    }
    statusRunning_ = true;
    statusAgain_ = false;
    const git::Backend backend = s.git == plumacode::Settings::Git::System ? git::Backend::System : git::Backend::Builtin;
    const QString folder = folder_;
    const QString program = s.gitPath;
    // MR-04: in a folder of several, each one's, from its folder ("" for the one the folder is in).
    QStringList parts{QString()};
    if (repositories_ && repositories_->several() && repositories_->folder() == folder) {
        parts.clear();
        for (const RepositorySet::Entry& e : repositories_->entries())
            if (e.repository) parts.append(e.path == folder ? QString() : e.path.mid(folder.size() + 1));
    }
    const QPointer<MainWindow> self(this);
    QThreadPool::globalInstance()->start([self, folder, backend, program, parts] {
        QHash<QString, QChar> status;
        QStringList gitDirs;
        for (const QString& part : parts) {
            QString gitDir;
            const QHash<QString, QChar> own = git::status(part.isEmpty() ? folder : folder + u'/' + part, backend, program, &gitDir);
            if (!gitDir.isEmpty()) gitDirs.append(gitDir);
            for (auto it = own.cbegin(); it != own.cend(); ++it) {
                if (part.isEmpty()) {
                    // The one the folder is in: not what is inside the others (to it, untracked folders).
                    const bool nested = std::any_of(parts.cbegin(), parts.cend(), [&it](const QString& p) {
                        return !p.isEmpty() && (it.key() == p || it.key().startsWith(p + u'/'));
                    });
                    if (!nested) status.insert(it.key(), it.value());
                } else {
                    status.insert(part + u'/' + it.key(), it.value());
                }
            }
        }
        QMetaObject::invokeMethod(qApp, [self, folder, status, gitDirs] {
            if (!self) return;
            self->statusRunning_ = false;
            if (self->statusAgain_ && self->statusTimer_) self->statusTimer_->start();
            if (self->folder_ != folder || !self->sideBar_) return;
            self->sideBar_->setStatus(status, QColor::fromRgb(self->theme_.editor.diffModified), QColor::fromRgb(self->theme_.editor.diffAdded));
            // The repositories' index and HEAD change with git add, commits and checkouts.
            if (gitDirs.isEmpty()) return;
            if (!self->gitWatcher_) {
                self->gitWatcher_ = new QFileSystemWatcher(self);
                connect(self->gitWatcher_, &QFileSystemWatcher::fileChanged, self->statusTimer_, qOverload<>(&QTimer::start));
                connect(self->gitWatcher_, &QFileSystemWatcher::directoryChanged, self->statusTimer_, qOverload<>(&QTimer::start));
            }
            QStringList wanted;
            for (const QString& gitDir : gitDirs) wanted << gitDir << gitDir + QStringLiteral("/index") << gitDir + QStringLiteral("/HEAD");
            for (const QString& path : wanted)
                if (QFileInfo::exists(path) && !self->gitWatcher_->files().contains(path) && !self->gitWatcher_->directories().contains(path))
                    self->gitWatcher_->addPath(path);
        }, Qt::QueuedConnection);
    });
}

void MainWindow::remoteTreeStatus() {
    if (!sideBar_ || !plumacode::paths::isRemote(folder_)) return;
    QHash<QString, QChar> status;
    // MR-04: each repository of the folder's (the one it is in first; the others' files are theirs).
    const QList<RepositorySet::Entry> entries = repositories_ && repositories_->folder() == folder_
                                                    ? repositories_->entries() : QList<RepositorySet::Entry>();
    if (settings_->settings().gutterDiff) {
        const QString prefix = plumacode::paths::absolute(folder_) + u'/';
        for (const RepositorySet::Entry& e : entries) {
            if (!e.repository || !e.repository->loaded()) continue;
            for (const plumacode::gitparse::FileChange& f : e.repository->status().files) {
                // As git::status() does locally: deleted files are not in the tree.
                if (f.staged == 'D' || f.unstaged == 'D' || f.submodule) continue;
                const QString full = e.repository->filePath(f.path);
                if (!full.startsWith(prefix) || full.endsWith(u'/')) continue;
                const QString relative = full.mid(prefix.size());
                if (e.path == folder_ && std::any_of(entries.cbegin(), entries.cend(), [&relative, this](const RepositorySet::Entry& o) {
                        const QString p = o.path.mid(folder_.size() + 1);
                        return o.path != folder_ && (relative == p || relative.startsWith(p + u'/'));
                    }))
                    continue;
                const QChar what = f.untracked ? u'U' : f.staged == 'A' ? u'A' : u'M';
                status.insert(relative, what);
            }
        }
    }
    sideBar_->setStatus(status, QColor::fromRgb(theme_.editor.diffModified), QColor::fromRgb(theme_.editor.diffAdded));
}

void MainWindow::showChange() {
    // DG-05: the original lines of the change at the caret (or the next one) under it, and in
    // the bar: put them back, the previous or next change, close (Esc).
    DocumentTab* tab = currentDocument();
    if (!tab || tab->isMarkdownView() || !tab->changeMarkers()) return;
    ChangeMarkers* changes = tab->changeMarkers();
    EditorView* editor = tab->editor();
    int line = int(editor->send(SCI_LINEFROMPOSITION, editor->send(SCI_GETCURRENTPOS)));
    int index = changes->changeAt(line);
    if (index < 0) {
        line = changes->nextChange(line, true);
        if (line < 0) return;
        editor->send(SCI_GOTOLINE, line);
        index = changes->changeAt(line);
    }
    closeChange();
    const plumacode::LineChange c = changes->changes()[index];
    QByteArray before = changes->original(index);
    QByteArray shown;
    for (const QByteArray& l : before.split('\n').mid(0, std::max<qsizetype>(0, before.count('\n')))) shown += "− " + l + '\n';
    shown.chop(1);
    if (shown.isEmpty()) shown = tr("(these lines are new)").toUtf8();
    const sptr_t anchor = c.kind == plumacode::LineChange::Kind::Deleted ? std::max<qsizetype>(0, c.line - 1) : c.line + c.count - 1;
    editor->send(SCI_ANNOTATIONSETTEXT, anchor, reinterpret_cast<sptr_t>(shown.constData()));
    editor->send(SCI_ANNOTATIONSETSTYLE, anchor, EditorView::kPeekStyle);
    editor->send(SCI_ANNOTATIONSETVISIBLE, ANNOTATION_BOXED);
    editor->send(SCI_SCROLLRANGE, editor->send(SCI_POSITIONFROMLINE, anchor + before.count('\n')),
                 editor->send(SCI_POSITIONFROMLINE, c.line));
    peekTab_ = tab;
    editor->installEventFilter(this);  // Esc closes it
    const int count = int(changes->changes().size());
    tab->infoBar()->showMessage(tr("Change %1 of %2: %3").arg(index + 1).arg(count).arg(changes->describe(int(c.line))),
                                {{tr("Revert"), [this, changes, index] {
                                      closeChange();
                                      changes->revert(index);
                                  }},
                                 {tr("Previous"), [this] { goToChange(false), showChange(); }},
                                 {tr("Next"), [this] { goToChange(true), showChange(); }},
                                 {tr("Close"), [this] { closeChange(); }}});
}

void MainWindow::showPullComments(int line) {
    DocumentTab* tab = currentDocument();
    if (!tab || tab->isMarkdownView() || !pullComments_ || pullComments_->document() != tab->document()) return;
    EditorView* editor = tab->editor();
    if (line < 0) {
        line = int(editor->send(SCI_LINEFROMPOSITION, editor->send(SCI_GETCURRENTPOS)));
        if (pullComments_->threadsAt(line).isEmpty()) line = pullComments_->nextLine(line, true);
        if (line < 0) {
            const plumacode::github::PullRequest pull = pullComments_->pull();
            statusBar_->showMessage(pull.number ? tr("Pull request #%1 has no comments on this file.").arg(pull.number)
                                                : tr("The branch has no open pull request on GitHub."), 5000);
            return;
        }
    }
    const QList<plumacode::github::Thread> threads = pullComments_->threadsAt(line);
    if (threads.isEmpty()) return;
    const bool same = peekTab_ == tab && commentLine_ == line;
    if (!same) closeChange();
    // Each thread: who said what and when, the replies after it.
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    QStringList parts;
    for (const plumacode::github::Thread& t : threads) {
        QStringList lines;
        if (t.resolved) lines << tr("(resolved)");
        for (const plumacode::github::Comment& c : t.comments) {
            lines << tr("%1, %2:").arg(c.author, LineBlame::ago(c.created.toSecsSinceEpoch(), now));
            for (const QString& l : c.body.trimmed().split(u'\n')) lines << QStringLiteral("    ") + l.trimmed();
        }
        parts << lines.join(u'\n');
    }
    const QByteArray shown = parts.join(QStringLiteral("\n\n")).toUtf8();
    editor->send(SCI_ANNOTATIONCLEARALL);
    editor->send(SCI_ANNOTATIONSETTEXT, line, reinterpret_cast<sptr_t>(shown.constData()));
    editor->send(SCI_ANNOTATIONSETSTYLE, line, EditorView::kCommentStyle);
    editor->send(SCI_ANNOTATIONSETVISIBLE, ANNOTATION_BOXED);
    if (!same) {
        editor->send(SCI_ENSUREVISIBLEENFORCEPOLICY, line);
        editor->send(SCI_GOTOLINE, line);
        editor->send(SCI_SCROLLRANGE, editor->send(SCI_POSITIONFROMLINE, std::min<sptr_t>(line + 1 + shown.count('\n'), editor->send(SCI_GETLINECOUNT) - 1)),
                     editor->send(SCI_POSITIONFROMLINE, line));
        editor->installEventFilter(this);  // Esc closes it
    }
    peekTab_ = tab;
    commentLine_ = line;
    // Which of the file's lines with comments this is.
    QList<int> lines;
    for (const PullComments::Placed& p : pullComments_->placed())
        if (lines.isEmpty() || lines.last() != p.line) lines << p.line;
    const plumacode::github::PullRequest pull = pullComments_->pull();
    const plumacode::github::Thread first = threads.first();
    const qint64 id = first.comments.first().id;
    const QString url = first.comments.first().url;
    QString message = tr("Pull request #%1 “%2”: comments on line %3 (%4 of %5)")
                          .arg(pull.number).arg(pull.title).arg(line + 1).arg(lines.indexOf(line) + 1).arg(lines.size());
    if (pullComments_->outdated() > 0) message += u' ' + tr("(%n more on code that changed)", nullptr, pullComments_->outdated());
    QList<InfoBar::Action> actions;
    actions.append({tr("Reply…"), [this, id] {
        bool ok = false;
        const QString body = QInputDialog::getMultiLineText(this, tr("Reply"), tr("Your reply (Markdown):"), {}, &ok);
        if (!ok || body.trimmed().isEmpty()) return;
        pullComments_->reply(id, body, [this](const QString& error) {
            if (!error.isEmpty()) statusBar_->showMessage(tr("GitHub did not take the reply: %1").arg(error), 8000);
        });
    }});
    if (!first.nodeId.isEmpty())
        actions.append({first.resolved ? tr("Unresolve") : tr("Resolve"), [this, id, resolve = !first.resolved] {
            pullComments_->resolve(id, resolve, [this](const QString& error) {
                if (!error.isEmpty()) statusBar_->showMessage(tr("GitHub did not take it: %1").arg(error), 8000);
            });
        }});
    if (lines.size() > 1) {
        actions.append({tr("Previous"), [this] { goToPullComment(false); }});
        actions.append({tr("Next"), [this] { goToPullComment(true); }});
    }
    if (GitRepository* repository = pullComments_->repository()) {
        actions.append({tr("Open Pull Request"), [this, root = repository->root(), number = pull.number] {
            closeChange();
            openRepository(root, [number](RepositoryWindow* window) {
                window->showPullRequests();
                window->pullRequestList()->select(number);
            });
        }});
    }
    if (!url.isEmpty()) actions.append({tr("Open on GitHub"), [url] { QDesktopServices::openUrl(QUrl(url)); }});
    actions.append({tr("Close"), [this] { closeChange(); }});
    tab->infoBar()->showMessage(message, actions);
}

void MainWindow::goToPullComment(bool forward) {
    DocumentTab* tab = currentDocument();
    if (!tab || !pullComments_) return;
    EditorView* editor = tab->editor();
    const int from = commentLine_ >= 0 && peekTab_ == tab ? commentLine_ : int(editor->send(SCI_LINEFROMPOSITION, editor->send(SCI_GETCURRENTPOS)));
    const int line = pullComments_->nextLine(from, forward);
    if (line >= 0) showPullComments(line);
}

void MainWindow::closeChange() {
    commentLine_ = -1;
    if (!peekTab_) return;
    EditorView* editor = peekTab_->editor();
    editor->send(SCI_ANNOTATIONCLEARALL);
    editor->removeEventFilter(this);
    peekTab_->infoBar()->dismiss();
    peekTab_ = nullptr;
}

void MainWindow::goToChange(bool forward) {
    DocumentTab* tab = currentDocument();
    // HX-12: in a hex comparison, from difference to difference.
    if (HexEditor* h = tab ? tab->hexEditor() : nullptr; h && h->view()->partner()) {
        if (!h->view()->goToDifference(forward)) statusBar_->showMessage(tr("No more differences."), 3000);
        return;
    }
    if (!tab || tab->isMarkdownView() || !tab->changeMarkers()) return;
    EditorView* editor = tab->editor();
    const int line = int(editor->send(SCI_LINEFROMPOSITION, editor->send(SCI_GETCURRENTPOS)));
    const int target = tab->changeMarkers()->nextChange(line, forward);
    if (target < 0) return;
    editor->send(SCI_ENSUREVISIBLEENFORCEPOLICY, target);
    editor->send(SCI_GOTOLINE, target);
}

QList<MainWindow*> MainWindow::allWindows() const {
    QList<MainWindow*> list = manager_ ? manager_->windows() : QList<MainWindow*>{const_cast<MainWindow*>(this)};
    list.removeIf([](MainWindow* w) { return !w || !w->isVisible(); });
    return list;
}

void MainWindow::switchWindow(int step) {
    const QList<MainWindow*> list = allWindows();
    if (list.size() < 2) return;
    const qsizetype at = std::max<qsizetype>(0, list.indexOf(this));
    MainWindow* next = list[(at + step + list.size()) % list.size()];
    if (next->isMinimized()) next->showNormal();
    next->raise();
    next->activateWindow();
}

bool MainWindow::moveToWindow(DocumentTab* tab, MainWindow* target) {
    if (!tab || target == this || !groupOf(tab)) return false;
    if (!target && !(target = openNewWindow())) return false;
    DocumentTab* doc = tab->document();
    const std::optional<TextTarget::ViewState> state =
        tab->textTarget() ? std::optional(tab->textTarget()->viewState()) : std::nullopt;
    DocumentTab* moved = nullptr;
    if (doc->isModified() || doc->isUntitled()) {
        // Its text goes as it is, unsaved changes included (the undo history stays behind).
        DocumentTab* current = target->currentDocument();
        DocumentTab* open = doc->isUntitled() ? nullptr : target->findTab(doc->path());
        moved = open ? open : current && current->isPristine() ? current : target->addTab();
        moved->restore(doc->path(), doc->format(), doc->language().name, doc->content(), doc->diskStamp());
        target->showTab(moved);
    } else {
        if (!target->openFile(doc->path())) return false;
        moved = target->currentDocument();
    }
    if (moved && state && moved->textTarget()) moved->textTarget()->restoreViewState(*state);
    target->updateTabTitles();
    target->updateTitle();
    // Gone from here, its other views too, without asking: it is open in the other window.
    if (tab->isView()) {
        discardTab(tab);
    } else {
        for (DocumentTab* view : doc->views()) discardTab(view);
        discardTab(doc);
    }
    target->raise();
    target->activateWindow();
    return true;
}

void MainWindow::showMoveToWindow() {
    if (!moveToWindowPanel_) {
        moveToWindowPanel_ = new QuickPanel(this);
        connect(moveToWindowPanel_, &QuickPanel::accepted, this, [this](int id) {
            const QList<MainWindow*> others = otherWindows();
            moveToWindow(currentDocument(), id >= 0 && id < others.size() ? others[id] : nullptr);
        });
    }
    QList<QuickPanel::Item> items;
    const QList<MainWindow*> others = otherWindows();
    for (int i = 0; i < others.size(); ++i) {
        MainWindow* w = others[i];
        items.append({w->folder().isEmpty() ? (w->currentDocument() ? w->currentDocument()->fileName() : tr("Untitled"))
                                            : plumacode::paths::fileName(w->folder()),
                      w->folder().isEmpty() ? QString() : plumacode::paths::display(w->folder()), i, 0, 0});
    }
    items.append({tr("New Window"), QString(), int(others.size()), 0, 0});
    moveToWindowPanel_->open(items, tr("Window"));
}

QList<MainWindow*> MainWindow::otherWindows() const {
    QList<MainWindow*> list = allWindows();
    list.removeAll(const_cast<MainWindow*>(this));
    return list;
}

void MainWindow::showWindowList() {
    if (!windowsPanel_) {
        windowsPanel_ = new QuickPanel(this);
        connect(windowsPanel_, &QuickPanel::accepted, this, [this](int id) {
            const QList<MainWindow*> list = allWindows();
            if (id < 0 || id >= list.size()) return;
            MainWindow* w = list[id];
            if (w->isMinimized()) w->showNormal();
            w->raise();
            w->activateWindow();
        });
    }
    QList<QuickPanel::Item> items;
    const QList<MainWindow*> list = allWindows();
    for (int i = 0; i < list.size(); ++i) {
        MainWindow* w = list[i];
        // Its folder (or its document, for a window of loose files) and where it is.
        const QString name = w->folder().isEmpty() ? (w->currentDocument() ? w->currentDocument()->fileName() : tr("Untitled"))
                                                  : plumacode::paths::fileName(w->folder());
        const qsizetype files = w->documents().size();
        const QString detail = !w->folder().isEmpty() ? plumacode::paths::display(w->folder())
                               : files == 1           ? tr("1 file")
                                                      : tr("%1 files").arg(files);
        items.append({name, detail, i, w == this ? 1 : 0, 0});
    }
    windowsPanel_->open(items, tr("Window"));
}

void MainWindow::showKeysHelp() {
    // K-10: the keys of the zone with the focus first, then every command with its keys (those
    // the system keeps marked). Enter runs a command; Esc closes it.
    if (!keysPanel_) {
        keysPanel_ = new QuickPanel(this);
        connect(keysPanel_, &QuickPanel::accepted, this, [this](int id) {
            if (id >= 0 && id < keysActions_.size() && keysActions_[id] && keysActions_[id]->isEnabled()) keysActions_[id]->trigger();
        });
    }
    const Zone zone = zoneOf(QApplication::focusWidget());
    QList<QuickPanel::Item> items;
    keysActions_.clear();
    auto tell = [&](const QString& keys, const QString& what) {
        items.append({what, keys, -1, 1000 - int(items.size()), 0});  // first, in this order
    };
    switch (zone) {
    case Zone::SideBar:
        tell(tr("↑ ↓"), tr("Side bar: move through the files"));
        tell(tr("→ ←"), tr("Side bar: open or close a folder"));
        tell(tr("Enter"), tr("Side bar: open the file"));
        tell(tr("Esc"), tr("Side bar: back to the document"));
        break;
    case Zone::StatusBar:
        tell(tr("← →"), tr("Status bar: from button to button"));
        tell(tr("Enter"), tr("Status bar: choose"));
        tell(tr("Esc"), tr("Status bar: back to the document"));
        break;
    case Zone::Panel:
        tell(tr("Enter"), tr("Panel: go to the result"));
        tell(tr("Esc"), tr("Panel: close it"));
        break;
    case Zone::Editors:
        break;
    }
    const QStringList reserved = keymapWarnings();
    for (const CommandRegistry::Command& c : commands_.commands()) {
        QAction* action = c.action;
        if (!action || action->shortcuts().isEmpty()) continue;
        QStringList keys;
        for (const QKeySequence& k : action->shortcuts()) keys << k.toString(QKeySequence::NativeText);
        QString name = action->text().remove(u'&');
        if (name.endsWith(u'…')) name.chop(1);
        const QString text = c.category + QStringLiteral(": ") + name;
        QString detail = keys.join(QStringLiteral("  "));
        for (const QString& w : reserved)
            if (w.contains(QStringLiteral("\"%1\"").arg(c.id))) detail += QStringLiteral(" ⚠");
        items.append({text, detail, int(keysActions_.size()), 0, int(c.category.size() + 2)});
        keysActions_.append(action);
    }
    keysPanel_->open(items, tr("Key or command"));
}

void MainWindow::showOpenDocuments() {
    // K-11: the window's open documents, as Turbo Pascal's window list: arrows, Enter, letters.
    if (!documentsPanel_) {
        documentsPanel_ = new QuickPanel(this);
        connect(documentsPanel_, &QuickPanel::accepted, this, [this](int id) {
            const QList<DocumentTab*> tabs = allTabs();
            if (id < 0 || id >= tabs.size()) return;
            showTab(tabs[id]);
            tabs[id]->setFocus();
        });
    }
    QList<QuickPanel::Item> items;
    const QList<DocumentTab*> tabs = allTabs();
    for (int i = 0; i < tabs.size(); ++i) {
        DocumentTab* tab = tabs[i];
        QString detail = tab->isUntitled() ? QString() : plumacode::paths::display(tab->path());
        if (groupCount() > 1) detail = tr("Group %1").arg(grid_->groups().indexOf(groupOf(tab)) + 1) + QStringLiteral("  ") + detail;
        items.append({tab->fileName() + (tab->isModified() ? QStringLiteral(" ●") : QString()), detail, i,
                      tab == currentDocument() ? 1 : 0, 0});
    }
    documentsPanel_->open(items, tr("Document"));
}

QList<DocumentTab*> MainWindow::recentTabs() const {
    // The tabs used, most recent first, then those never shown yet in the order of the tabs.
    QList<DocumentTab*> list;
    const QList<DocumentTab*> all = allTabs();
    for (const QPointer<DocumentTab>& tab : recentTabs_)
        if (tab && all.contains(tab.data())) list.append(tab.data());
    for (DocumentTab* tab : all)
        if (!list.contains(tab)) list.append(tab);
    return list;
}

void MainWindow::showRecentDocuments(int step) {
    // Pressed again while open (Tab with Ctrl still held): the next one, or the one before.
    if (recentPanel_ && recentPanel_->isOpen()) {
        recentPanel_->step(step);
        return;
    }
    if (!recentPanel_) {
        recentPanel_ = new QuickPanel(this);
        connect(recentPanel_, &QuickPanel::accepted, this, [this](int id) {
            // RD-06: a recent file that is not open opens.
            if (const qsizetype closed = id - recentShown_.size(); closed >= 0 && closed < recentClosed_.size()) {
                openRecent(recentClosed_[closed]);
                return;
            }
            DocumentTab* tab = id >= 0 && id < recentShown_.size() ? recentShown_[id].data() : nullptr;
            if (!tab || !allTabs().contains(tab)) return;
            showTab(tab);
            tab->setFocus();
        });
    }
    const QList<DocumentTab*> tabs = recentTabs();
    recentShown_.clear();
    // RD-06: then the recent files already closed (File > Open Recent), most recent first.
    recentClosed_.clear();
    for (const QString& path : std::as_const(recentFiles_)) {
        if (findTab(path)) continue;
        if (!plumacode::paths::isRemote(path) && !QFileInfo(path).isFile()) continue;  // a folder, or gone
        recentClosed_.append(path);
    }
    const int closedCount = int(recentClosed_.size());
    QList<QuickPanel::Item> items;
    for (int i = 0; i < tabs.size(); ++i) {
        DocumentTab* tab = tabs[i];
        recentShown_.append(tab);
        QString detail = tab->isUntitled() ? QString() : plumacode::paths::display(tab->path());
        if (groupCount() > 1) detail = tr("Group %1").arg(grid_->groups().indexOf(groupOf(tab)) + 1) + QStringLiteral("  ") + detail;
        // Ranked by `recent` while nothing is typed: the order of use.
        items.append({tab->fileName() + (tab->isModified() ? QStringLiteral(" ●") : QString()), detail, i,
                      closedCount + int(tabs.size() - i), 0});
    }
    for (int j = 0; j < closedCount; ++j) {
        const QString& path = recentClosed_[j];
        items.append({plumacode::paths::fileName(path), tr("Closed") + QStringLiteral("  ") + recentText(path),
                      int(tabs.size()) + j, closedCount - j, 0});
    }
    // The modifier of the keys that opened it (Ctrl of Ctrl+Tab): letting it go chooses.
    const Qt::KeyboardModifiers held = QGuiApplication::keyboardModifiers() & ~Qt::ShiftModifier;
    recentPanel_->open(items, tr("Recent document"));
    for (Qt::KeyboardModifier m : {Qt::ControlModifier, Qt::MetaModifier, Qt::AltModifier})
        if (held & m) {
            recentPanel_->holdWith(m);
            break;
        }
    // The one used before this one (back and forth between two with a quick Ctrl+Tab), or
    // the least recent going backwards (of the open ones: the closed come after them).
    const int total = int(items.size());
    recentPanel_->setCurrentRow(step > 0 ? std::min(1, total - 1) : std::max(0, int(tabs.size()) - 1));
}

void MainWindow::openMenuBar() {
    // K-01: F10, and Alt or Option on their own, open the first menu; the arrows go on from it.
    QMenuBar* bar = windowMenuBar();
    for (QAction* top : bar->actions()) {
        if (!top->isVisible() || !top->menu()) continue;
        bar->setActiveAction(top);
        return;
    }
}

bool MainWindow::menuMnemonic(QMenu* menu, QKeyEvent* key) {
    // A letter in an open menu runs the item it marks, without Alt, as in Windows (where Qt
    // does it already; macOS's menus have no marked letters otherwise).
    if (key->modifiers() & ~(Qt::ShiftModifier | Qt::KeypadModifier)) return false;
    const QString typed = key->text().toLower();
    if (typed.size() != 1 || !typed.at(0).isLetterOrNumber()) return false;
    for (QAction* action : menu->actions()) {
        if (action->isSeparator() || !action->isVisible() || !action->isEnabled()) continue;
        const QString text = action->text();
        const qsizetype amp = text.indexOf(u'&');
        if (amp < 0 || amp + 1 >= text.size() || text.at(amp + 1).toLower() != typed.at(0)) continue;
        if (action->menu()) {
            menu->setActiveAction(action);
            QKeyEvent right(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier);
            QCoreApplication::sendEvent(menu, &right);  // opens the submenu
        } else {
            menu->setActiveAction(action);
            QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
            QCoreApplication::sendEvent(menu, &enter);
        }
        return true;
    }
    return false;
}

void MainWindow::showCommandPalette() {
    if (!palette_) {
        palette_ = new QuickPanel(this);
        connect(palette_, &QuickPanel::accepted, this, [this](int id) {
            QAction* action = id >= 0 && id < paletteActions_.size() ? paletteActions_[id].data() : nullptr;
            if (!action || !action->isEnabled()) return;
            const QString text = action->property("paletteText").toString();
            recentCommands_.removeAll(text);
            recentCommands_.prepend(text);
            if (recentCommands_.size() > 20) recentCommands_.removeLast();
            emit recentChanged();
            action->trigger();
        });
    }
    // Every enabled item of every menu, as "Menu: Item", with its key.
    QList<QuickPanel::Item> items;
    paletteActions_.clear();
    std::function<void(QMenu*)> collect = [&](QMenu* menu) {
        const QString category = menu->title().remove(u'&');
        emit menu->aboutToShow();  // menus that fill themselves when opened (Language…)
        for (QAction* action : menu->actions()) {
            if (action->isSeparator() || !action->isVisible() || !action->isEnabled()) continue;
            if (action->menu()) {
                collect(action->menu());
                continue;
            }
            if (action == commands_.action(QStringLiteral("show_command_palette"))) continue;
            QString name = action->text().remove(u'&');
            if (name.endsWith(u'…')) name.chop(1);
            const QString text = category + QStringLiteral(": ") + name;
            action->setProperty("paletteText", text);
            const qsizetype recent = recentCommands_.indexOf(text);
            items.append({text, action->shortcut().toString(QKeySequence::NativeText), int(paletteActions_.size()),
                          recent < 0 ? 0 : int(recentCommands_.size() - recent), int(category.size() + 2)});
            paletteActions_.append(action);
        }
    };
    for (QAction* top : menuBar()->actions())
        if (top->menu()) collect(top->menu());
    palette_->open(items, tr("Command"));
}

void MainWindow::showGotoAnything() {
    if (!goto_) {
        goto_ = new QuickPanel(this);
        goto_->setLineSuffix(true);
        connect(goto_, &QuickPanel::accepted, this, &MainWindow::acceptGotoAnything);
        // The folder's listing can arrive, or change, while it is open.
        connect(indexer_, &plumacode::FileIndexer::filesChanged, goto_, [this] {
            if (goto_->isOpen()) goto_->setItems(gotoItems());
        });
    }
    if (!folder_.isEmpty() && !indexer_->isScanning()) indexer_->refresh();  // files may have come or gone
    goto_->open(gotoItems(), folder_.isEmpty()
                                 ? tr("Open file (name:line)")
                                 : tr("File in %1 (name:line)").arg(plumacode::paths::fileName(folder_)));
}

QList<QuickPanel::Item> MainWindow::gotoItems() {
    QList<QuickPanel::Item> items;
    gotoPaths_.clear();
    const QString home = QDir::homePath();
    auto nameStart = [](const QString& text) {
        return int(std::max(text.lastIndexOf(u'/'), text.lastIndexOf(u'\\')) + 1);
    };
    // The open documents first: inside the folder by their path in it, else by their full path.
    QSet<QString> open;
    const QList<DocumentTab*> docs = documents();
    int recent = int(docs.size());
    for (DocumentTab* tab : docs) {
        --recent;
        if (tab->isUntitled()) continue;
        const QString path = tab->path();
        open.insert(path);
        QString text;
        if (!folder_.isEmpty() && path.startsWith(folder_ + u'/')) text = path.mid(folder_.size() + 1);
        else if (path.startsWith(home + u'/')) text = QStringLiteral("~") + QDir::toNativeSeparators(path.mid(home.size()));
        else text = QDir::toNativeSeparators(path);
        items.append({text, tr("open"), int(gotoPaths_.size()), recent + 1, nameStart(text)});
        gotoPaths_.append(path);
    }
    gotoFiles_ = folder_.isEmpty() ? QStringList() : indexer_->files();
    items.reserve(items.size() + gotoFiles_.size());
    for (qsizetype i = 0; i < gotoFiles_.size(); ++i) {
        const QString& file = gotoFiles_[i];
        if (!open.isEmpty() && open.contains(folder_ + u'/' + file)) continue;
        items.append({file, QString(), int(gotoPaths_.size() + i), 0, nameStart(file)});
    }
    return items;
}

void MainWindow::acceptGotoAnything(int id) {
    // "name:line:column"
    const QStringList parts = goto_->field()->text().split(u':');
    const int line = parts.size() > 1 ? parts[1].trimmed().toInt() : 0;
    const int column = parts.size() > 2 ? parts[2].trimmed().toInt() : 0;
    DocumentTab* tab = nullptr;
    if (goto_->query().trimmed().isEmpty() && line > 0) {
        tab = currentDocument();  // ":42"
    } else if (id >= 0) {
        const QString path = id < gotoPaths_.size() ? gotoPaths_[id]
                             : id - gotoPaths_.size() < gotoFiles_.size() ? folder_ + u'/' + gotoFiles_[id - gotoPaths_.size()]
                                                                           : QString();
        if (path.isEmpty() || !openFile(path)) return;
        tab = currentDocument();
    }
    if (!tab || line <= 0) return;
    auto go = [tab, line, column] {
        if (TextTarget* target = tab->textTarget()) target->goToLine(line, std::max(column, 1));
    };
    if (tab->isLoading()) {
        connect(tab, &DocumentTab::loadFinished, this, [go](bool ok) {
            if (ok) go();
        }, Qt::SingleShotConnection);
    } else {
        go();
    }
    tab->setFocus();
}

// C-02: the keys of every command, from the default bindings and the user's.
void MainWindow::applyKeymap() {
    // TK-01: a task's keys win over the editor's own while its folder is open.
    Keymap keymap = settings_->keymap();
    QList<Keymap::Binding> taskKeys;
    for (const tasks::Task& task : std::as_const(tasks_))
        if (!task.keys.isEmpty()) taskKeys.append({task.keys, QString(), 0});
    keymap.add(taskKeys);
    commands_.applyKeymap(keymap);
    for (QAction* action : std::as_const(taskActions_)) {
        const qsizetype at = taskActions_.indexOf(action);
        action->setShortcut(at < tasks_.size() ? tasks_[at].keys : QKeySequence());
    }
    applyTerminalKeys();
    updateFunctionKeys();  // the keys may have changed
    showSettingsProblems();
}

QTabWidget* MainWindow::createGroup() {
    // TT-01: names never cut short; the tabs that do not fit, in a panel at the end of the bar.
    auto* group = new TabGroup;
    group->setDocumentMode(true);
    group->setTabsClosable(true);
    group->setMovable(true);
    styleGroup(group);
    group->tabBar()->installEventFilter(this);  // a click makes it current; a middle click closes a tab
    // B-20: the find bar floats over the current group's documents: it follows them.
    if (QWidget* pages = group->findChild<QStackedWidget*>(QString(), Qt::FindDirectChildrenOnly))
        pages->installEventFilter(new GeometryWatcher(group, [this, group] {
            if (group == tabs_) placeFindBar();
        }));
    connect(group, &QTabWidget::tabCloseRequested, this, [this, group](int index) {
        if (closeTerminalTab(group->widget(index))) return;
        closeTab(qobject_cast<DocumentTab*>(group->widget(index)));
    });
    connect(group, &QTabWidget::currentChanged, this, [this, group] {
        if (group == tabs_) currentChanged();
    });
    connect(group, &TabGroup::emptyDoubleClicked, this, [this, group] {
        tabs_ = group;
        newDocument();
    });
    return group;
}

QTabWidget* MainWindow::groupOf(const DocumentTab* tab) const {
    for (QWidget* w = tab ? tab->parentWidget() : nullptr; w; w = w->parentWidget())
        if (auto* group = qobject_cast<QTabWidget*>(w)) return group->indexOf(const_cast<DocumentTab*>(tab)) >= 0 ? group : nullptr;
    return nullptr;
}

int MainWindow::activeGroup() const {
    return int(grid_->groups().indexOf(tabs_));
}

void MainWindow::setActiveGroup(QTabWidget* group) {
    if (!group || group == tabs_) return;
    if (grid_->maximized() && grid_->maximized() != group) grid_->setMaximized(nullptr);
    recentGroups_.removeAll(tabs_);
    recentGroups_.prepend(tabs_);
    tabs_ = group;
    currentChanged();
}

void MainWindow::showTab(DocumentTab* tab) {
    QTabWidget* group = groupOf(tab);
    if (!group) return;
    group->setCurrentWidget(tab);
    setActiveGroup(group);
    // A file opened into the empty tab that was already current: no tab change to hide the
    // start screen (opened from Finder or `open -a` once it shows).
    leaveStartScreenIfOpen();
}

void MainWindow::leaveStartScreenIfOpen() {
    // WS-10: the start screen goes once something is open.
    if (!startScreen_ || startScreen_->isHidden()) return;
    const QList<DocumentTab*> docs = documents();
    if (!folder_.isEmpty() || docs.size() > 1 || (docs.size() == 1 && !docs.first()->isPristine())) hideStartScreen();
}

void MainWindow::applyLayout(const QJsonObject& tree) {
    if (!GroupGrid::isValid(tree)) return;
    const QList<QTabWidget*> existing = grid_->groups();
    QList<QTabWidget*> left;
    grid_->restore(tree, [&](int n) { return n < existing.size() ? existing[n] : createGroup(); }, &left);
    const QList<QTabWidget*> now = grid_->groups();
    QTabWidget* last = now.last();
    for (QTabWidget* group : left) {
        // Its tabs go after the last group's, which keeps its current tab.
        QWidget* lastCurrent = last->currentWidget();
        const bool wasActive = group == tabs_;
        QWidget* current = group->currentWidget();
        while (group->count() > 0) {
            QWidget* page = group->widget(0);
            const QString text = group->tabText(0);
            group->removeTab(0);
            last->addTab(page, text);
        }
        if (wasActive && current) {
            last->setCurrentWidget(current);
            tabs_ = last;
        } else if (lastCurrent) {
            last->setCurrentWidget(lastCurrent);
        }
        group->deleteLater();
    }
    if (!now.contains(tabs_)) tabs_ = last;
    updateTabTitles();
    currentChanged();
}

void MainWindow::splitGroup(Side side) {
    QTabWidget* from = tabs_;
    DocumentTab* tab = currentDocument();  // before splitting: moving widgets moves the focus
    QTabWidget* added = createGroup();
    grid_->split(from, added, side);
    // G-03: the new group shows the document too. A document in the Markdown view cannot be
    // shown twice: it moves, if its group keeps others.
    if (tab && tab->document()->canHaveViews()) {
        DocumentTab* view = addTab(added, tab->document());
        view->editor()->restoreViewState(tab->editor()->viewState());
        showTab(view);
        view->setFocus();
        updateTabTitles();
    } else if (tab && from->count() > 1) {
        moveTab(tab, added);
    } else {
        setActiveGroup(added);
        added->setFocus();
        updateTitle();
    }
}

void MainWindow::focusGroup(int index) {
    QTabWidget* group = grid_->groups().value(index);
    if (!group) return;
    setActiveGroup(group);
    if (DocumentTab* tab = currentDocument()) tab->setFocus();
    else group->setFocus();
}

void MainWindow::focusSide(Side side) {
    if (QTabWidget* group = grid_->neighbour(tabs_, side)) focusGroup(int(grid_->groups().indexOf(group)));
}

void MainWindow::moveTab(DocumentTab* tab, QTabWidget* to) {
    QTabWidget* from = groupOf(tab);
    if (!from || !to || from == to) return;
    // G-03: a group shows a document once. Moving one there shows the tab it already has.
    for (int i = 0; i < to->count(); ++i) {
        auto* other = qobject_cast<DocumentTab*>(to->widget(i));
        if (!other || other->document() != tab->document() || other->isPreview() || tab->isPreview()) continue;
        if (tab->isView()) {
            discardTab(tab);
            showTab(other);
            other->setFocus();
            return;
        }
        // A view of the document that moves there: the document takes its place.
        to->removeTab(i);
        other->detachView();
        other->deleteLater();
        to->setCurrentIndex(i - 1);
        break;
    }
    const QString text = from->tabText(from->indexOf(tab));
    from->removeTab(from->indexOf(tab));
    to->insertTab(to->currentIndex() + 1, tab, text);
    showTab(tab);
    tab->setFocus();
    removeIfEmpty(from);
    updateTabTitles();
}

void MainWindow::moveToGroup(DocumentTab* tab, int index) {
    if (!tab || index < 0 || index > 8) return;
    QList<QTabWidget*> groups = grid_->groups();
    if (index >= groups.size()) {
        QTabWidget* from = groupOf(tab);
        if (from && from->count() == 1 && groups.last() == from) return;  // it would only move along
        QTabWidget* added = createGroup();
        grid_->split(groups.last(), added, Side::Right);
        moveTab(tab, added);
        return;
    }
    moveTab(tab, groups[index]);
}

void MainWindow::moveToSide(DocumentTab* tab, Side side) {
    QTabWidget* from = groupOf(tab);
    if (!from) return;
    QTabWidget* to = grid_->neighbour(from, side);
    if (!to) {
        if (from->count() == 1) return;  // alone in its group, at that edge already
        to = createGroup();
        grid_->split(from, to, side);
    }
    moveTab(tab, to);
}

void MainWindow::removeIfEmpty(QTabWidget* group) {
    if (!group || group->count() > 0 || grid_->count() <= 1) return;
    // The group used before it becomes current, as in VS Code.
    recentGroups_.removeAll(group);
    recentGroups_.removeAll(nullptr);
    grid_->remove(group);
    QTabWidget* next = nullptr;
    for (const QPointer<QTabWidget>& g : std::as_const(recentGroups_))
        if (g && grid_->groups().contains(g.data())) {
            next = g;
            break;
        }
    group->deleteLater();
    if (group == tabs_) {
        tabs_ = next ? next : grid_->groups().first();
        currentChanged();
        if (DocumentTab* tab = currentDocument()) tab->setFocus();
    }
    markActiveGroup();
}

bool MainWindow::closeGroup(QTabWidget* group) {
    if (!group) return false;
    QList<DocumentTab*> tabs;
    for (int i = 0; i < group->count(); ++i)
        if (auto* tab = qobject_cast<DocumentTab*>(group->widget(i))) tabs.append(tab);
    for (DocumentTab* tab : tabs)
        if (!confirmClose(tab)) return false;
    if (tabs.isEmpty()) {
        removeIfEmpty(group);
        return true;
    }
    for (DocumentTab* tab : tabs) discardTab(tab);
    return true;
}

void MainWindow::dragTab(DocumentTab* tab) {
    QTabWidget* group = groupOf(tab);
    if (!group) return;
    const QByteArray source = QByteArray::number(quintptr(this));
    QWidget* grid = grid_->widget();
    auto* overlay = new TabDropOverlay(
        grid->parentWidget()->parentWidget(), source, [this](const QPoint& pos) { return grid_->dropAt(pos); },
        [this](const GroupGrid::Drop& drop) { return grid_->dropArea(drop); },
        [this, tab = QPointer<DocumentTab>(tab)](const GroupGrid::Drop& drop, bool copy) {
            // After the drag: the drop must not change the widgets under the mouse while Qt is
            // still delivering it.
            QTimer::singleShot(0, this, [this, tab, drop, copy] {
                if (tab && grid_->groups().contains(drop.group)) dropTab(tab, drop, copy);
            });
        });
    overlay->setColour(QColor::fromRgb(theme_.ui.styled ? theme_.ui.highlight : 0x3874d8));
    // Over the grid exactly (the overlay's coordinates are the grid's).
    overlay->setGeometry(QRect(grid->mapTo(overlay->parentWidget(), QPoint(0, 0)), grid->size()));
    overlay->raise();
    overlay->QWidget::show();

    auto* mime = new QMimeData;
    mime->setData(kTabMime, source);
    mime->setData(kTabMime + QStringLiteral("-tab"), QByteArray::number(quintptr(tab)));
    auto* drag = new QDrag(this);
    drag->setMimeData(mime);
    QTabBar* bar = group->tabBar();
    const int index = group->indexOf(tab);
    if (index >= 0) drag->setPixmap(bar->grab(bar->tabRect(index)));
    const Qt::DropAction done = drag->exec(Qt::MoveAction | Qt::CopyAction, Qt::MoveAction);
    overlay->deleteLater();
    // WS-11: let go outside every window of PlumaCode, the tab goes to a new window.
    if (done == Qt::IgnoreAction && !QApplication::widgetAt(QCursor::pos()) && manager_) {
        const QPointer<DocumentTab> moving(tab);
        QTimer::singleShot(0, this, [this, moving] {
            if (moving) moveToWindow(moving, nullptr);
        });
    }
}

void MainWindow::dropTab(DocumentTab* tab, const GroupGrid::Drop& drop, bool copy) {
    QTabWidget* from = groupOf(tab);
    if (!from || !drop.group) return;
    const bool asView = copy && tab->document()->canHaveViews();
    QTabWidget* to = drop.group;
    if (drop.side) {
        if (!asView && to == from && from->count() == 1) return;  // it would only move along
        QTabWidget* added = createGroup();
        grid_->split(to, added, *drop.side);
        to = added;
    } else if (to == from) {
        return;
    }
    if (!asView) {
        moveTab(tab, to);
        return;
    }
    // Another view of the document, unless the group shows it already.
    for (int i = 0; i < to->count(); ++i) {
        auto* other = qobject_cast<DocumentTab*>(to->widget(i));
        if (other && other->document() == tab->document()) {
            showTab(other);
            other->setFocus();
            return;
        }
    }
    DocumentTab* view = addTab(to, tab->document());
    view->editor()->restoreViewState(tab->editor()->viewState());
    showTab(view);
    view->setFocus();
    updateTabTitles();
}

void MainWindow::toggleMaximizedGroup() {
    grid_->setMaximized(grid_->maximized() ? nullptr : tabs_);
    // G-06: Esc in the documents shows the other groups again. Only while maximized, and only
    // in the grid: the find bars below it keep their Esc.
    if (!restoreGroups_) {
        restoreGroups_ = new QShortcut(QKeySequence(Qt::Key_Escape), grid_->widget(), [this] {
            if (grid_->maximized()) toggleMaximizedGroup();
        });
        restoreGroups_->setContext(Qt::WidgetWithChildrenShortcut);
    }
    restoreGroups_->setEnabled(grid_->maximized() != nullptr);
}

DocumentTab* MainWindow::addTab(QTabWidget* group, DocumentTab* viewOf, bool preview) {
    if (!group) group = tabs_;
    DocumentTab* tab = preview  ? DocumentTab::previewOf(viewOf, group)
                       : viewOf ? DocumentTab::viewOf(viewOf, group)
                                : new DocumentTab(group);
    if (!tab) return nullptr;
    tab->applySettings(settings_->settings(), theme_, zoom_);
    tab->setWordWrap(wordWrap());
    tab->editor()->setWhitespaceMode(whitespaceMode());
    tab->setMarkdownDark(markdownDark_);
    tab->setHexInspectorVisible(hexInspector());
    tab->setHexDisplay(hexDisplay());
    tab->viewport()->installEventFilter(this);  // file drops on the editor open the files
    tab->viewport()->setProperty("plumaFiltered", true);
    // Zooming one editor with the mouse wheel zooms them all.
    connect(tab->editor(), &ScintillaEditBase::zoom, this, [this](int points) {
        if (points != zoom_) setZoom(points);
    });
    connect(tab, &DocumentTab::modifiedChanged, this, [this] {
        updateTabTitles();
        updateTitle();
    });
    connect(tab, &DocumentTab::formatChanged, this, [this, tab] {
        // C-05: the default settings are read-only, however they were opened.
        tab->setLocked(!tab->isUntitled() && tab->path() == QFileInfo(settings_->defaultsPath()).absoluteFilePath());
        updateTabTitles();  // the path may have changed (Save As)
        updateTitle();
        syncWatchedFiles();
        // The document may have moved between the code editor and the Markdown view.
        if (QWidget* view = tab->viewport(); view && !view->property("plumaFiltered").toBool()) {
            view->installEventFilter(this);
            view->setProperty("plumaFiltered", true);
        }
        if (tab == currentDocument()) {
            if (findBar_) findBar_->setTarget(tab->textTarget());
            if (goToLineBar_) goToLineBar_->setTarget(tab->textTarget());
            if (outline_ && !outline_->isHidden()) outlineTimer_->start();
        }
    });
    connect(tab, &DocumentTab::contentChanged, this, [this, tab] {
        if (tab == currentDocument() && outline_ && !outline_->isHidden()) outlineTimer_->start();
    });
    // DG-07, DG-14: why a document has no marks, or what git said, in the status bar.
    if (ChangeMarkers* changes = tab->changeMarkers(); changes && !viewOf) {
        connect(changes, &ChangeMarkers::updated, this, [this, tab, changes, shown = QString()]() mutable {
            if (changes->note() == shown) return;
            shown = changes->note();
            if (!shown.isEmpty() && currentDocument() && currentDocument()->document() == tab)
                statusBar_->showMessage(shown, 8000);
        });
    }
    // DG-05: a click on a change mark shows that change.
    connect(tab->editor(), &ScintillaEditBase::marginClicked, this,
            [this, tab](Scintilla::Position position, Scintilla::KeyMod, int margin) {
                if (margin != 1 && margin != EditorView::kPullCommentMargin) return;
                showTab(tab);
                tab->editor()->send(SCI_GOTOPOS, position);
                if (margin == 1) return showChange();
                showPullComments(int(tab->editor()->send(SCI_LINEFROMPOSITION, position)));
            });
    if (viewOf) {
        // G-03: what concerns the file is the document's; the view only shows it.
        group->insertTab(group->currentIndex() + 1, tab, tab->fileName());
        return tab;
    }
    connect(tab, &DocumentTab::linkActivated, this, [this, tab](const QString& url) { openLink(tab, url); });
    connect(tab, &DocumentTab::formatChanged, this, [this, tab] {
        if (hexAction_ && tab == currentDocument()) hexAction_->setChecked(tab->isHexView());  // HX-09
        if (largeViewAction_ && tab == currentDocument()) largeViewAction_->setChecked(tab->isLargeView());
        if (tab == currentDocument())
            for (QAction* action : std::as_const(hexActions_)) action->setEnabled(tab->isHexView());
    });
    connect(tab, &DocumentTab::remoteImagesAlwaysRequested, this, &MainWindow::alwaysLoadRemoteImages);
    // PDF-01: text from a PDF's side panel (its page as Markdown or JSON, its XMP) in a new tab.
    connect(tab, &DocumentTab::openTextRequested, this, [this, tab](const QString& text, const QString& suffix) {
        DocumentTab* doc = newDocument();
        doc->setUntitledName(tr("%1 (%2)").arg(QFileInfo(tab->path()).fileName(), suffix.toUpper()));
        doc->setLanguage(LanguageRegistry::forPath(QStringLiteral("x.") + suffix));
        doc->editor()->setContent(text.toUtf8());
        updateTabTitles();
    });
    connect(tab, &DocumentTab::tablesWrapByDefaultRequested, this, [this](bool on) {
        // TB-09: a setting, so every window's tables follow.
        QString error;
        if (!settings_->setValue({QStringLiteral("markdown"), QStringLiteral("wrapTables")}, on, &error))
            QMessageBox::warning(this, tr("Tables"), tr("The setting could not be saved: %1").arg(error));
    });
    connect(tab, &DocumentTab::markdownAppearanceToggleRequested, this, &MainWindow::toggleMarkdownAppearance);
    connect(tab, &DocumentTab::saveFinished, this, [this](const QString& path, const plumacode::FileResult& result) {
        // TK-03: a server's tasks file is not watched: read again when saved here.
        if (result.ok() && !folder_.isEmpty() && plumacode::paths::isRemote(path) && path == tasks::pathFor(folder_)) loadTasks();
    });
    connect(tab, &DocumentTab::saveFinished, this, [this, tab](const QString& path, const plumacode::FileResult& result) {
        remoteSaveFinished(tab, path, result);
        if (tab == currentDocument()) chooseRepository();  // MR-02: saved under another name
    });
    connect(tab, &DocumentTab::loadFinished, this, [this, tab](bool ok, const QString& error) {
        if (ok) {
            syncWatchedFiles();
            // MR-02: a file from a server has its path once read.
            if (tab == currentDocument()) chooseRepository();
            return;
        }
        showError(tr("Open File"), tr("Cannot open %1:\n%2").arg(tab->fileName(), error));
        // A tab opened for this file goes away; one that had a document keeps it.
        if (tab->isPristine()) closeTab(tab);
        else updateTabTitles();
    });
    const int index = group->currentIndex() + 1;  // next to the current tab, as in Sublime
    group->insertTab(index, tab, tab->fileName());
    emit documentAdded(tab);
    return tab;
}

DocumentTab* MainWindow::newDocument() {
    DocumentTab* tab = addTab();
    tab->startNew();
    showTab(tab);
    tab->setFocus();
    updateTabTitles();
    return tab;
}

void MainWindow::updateTemplateFolders() {
    // HX-23: the hex editors' templates of their own: the user's, and the open folder's (as
    // with settings, not for a folder on a server). Read by HexEditor from the window.
    QStringList folders{settings_->folder() + QStringLiteral("/templates")};
    if (const QString workspace = settings_->workspacePath(); !workspace.isEmpty())
        folders << QFileInfo(workspace).absolutePath() + QStringLiteral("/templates");
    setProperty(HexEditor::kTemplateFoldersProperty, folders);
}

DocumentTab* MainWindow::openRecords(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        statusBar_->showMessage(tr("Could not read %1: %2").arg(path, file.errorString()), 5000);
        return nullptr;
    }
    const plumacode::records::ReadResult r = plumacode::records::read(file.read(qint64(1) << 30));
    if (!r.ok()) {
        QMessageBox::warning(this, tr("Open Intel HEX or S-Record"),
                             r.line > 0 ? tr("%1, line %2: %3").arg(QFileInfo(path).fileName()).arg(r.line).arg(r.error)
                                        : tr("%1: %2").arg(QFileInfo(path).fileName(), r.error));
        return nullptr;
    }
    const plumacode::records::Image& image = r.image;
    DocumentTab* tab = newDocument();
    tab->setUntitledName(tr("%1 (%2)").arg(QFileInfo(path).fileName(), plumacode::records::formatName(image.format)));
    tab->startNewHex(image.bytes);
    HexEditor* h = tab->hexEditor();
    h->view()->setBaseAddress(image.base);
    h->setRecordsSource(QFileInfo(path).absoluteFilePath(), image.format, image.start);
    updateTabTitles();
    const QString last = QString::number(image.base + quint64(image.bytes.size()) - 1, 16).toUpper();
    statusBar_->showMessage(tr("%1: from 0x%2 to 0x%3, in %n range(s); gaps filled with FF.", nullptr, int(image.ranges.size()))
                                .arg(plumacode::records::formatName(image.format), QString::number(image.base, 16).toUpper(), last),
                            8000);
    return tab;
}

DocumentTab* MainWindow::findTab(const QString& absolutePath) const {
    for (DocumentTab* tab : documents())
        if ((!tab->isUntitled() && tab->path() == absolutePath) || tab->loadingPath() == absolutePath) return tab;
    return nullptr;
}

bool MainWindow::openFile(const QString& path) {
    if (const auto wsl = plumacode::remote::fromWslShare(path)) return openFile(*wsl);  // R-30
    if (plumacode::paths::isRemote(path)) return openRemoteFile(plumacode::paths::absolute(path));
    const QFileInfo info(path);
    const QString absolute = info.absoluteFilePath();
    if (DocumentTab* open = findTab(absolute)) {
        showTab(open);
        open->setFocus();
        addRecentFile(absolute);
        return true;
    }
    if (info.isDir()) {
        showError(tr("Open File"), tr("%1 is a folder.").arg(QDir::toNativeSeparators(absolute)));
        return false;
    }

    // JS-04: a text file that would take most of the memory: the large file view (JS-05) or the
    // hex editor read it as shown.
    bool inHex = false, inLarge = false;
    constexpr qint64 kLargeFile = qint64(64) << 20;
    if (info.exists() && info.size() >= kLargeFile) {
        const qint64 needed = DocumentTab::editorMemoryFor(absolute);
        const qint64 memory = physicalMemory();
        if (memory > 0 && needed > memory / 10 * 6) {
            switch (askToOpenHuge(absolute, info.size(), needed, memory)) {
            case HugeFileAnswer::Cancel: return false;
            case HugeFileAnswer::Large: inLarge = true; break;
            case HugeFileAnswer::Hex: inHex = true; break;
            case HugeFileAnswer::Open: break;
            }
        }
    }

    // An untitled, untouched tab is replaced instead of left behind.
    DocumentTab* current = currentDocument();
    DocumentTab* tab = current && current->isPristine() ? current : nullptr;
    const bool created = tab == nullptr;
    if (created) tab = addTab();

    bool ok = true;
    if (!info.exists()) {
        tab->startNew(absolute);
    } else {
        QString error;
        const DocumentTab::LoadResult result =
            inLarge ? tab->loadInLargeView(absolute, &error)
            : inHex ? tab->loadInHex(absolute, &error)
                    : tab->load(absolute, &error);  // HX-02: binaries in hex
        if (result != DocumentTab::LoadResult::Ok && result != DocumentTab::LoadResult::Loading) {
            showError(tr("Open File"), tr("Cannot open %1:\n%2").arg(QDir::toNativeSeparators(absolute), error));
            ok = false;
        }
    }
    if (!ok) {
        if (created) {
            groupOf(tab)->removeTab(groupOf(tab)->indexOf(tab));
            tab->deleteLater();
        }
        return false;
    }
    applyRememberedMarkdownMode(tab);
    showTab(tab);
    tab->setFocus();
    updateTabTitles();
    updateTitle();
    addRecentFile(absolute);
    return true;
}

// Phase 7: a file on a server loads in the background; problems come with loadFinished() and
// loadFinished(), as addTab() handles them. A file that is not there starts a new document.
bool MainWindow::openRemoteFile(const QString& absolute) {
    connectionFor(absolute);
    if (DocumentTab* open = findTab(absolute)) {
        showTab(open);
        open->setFocus();
        addRecentFile(absolute);
        return true;
    }
    DocumentTab* current = currentDocument();
    DocumentTab* tab = current && current->isPristine() ? current : addTab();
    tab->load(absolute);
    applyRememberedMarkdownMode(tab);
    showTab(tab);
    tab->setFocus();
    updateTabTitles();
    updateTitle();
    addRecentFile(absolute);
    return true;
}

// R-21, R-22: a path on a server may be a folder or a file; the server says which.
void MainWindow::openRemote(const QString& path) {
    const QString absolute = plumacode::paths::absolute(path);
    plumacode::remote::Connection* connection = connectionFor(absolute);
    plumacode::FileSystem::forPath(absolute)->stat(
        absolute, this, [this, absolute, connection](plumacode::FileInfo info, plumacode::FileResult result) {
            if (!result.ok()) {
                showError(tr("Open"), tr("Cannot open %1:\n%2")
                                          .arg(plumacode::paths::display(absolute),
                                               connection->error().isEmpty() ? result.message : connection->error()));
                return;
            }
            if (info.isDir) openFolder(absolute);
            else openRemoteFile(absolute);  // a missing file starts a new document
        });
}

void MainWindow::openFiles(const QStringList& paths) {
    for (const QString& path : paths) {
        if (plumacode::paths::isRemote(path)) {
            openRemote(path);
            continue;
        }
        if (QFileInfo(path).isDir()) openFolder(path);  // `plumacode .`, a folder dropped on the window
        else openFile(path);
    }
}

bool MainWindow::newFileIn(const QString& dir) {
    const QFileInfo folder(dir);
    if (!folder.isDir()) {
        showError(tr("New File"), tr("%1 is not a folder.").arg(QDir::toNativeSeparators(dir)));
        return false;
    }
    if (!folder.isWritable()) {
        showError(tr("New File"), tr("You do not have permission to create files in “%1”.")
                                      .arg(QDir::toNativeSeparators(folder.absoluteFilePath())));
        return false;
    }
    const QString path = askNewFile(folder.absoluteFilePath());
    return !path.isEmpty() && openFile(path);
}

bool MainWindow::save(DocumentTab* tab) {
    return tab->isUntitled() ? saveAs(tab) : writeTo(tab, tab->path());
}

bool MainWindow::saveAs(DocumentTab* tab) {
    const QString path = askSavePath(tab);
    if (path.isEmpty()) return false;
    if (DocumentTab* other = findTab(plumacode::paths::absolute(path)); other && other != tab) {
        showError(tr("Save As"), tr("%1 is open in another tab.").arg(plumacode::paths::display(path)));
        return false;
    }
    return writeTo(tab, path);
}

bool MainWindow::saveAll() {
    for (DocumentTab* tab : documents()) {
        if (!tab->isModified() || tab->isLoading()) continue;
        showTab(tab);  // so that a dialog shows which file it is about
        if (!save(tab)) return false;
    }
    return true;
}

bool MainWindow::writeTo(DocumentTab* tab, const QString& path) {
    QString error;
    DocumentTab::SaveResult result = tab->save(path, &error);
    if (result == DocumentTab::SaveResult::Unencodable) {
        if (!askSaveAsUtf8(tab, error)) return false;
        tab->setEncoding(plumacode::Encoding::Utf8);
        result = tab->save(path, &error);
    }
    if (result == DocumentTab::SaveResult::Saving) return true;  // remoteSaveFinished() follows
    if (result != DocumentTab::SaveResult::Ok) {
        showError(tr("Save"), tr("Cannot save %1:\n%2").arg(QDir::toNativeSeparators(path), error));
        return false;
    }
    addRecentFile(QFileInfo(path).absoluteFilePath());
    refreshIndexFor(QFileInfo(path).absoluteFilePath());
    // Saving the settings (or the theme they use) applies them now, without waiting for the
    // file watcher.
    if (QFileInfo(path).absolutePath() == QFileInfo(settings_->path()).absolutePath()) {
        settings_->reload();
        showSettingsProblems();
    }
    return true;
}

bool MainWindow::reopen(DocumentTab* tab, plumacode::Encoding encoding) {
    if (tab->isUntitled()) return false;
    if (tab->isModified()) {
        showTab(tab);
        if (askToSave(tab) != Answer::Discard) return false;  // reopening throws the changes away
    }
    QString error;
    const DocumentTab::LoadResult result = tab->load(tab->path(), &error, true, encoding);
    if (result != DocumentTab::LoadResult::Ok && result != DocumentTab::LoadResult::Loading) {
        showError(tr("Reopen with Encoding"), error);
        return false;
    }
    return true;
}

void MainWindow::remoteSaveFinished(DocumentTab* tab, const QString& path, const plumacode::FileResult& result) {
    using plumacode::FileResult;
    if (result.ok()) {
        tab->infoBar()->hide();
        addRecentFile(path);
        refreshIndexFor(path);
        return;
    }
    const QString name = plumacode::paths::fileName(path);
    // Save As onto a file that is there already.
    if (result.code == FileResult::Conflict && tab->path() != path) {
        tab->infoBar()->showMessage(tr("%1 already exists on the server.").arg(plumacode::paths::display(path)),
                                    {{tr("Replace It"), [tab, path] { tab->save(path, nullptr, true); }},
                                     {tr("Cancel"), nullptr}});
        return;
    }
    // R-14: never overwrite what someone else saved there without asking.
    if (result.code == FileResult::Conflict) {
        tab->infoBar()->showMessage(tr("%1 changed on the server since you opened it. Your changes are not saved yet.").arg(name),
                                    {{tr("Overwrite"), [tab, path] { tab->save(path, nullptr, true); }},
                                     {tr("Reload"), [tab] { tab->reload(); }},
                                     {tr("Keep Editing"), nullptr}});
        return;
    }
    // R-16: without a connection, the changes stay here (and in the recovery files), and the
    // document is saved when the connection is back, still checking that the file there did
    // not change meanwhile.
    if (result.code == FileResult::Disconnected) {
        const std::optional<plumacode::remote::RemotePath> remote = plumacode::remote::parse(path);
        if (!remote) return;
        plumacode::remote::Connection* connection = plumacode::remote::Connection::to(remote->destination);
        tab->infoBar()->showMessage(tr("Not connected to %1: %2 will be saved when the connection is back. Your changes are "
                                       "kept here.")
                                        .arg(remote->destination, name),
                                    {{tr("Reconnect"), [connection] { connection->open(); }}, {tr("OK"), nullptr}});
        connect(connection, &plumacode::remote::Connection::connected, tab, [this, tab, path] {
            if (tab->path() == path || tab->isUntitled()) {
                if (tab->isModified() && !tab->isSaving()) writeTo(tab, path);
            }
        }, Qt::SingleShotConnection);
        return;
    }
    tab->infoBar()->showMessage(tr("Cannot save %1: %2 Your changes are kept here.").arg(name, result.message),
                                {{tr("Try Again"), [this, tab] { save(tab); }}, {tr("OK"), nullptr}});
}

void MainWindow::restoreDocuments(const QList<RecoveredDocument>& recovered) {
    for (const RecoveredDocument& doc : recovered) {
        DocumentTab* current = currentDocument();
        // The file may be open already (from the session): the recovered text replaces it.
        DocumentTab* open = doc.path.isEmpty() ? nullptr : findTab(plumacode::paths::absolute(doc.path));
        DocumentTab* tab = open ? open : current && current->isPristine() ? current : addTab();
        tab->restore(doc.path, doc.format, doc.language, doc.text, doc.stamp, doc.hex);
        tab->infoBar()->showMessage(tr("Unsaved changes recovered after PlumaCode closed unexpectedly."),
                                    {{tr("OK"), nullptr}});
        showTab(tab);
        checkDisk(tab);  // the file may have changed since
    }
    updateTabTitles();
    updateTitle();
}

plumacode::FileWatcher* MainWindow::watcherFor(plumacode::FileSystem* fileSystem) {
    plumacode::FileWatcher*& watcher = watchers_[fileSystem];
    if (!watcher) {
        watcher = fileSystem->createWatcher(this);
        connect(watcher, &plumacode::FileWatcher::fileChanged, this, [this](const QString& path) {
            pendingDiskChecks_.insert(path);
            diskCheckTimer_->start();
        });
    }
    return watcher;
}

void MainWindow::syncWatchedFiles() {
    QHash<plumacode::FileSystem*, QStringList> wanted;
    for (plumacode::FileSystem* fs : watchers_.keys()) wanted[fs];  // the ones with nothing left
    for (DocumentTab* tab : documents()) {
        if (tab->isUntitled()) continue;
        const bool remote = plumacode::paths::isRemote(tab->path());
        // A server's file is watched even before it exists: the agent tells when it appears.
        if (remote || QFileInfo::exists(tab->path())) wanted[plumacode::FileSystem::forPath(tab->path())].append(tab->path());
    }
    for (auto it = wanted.cbegin(); it != wanted.cend(); ++it) watcherFor(it.key())->setFiles(it.value());
}

void MainWindow::checkAllDisks() {
    for (DocumentTab* tab : documents()) checkDisk(tab);
    syncWatchedFiles();
}

// F-05: an unmodified document follows its file; a modified one asks, without blocking.
void MainWindow::checkDisk(DocumentTab* tab) {
    if (tab->isLoading() || tab->isSaving()) return;
    if (!plumacode::paths::isRemote(tab->path())) {
        reactToDisk(tab, tab->checkDisk());
        return;
    }
    tab->checkDisk([this, tab = QPointer<DocumentTab>(tab)](DocumentTab::DiskState state) {
        if (tab) reactToDisk(tab, state);
    });
}

void MainWindow::reactToDisk(DocumentTab* tab, DocumentTab::DiskState state) {
    switch (state) {
    case DocumentTab::DiskState::Unchanged:
        if (tab->isMissingOnDisk()) {  // it came back (another editor's save, or an undo)
            tab->setMissingOnDisk(false);
            tab->acknowledgeDisk();
        }
        return;
    case DocumentTab::DiskState::Deleted:
        if (tab->isMissingOnDisk()) return;
        tab->setMissingOnDisk(true);
        tab->infoBar()->showMessage(tr("%1 was deleted from disk.").arg(tab->fileName()),
                                    {{tr("Save"), [this, tab] { save(tab); }},
                                     {tr("Close"), [this, tab] { discardTab(tab); }}});
        return;
    case DocumentTab::DiskState::Changed:
        break;
    }
    tab->setMissingOnDisk(false);
    if (!tab->isModified()) {
        QString error;
        const DocumentTab::LoadResult result = tab->reload(&error);
        if (result != DocumentTab::LoadResult::Ok && result != DocumentTab::LoadResult::Loading) {
            tab->acknowledgeDisk();  // do not try again until the next change
            tab->infoBar()->showMessage(tr("%1 changed on disk and could not be reloaded: %2").arg(tab->fileName(), error),
                                        {{tr("OK"), nullptr}});
        }
        return;
    }
    tab->acknowledgeDisk();  // asked once per change
    tab->infoBar()->showMessage(tr("%1 changed on disk, and it has unsaved changes here.").arg(tab->fileName()),
                                {{tr("Reload"), [tab] { tab->reload(); }}, {tr("Keep Mine"), nullptr}});
}

void MainWindow::discardTab(DocumentTab* tab) {
    QTabWidget* group = groupOf(tab);
    // G-13: a comparison it was in ends; the other side's tint goes.
    for (qsizetype i = comparisons_.size() - 1; i >= 0; --i) {
        const auto& [one, two] = comparisons_[i];
        if (one != tab && two != tab) continue;
        if (DocumentTab* partner = one == tab ? two.data() : one.data()) {
            partner->editor()->send(SCI_MARKERDELETEALL, EditorView::kCompareRemoved);
            partner->editor()->send(SCI_MARKERDELETEALL, EditorView::kCompareAdded);
        }
        comparisons_.removeAt(i);
    }
    if (!tab->isView()) {
        // G-10: its previews show nothing without it (when it goes for good).
        if (tab->views().isEmpty())
            for (DocumentTab* preview : tab->previews())
                if (QTabWidget* g = groupOf(preview)) {
                    g->removeTab(g->indexOf(preview));
                    preview->detachView();
                    preview->deleteLater();
                    if (g != group) removeIfEmpty(g);
                }
    }
    if (const QList<DocumentTab*> views = tab->views(); !views.isEmpty()) {
        // G-03: the document stays open in its other view; it takes that view's place.
        DocumentTab* view = views.first();
        QTabWidget* viewGroup = groupOf(view);
        const int index = viewGroup->indexOf(view);
        const bool wasCurrent = viewGroup->currentWidget() == view;
        const TextTarget::ViewState state = view->editor()->viewState();
        const QString text = viewGroup->tabText(index);
        group->removeTab(group->indexOf(tab));
        viewGroup->removeTab(index);
        view->detachView();
        view->deleteLater();
        viewGroup->insertTab(index, tab, text);
        tab->editor()->restoreViewState(state);
        if (wasCurrent) viewGroup->setCurrentWidget(tab);
        if (viewGroup == tabs_ && wasCurrent) tab->setFocus();
        removeIfEmpty(group);
        updateTabTitles();
        return;
    }
    if (!tab->isView()) rememberMarkdownMode(tab);
    group->removeTab(group->indexOf(tab));
    tab->detachView();
    tab->deleteLater();
    removeIfEmpty(group);  // G-07; the last group stays, empty, with the logo (TT-06)
    if (group == tabs_ && group->count() == 0) currentChanged();
}

bool MainWindow::confirmClose(DocumentTab* tab) {
    // A document shown in another view stays open: nothing is lost (G-03).
    if (!tab->isModified() || tab->isView() || !tab->views().isEmpty()) return true;
    showTab(tab);
    switch (askToSave(tab)) {
    case Answer::Save: return save(tab);
    case Answer::Discard: return true;
    case Answer::Cancel: return false;
    }
    return false;
}

bool MainWindow::closeTab(DocumentTab* tab) {
    if (!tab || !confirmClose(tab)) return false;
    discardTab(tab);
    return true;
}

DocumentTab* MainWindow::currentDocument() const {
    return tabs_ ? qobject_cast<DocumentTab*>(tabs_->currentWidget()) : nullptr;
}

QList<DocumentTab*> MainWindow::documents() const {
    QList<DocumentTab*> list;
    for (DocumentTab* tab : allTabs())
        if (!tab->isView()) list.append(tab);
    return list;
}

QList<DocumentTab*> MainWindow::allTabs() const {
    QList<DocumentTab*> list;
    for (QTabWidget* group : grid_->groups())
        for (int i = 0; i < group->count(); ++i)
            if (auto* tab = qobject_cast<DocumentTab*>(group->widget(i))) list.append(tab);
    return list;
}

FindBar* MainWindow::findBar() {
    if (!findBar_) {
        // B-20: over the document, at the top right of its group, as VS Code's find widget,
        // so that it is told apart from Find in Files at once.
        findBar_ = new FindBar(centralWidget());
        findBar_->setObjectName(QStringLiteral("findInDocument"));
        findBar_->setProperty("plain", !theme_.ui.styled);
        findBar_->installEventFilter(new GeometryWatcher(findBar_, [this] { placeFindBar(); }));
        DocumentTab* tab = currentDocument();
        findBar_->setTarget(tab ? tab->textTarget() : nullptr);
    }
    return findBar_;
}

void MainWindow::placeFindBar() {
    if (!findBar_ || findBar_->isHidden() || !tabs_ || placingFindBar_) return;
    const QScopedValueRollback<bool> placing(placingFindBar_, true);
    QWidget* pages = tabs_->findChild<QStackedWidget*>(QString(), Qt::FindDirectChildrenOnly);
    if (!pages) pages = tabs_;
    const QRect area(pages->mapTo(centralWidget(), QPoint(0, 0)), pages->size());
    // Clear of the vertical scroll bar, as wide as it needs within the group.
    const int scrollBar = style()->pixelMetric(QStyle::PM_ScrollBarExtent) + 6;
    const int width = std::max(120, std::min(area.width() - scrollBar - 8, std::max(440, findBar_->sizeHint().width())));
    const int height = findBar_->sizeHint().height();
    findBar_->setGeometry(area.right() - scrollBar - width, area.top() + 2, width, height);
    findBar_->raise();
}

GoToLineBar* MainWindow::goToLineBar() {
    if (!goToLineBar_) {
        goToLineBar_ = new GoToLineBar(this);
        central_->insertWidget(1, goToLineBar_);
        DocumentTab* tab = currentDocument();
        goToLineBar_->setTarget(tab ? tab->textTarget() : nullptr);
    }
    return goToLineBar_;
}

QWidget* MainWindow::editorViewport() const {
    DocumentTab* tab = currentDocument();
    return tab ? tab->viewport() : nullptr;
}

void MainWindow::markActiveGroup() {
    // G-14: with several groups, the style sheet frames the current one apart (activeBorder).
    const QList<QTabWidget*> groups = grid_->groups();
    for (QTabWidget* group : groups) {
        const bool active = group == tabs_ && groups.size() > 1 && zone_ == Zone::Editors;
        if (group->property("activeGroup").toBool() == active) continue;
        group->setProperty("activeGroup", active);
        // The frame is the pages' (`QTabWidget[activeGroup] > QStackedWidget`): they are
        // polished again too.
        for (QWidget* w : {static_cast<QWidget*>(group), static_cast<QWidget*>(group->findChild<QStackedWidget*>(QString(), Qt::FindDirectChildrenOnly))}) {
            if (!w) continue;
            w->style()->unpolish(w);
            w->style()->polish(w);
            w->update();
        }
    }
}

void MainWindow::currentChanged() {
    markActiveGroup();
    leaveStartScreenIfOpen();
    DocumentTab* tab = currentDocument();
    if (hexAction_) hexAction_->setChecked(tab && tab->isHexView());
    if (largeViewAction_) largeViewAction_->setChecked(tab && tab->isLargeView());
    for (QAction* action : std::as_const(hexActions_)) action->setEnabled(tab && tab->isHexView());
    if (tab) {
        checkDisk(tab);
        // RD-01: the order of use.
        recentTabs_.removeIf([tab](const QPointer<DocumentTab>& t) { return !t || t == tab; });
        recentTabs_.prepend(tab);
    }
    statusBar_->setDocument(tab);
    lineBlame_->setDocument(tab);
    pullComments_->setDocument(tab);
    chooseRepository();  // MR-02
    TextTarget* target = tab ? tab->textTarget() : nullptr;
    if (findBar_) {
        findBar_->setTarget(target);
        placeFindBar();  // over the current group
    }
    if (goToLineBar_) goToLineBar_->setTarget(target);
    if (outline_ && !outline_->isHidden()) refreshOutline();
    if (tab && !(findBar_ && findBar_->isVisible())) tab->setFocus();
    else if (!tab && tabs_ && tabs_->currentWidget()) tabs_->currentWidget()->setFocus();  // a terminal
    updateTitle();
}

// Tab titles: the file name, its folder when two open files share a name, and "●" when the
// document has unsaved changes.
void MainWindow::updateTabTitles() {
    QHash<QString, int> names;
    for (DocumentTab* tab : documents()) ++names[tab->fileName()];
    for (DocumentTab* tab : allTabs()) {  // a document's views have its title (G-03)
        QString title = tab->isPreview() ? tr("Preview: %1").arg(tab->fileName()) : tab->fileName();
        if (!tab->isUntitled() && names.value(title) > 1)
            title += QStringLiteral(" — ") + QFileInfo(tab->path()).dir().dirName();
        // NF-07: screen readers say "edited" rather than the dot.
        QString shown = tab->isModified() ? title + QStringLiteral(" ●") : title;
        QString spoken = tab->isModified() ? tr("%1, edited").arg(title) : title;
        // LV-03: the large file view, marked in the tab too.
        if (tab->isLargeView()) {
            shown = QStringLiteral("▤ ") + shown;
            spoken = tr("%1, large file view").arg(spoken);
        }
        tab->setAccessibleTitle(spoken);
        QTabWidget* group = groupOf(tab);
        const int index = group->indexOf(tab);
        if (group->tabText(index) != shown) group->setTabText(index, shown);
        if (group->tabBar()->accessibleTabName(index) != spoken) group->tabBar()->setAccessibleTabName(index, spoken);
        for (QTabBar::ButtonPosition side : {QTabBar::LeftSide, QTabBar::RightSide})
            if (QWidget* close = group->tabBar()->tabButton(index, side)) close->setAccessibleName(tr("Close %1").arg(title));
        group->setTabToolTip(index, tab->isUntitled() ? QString() : QDir::toNativeSeparators(tab->path()));
    }
}

void MainWindow::updateTitle() {
    DocumentTab* tab = currentDocument();
    if (!tab) {
        setWindowFilePath(QString());
        setWindowModified(false);
        setWindowTitle(folder_.isEmpty() ? QStringLiteral("PlumaCode")
                                         : plumacode::paths::fileName(folder_) + QStringLiteral(" — PlumaCode"));
        return;
    }
    // macOS shows the file's icon in the title bar; a server's file has none here.
    setWindowFilePath(plumacode::paths::isRemote(tab->path()) ? QString() : tab->path());
    setWindowModified(tab->isModified());
    QString folder = folder_.isEmpty() ? QString() : QStringLiteral(" — ") + plumacode::paths::fileName(folder_);
    // R-23: a window on a server says which.
    if (const auto remote = plumacode::remote::parse(folder_.isEmpty() ? tab->path() : folder_))
        folder += QStringLiteral(" [%1]").arg(remote->destination);
    setWindowTitle(tab->fileName() + QStringLiteral("[*]") + folder + QStringLiteral(" — PlumaCode"));
}

bool MainWindow::confirmCloseLarge() {
    for (DocumentTab* tab : documents())
        if (tab->isLargeView() && !tab->holdsLargeTextInMemory() && !confirmClose(tab)) return false;
    return true;
}

bool MainWindow::confirmCloseAll() {
    for (DocumentTab* tab : documents())
        if (!confirmClose(tab)) return false;
    return true;
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if (closingForQuit_ || acceptClose()) {
        event->accept();
        emit closed();
    } else {
        event->ignore();
    }
}

bool MainWindow::acceptClose() {
    if (closingForQuit_) return true;  // quitting: the window manager saved the session
    // U-06: another window stays open, so this one is not part of the next session: its
    // unsaved changes are asked about.
    if (manager_ && manager_->windows().size() > 1) {
        // WS-04, WS-06: a window with a folder keeps its state with the folder; with hot exit
        // also its unsaved changes, without asking.
        if (!folder_.isEmpty() && session_) {
            if (settings_->settings().hotExit) {
                if (!confirmCloseLarge()) return false;
                if (saveFolderState(true)) return true;
            }
            if (!confirmCloseAll()) return false;
            saveFolderState(false);
            return true;
        }
        return confirmCloseAll();
    }
    // F-06, hot exit: the session keeps the unsaved changes; nothing to ask.
    if (session_ && settings_->settings().hotExit) {
        if (!confirmCloseLarge()) return false;
        if (session_->save(this, true)) return true;
    }
    if (!confirmCloseAll()) return false;
    if (session_) session_->save(this, false);  // the open files, for next time
    return true;
}

QList<MainWindow::SessionTab> MainWindow::sessionTabs(bool withUnsaved, int* current) const {
    QList<SessionTab> list;
    if (current) *current = -1;
    const QList<QTabWidget*> groups = grid_->groups();
    // RD-05: the order of use, kept with the tabs.
    QList<DocumentTab*> used;
    for (const QPointer<DocumentTab>& tab : recentTabs_)
        if (tab && !used.contains(tab.data())) used.append(tab.data());
    for (DocumentTab* tab : allTabs()) {
        if (current && tab == currentDocument()) *current = int(list.size());  // if it is kept
        if (tab->isPristine()) continue;
        QTabWidget* group = groupOf(tab);
        const int groupIndex = int(groups.indexOf(group));
        const bool selected = group->currentWidget() == tab;
        if (tab->isView()) {
            // G-03: another view of a document; one without a file cannot be found again. A
            // preview (G-10) is not kept.
            if (tab->isUntitled() || tab->isLoading() || tab->isPreview()) continue;
            SessionTab s;
            s.doc.path = tab->path();
            s.isView = true;
            s.view = tab->editor()->viewState();
            s.group = groupIndex;
            s.selected = selected;
            s.used = int(used.indexOf(tab));
            list.append(s);
            continue;
        }
        // JS-05: the large file view's changes are not kept (its text is not read whole), unless
        // it holds that text in memory (JS-06: a minified text).
        const std::optional<QByteArray> inMemory = withUnsaved ? tab->largeTextInMemory() : std::nullopt;
        const bool modified = tab->isModified() && withUnsaved && (!tab->isLargeView() || inMemory);
        if (tab->isUntitled() && !modified) continue;
        if (tab->isLoading()) {
            // Still loading: its file, without a position.
            SessionTab s;
            s.doc.path = tab->loadingPath();
            s.group = groupIndex;
            s.selected = selected;
            s.used = int(used.indexOf(tab));
            list.append(s);
            continue;
        }
        SessionTab s;
        s.doc.path = tab->path();
        s.doc.format = tab->format();
        s.doc.language = tab->language().name;
        s.doc.stamp = tab->diskStamp();
        s.doc.hex = tab->isHexView();
        s.doc.large = tab->isLargeView();
        if (LargeTextView* l = tab->largeView()) s.view = {qsizetype(l->anchor()), qsizetype(l->caret()), qsizetype(l->top())};
        s.modified = modified;
        if (modified) s.doc.text = inMemory ? *inMemory : tab->content();
        if (tab->isMarkdownView()) s.markdownSource = tab->markdownSourceMode() ? 1 : 0;
        if (TextTarget* target = tab->textTarget()) s.view = target->viewState();
        if (withUnsaved) s.history = tab->history();  // UH-01: undo after the next start too
        if (HexEditor* h = tab->hexEditor()) {
            // HX-17: in hex, the caret's offset and the bookmarks.
            const HexView* v = h->view();
            const auto [start, end] = v->selection();
            s.view.caret = qsizetype(v->caret());
            s.view.anchor = v->hasSelection() ? qsizetype(v->caret() == start ? end - 1 : start) : qsizetype(v->caret());
            s.bookmarks = v->bookmarks();
            s.baseAddress = v->baseAddress();
            s.charTable = v->charTablePath();
        }
        s.group = groupIndex;
        s.selected = selected;
        s.used = int(used.indexOf(tab));
        list.append(s);
    }
    if (current && *current >= list.size()) *current = list.isEmpty() ? -1 : 0;  // it was not kept
    return list;
}

void MainWindow::restoreSession(const QList<SessionTab>& tabs, int current) {
    DocumentTab* before = currentDocument();
    const bool keepCurrent = !(documents().size() == 1 && before && before->isPristine());
    DocumentTab* chosen = nullptr;
    QList<DocumentTab*> selected;  // the current tab of each group
    const QList<QTabWidget*> groups = grid_->groups();
    QList<int> insertAt(groups.size(), 0);
    int placed = 0;
    QList<std::pair<DocumentTab*, qsizetype>> made;  // each tab and its place in `tabs`
    for (qsizetype i = 0; i < tabs.size(); ++i) {
        const SessionTab& s = tabs[i];
        if (s.isView) {
            made.append({nullptr, i});  // G-03: once its document is open
            continue;
        }
        const QString path = plumacode::paths::absolute(s.doc.path);
        DocumentTab* tab = path.isEmpty() ? nullptr : findTab(path);
        if (!tab) {
            // R-21: a server's file is asked for; if the server cannot be reached, its tab waits.
            const bool remote = connectionFor(path) != nullptr;
            if (!s.modified && !remote && !QFileInfo(path).isFile()) continue;  // gone since
            tab = addTab(groups[std::clamp(s.group, 0, int(groups.size()) - 1)]);
            if (s.modified) {
                tab->restore(path, s.doc.format, s.doc.language, s.doc.text, s.doc.stamp, s.doc.hex);
            } else {
                QString error;
                const DocumentTab::LoadResult result = s.doc.large ? tab->loadInLargeView(path, &error) : tab->load(path, &error);
                if (result != DocumentTab::LoadResult::Ok && result != DocumentTab::LoadResult::Loading) {
                    groupOf(tab)->removeTab(groupOf(tab)->indexOf(tab));
                    tab->deleteLater();
                    continue;
                }
                // HX-10: a text file that was shown in hexadecimal.
                if (s.doc.hex && result == DocumentTab::LoadResult::Ok && !tab->isHexView()) tab->toggleHexMode();
            }
            if (s.markdownSource >= 0 && !path.isEmpty()) markdownSource_.insert(path, s.markdownSource == 1);
            // The caret and scrolling, once the text is there.
            const TextTarget::ViewState view = s.view;
            const QList<plumacode::hextools::Bookmark> bookmarks = s.bookmarks;
            const quint64 baseAddress = s.baseAddress;
            const QString charTable = s.charTable;
            const DocumentTab::History history = s.history;
            const DocumentTab::DiskStamp stamp = s.doc.stamp;
            auto place = [this, tab, view, bookmarks, baseAddress, charTable, history, stamp] {
                tab->restoreHistory(history, stamp);  // UH-01
                applyRememberedMarkdownMode(tab);
                if (TextTarget* target = tab->textTarget()) target->restoreViewState(view);
                if (LargeTextView* l = tab->largeView()) {
                    l->setSelection(view.anchor, view.caret);
                    l->scrollTo(view.scroll);
                }
                if (HexEditor* h = tab->hexEditor()) {
                    h->view()->setBookmarks(bookmarks);
                    h->view()->setBaseAddress(baseAddress);
                    if (!charTable.isEmpty()) h->loadCharTable(charTable);
                    h->view()->setCaret(view.caret, view.anchor != view.caret ? qint64(view.anchor) : -1);
                }
            };
            if (tab->isLoading()) {
                connect(tab, &DocumentTab::loadFinished, this, [place](bool ok) {
                    if (ok) place();
                }, Qt::SingleShotConnection);
            } else {
                place();
            }
            if (s.modified) checkDisk(tab);
        }
        made.append({tab, i});
    }
    for (auto& [tab, i] : made) {
        if (tab) continue;
        const SessionTab& s = tabs[i];
        DocumentTab* document = s.doc.path.isEmpty() ? nullptr : findTab(plumacode::paths::absolute(s.doc.path));
        if (!document || !document->canHaveViews()) continue;
        tab = addTab(groups[std::clamp(s.group, 0, int(groups.size()) - 1)], document);
        const TextTarget::ViewState view = s.view;
        if (document->isLoading()) {
            connect(document, &DocumentTab::loadFinished, tab, [tab, view](bool ok) {
                if (ok) tab->editor()->restoreViewState(view);
            }, Qt::SingleShotConnection);
        } else {
            tab->editor()->restoreViewState(view);
        }
    }
    for (const auto& [tab, i] : made) {
        if (!tab) continue;
        QTabWidget* group = groupOf(tab);
        const qsizetype g = groups.indexOf(group);
        group->tabBar()->moveTab(group->indexOf(tab), insertAt[g]++);
        ++placed;
        if (tabs[i].selected) selected.append(tab);
        if (i == current) chosen = tab;
    }
    if (!keepCurrent && placed > 0) {
        if (before && before->isPristine() && groupOf(before)) {
            groupOf(before)->removeTab(groupOf(before)->indexOf(before));
            before->deleteLater();
        }
        for (DocumentTab* tab : selected) groupOf(tab)->setCurrentWidget(tab);
        if (!chosen) chosen = documents().value(0);
        showTab(chosen);
        chosen->setFocus();
    }
    // RD-05: the order of use the tabs had (the current one first, if it stayed).
    QList<std::pair<int, DocumentTab*>> ranked;
    for (const auto& [tab, i] : made)
        if (tab && tabs[i].used >= 0) ranked.append({tabs[i].used, tab});
    std::stable_sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    QList<QPointer<DocumentTab>> order;
    if (keepCurrent && currentDocument()) order.append(currentDocument());
    for (const auto& [rank, tab] : ranked)
        if (!order.contains(tab)) order.append(tab);
    for (const QPointer<DocumentTab>& tab : std::as_const(recentTabs_))
        if (tab && !order.contains(tab)) order.append(tab);
    recentTabs_ = order;
    updateTabTitles();
    updateTitle();
    syncWatchedFiles();
}

void MainWindow::addRecentFile(const QString& path) {
    QStringList files = recentFiles_;
    files.removeAll(path);
    files.prepend(path);
    setRecentFiles(files);
}

void MainWindow::setRecentFiles(const QStringList& files) {
    QStringList list = files.mid(0, 20);
    if (list == recentFiles_) return;
    recentFiles_ = list;
    emit recentChanged();
}

void MainWindow::clearRecentFiles() {
    setRecentFiles({});
}

QString MainWindow::recentText(const QString& path) {
    const QString home = QDir::homePath();
    if (path.startsWith(home + u'/')) return QStringLiteral("~") + QDir::toNativeSeparators(path.mid(home.size()));
    return plumacode::paths::display(path);
}

void MainWindow::openRecent(const QString& path) {
    // WS-10, WS-03, WS-16: a folder goes to its window if it has one; else here if this window
    // is empty, or to a new window.
    if (!plumacode::paths::isRemote(path) && QFileInfo(path).isDir()) {
        openFolderInWindow(path);
        return;
    }
    openFiles({path});
}

void MainWindow::showStartScreen() {
    if (!startScreen_) {
        startScreen_ = new QWidget(docSplit_);
        startScreen_->setObjectName(QStringLiteral("startScreen"));
        startScreen_->setAttribute(Qt::WA_StyledBackground);
        auto* layout = new QVBoxLayout(startScreen_);
        layout->setContentsMargins(40, 30, 40, 30);
        auto* title = new QLabel(QStringLiteral("PlumaCode"), startScreen_);
        QFont big = title->font();
        big.setPointSizeF(big.pointSizeF() * 1.6);
        title->setFont(big);
        layout->addWidget(title);
        auto* list = new QListWidget(startScreen_);
        list->setObjectName(QStringLiteral("startList"));
        list->setAccessibleName(tr("Start"));
        list->setFrameShape(QFrame::NoFrame);
        layout->addWidget(list, 1);
        connect(list, &QListWidget::itemActivated, this, [this](QListWidgetItem* item) {
            const QString what = item->data(Qt::UserRole).toString();
            hideStartScreen();
            if (what == QLatin1String(":new")) {
                if (DocumentTab* tab = currentDocument()) tab->setFocus();
            } else if (what == QLatin1String(":open")) {
                openFiles(askOpenPaths());
            } else if (what == QLatin1String(":folder")) {
                if (const QString path = askOpenFolder(); !path.isEmpty()) openFolderInWindow(path);
            } else if (!what.isEmpty()) {
                openRecent(what);
            }
        });
        list->installEventFilter(this);  // Esc: to the empty document
        docSplit_->insertWidget(0, startScreen_);
    }
    auto* list = startScreen_->findChild<QListWidget*>(QStringLiteral("startList"));
    list->clear();
    auto add = [list](const QString& text, const QString& what) {
        auto* item = new QListWidgetItem(text, list);
        item->setData(Qt::UserRole, what);
        return item;
    };
    auto keys = [this](const char* id) {
        QAction* action = commands_.action(QString::fromLatin1(id));
        return action && !action->shortcut().isEmpty() ? QStringLiteral("   ") + action->shortcut().toString(QKeySequence::NativeText)
                                                       : QString();
    };
    add(tr("New File") + keys("new_file"), QStringLiteral(":new"));
    add(tr("Open File…") + keys("open_file"), QStringLiteral(":open"));
    add(tr("Open Folder…"), QStringLiteral(":folder"));
    QStringList folders;
    QStringList files;
    for (const QString& path : std::as_const(recentFiles_))
        (!plumacode::paths::isRemote(path) && QFileInfo(path).isDir() ? folders : files) << path;
    for (const auto& [heading, list2] : {std::pair{tr("Recent folders"), folders}, std::pair{tr("Recent files"), files}}) {
        if (list2.isEmpty()) continue;
        QListWidgetItem* header = add(QString(), QString());
        header->setFlags(Qt::NoItemFlags);
        header = add(heading, QString());
        header->setFlags(Qt::NoItemFlags);
        for (const QString& path : list2.mid(0, 10))
            add(QStringLiteral("  %1   %2").arg(plumacode::paths::fileName(path), recentText(path)), path);
    }
    list->setCurrentRow(0);
    grid_->widget()->hide();
    startScreen_->show();
    list->setFocus();
}

void MainWindow::hideStartScreen() {
    if (!startScreen_ || startScreen_->isHidden()) return;
    startScreen_->hide();
    grid_->widget()->show();
}

void MainWindow::fillRecentMenu() {
    recentMenu_->clear();
    // WS-10: the folders first, then the files.
    QStringList folders;
    QStringList files;
    for (const QString& path : recentFiles_)
        (!plumacode::paths::isRemote(path) && QFileInfo(path).isDir() ? folders : files) << path;
    for (const QStringList* list : {&folders, &files}) {
        if (list->isEmpty()) continue;
        if (!recentMenu_->isEmpty()) recentMenu_->addSeparator();
        for (const QString& path : *list) {
            QAction* action = recentMenu_->addAction(recentText(path), this, [this, path] { openRecent(path); });
            // R-21: a server's files and folders are there as far as this machine knows.
            action->setEnabled(plumacode::paths::isRemote(path) || QFileInfo::exists(path));
        }
    }
    if (!recentFiles_.isEmpty()) recentMenu_->addSeparator();
    QAction* clear = recentMenu_->addAction(tr("Clear Items"), this, &MainWindow::clearRecentFiles);
    clear->setEnabled(!recentFiles_.isEmpty());
}

void MainWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (!localFiles(event->mimeData()).isEmpty() || tabFromOtherWindow(event->mimeData()).first) event->acceptProposedAction();
}

std::pair<MainWindow*, DocumentTab*> MainWindow::tabFromOtherWindow(const QMimeData* mime) const {
    // WS-11: a tab dragged from another window of PlumaCode (still open, still there).
    if (!mime || !mime->hasFormat(kTabMime) || !manager_) return {};
    const quintptr window = mime->data(kTabMime).toULongLong();
    const quintptr tab = mime->data(kTabMime + QStringLiteral("-tab")).toULongLong();
    for (MainWindow* w : manager_->windows()) {
        if (quintptr(w) != window || w == this) continue;
        for (DocumentTab* t : w->allTabs())
            if (quintptr(t) == tab) return {w, t};
    }
    return {};
}

void MainWindow::dropEvent(QDropEvent* event) {
    if (const auto [from, tab] = tabFromOtherWindow(event->mimeData()); from) {
        event->acceptProposedAction();
        QTimer::singleShot(0, from, [from = QPointer<MainWindow>(from), tab = QPointer<DocumentTab>(tab), to = QPointer<MainWindow>(this)] {
            if (from && tab && to) from->moveToWindow(tab, to);
        });
        return;
    }
    const QStringList files = localFiles(event->mimeData());
    if (files.isEmpty()) return;
    event->acceptProposedAction();
    openFiles(files);
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
    // DG-05: Esc closes the change shown in the document.
    if (peekTab_ && watched == peekTab_->editor() && event->type() == QEvent::KeyPress &&
        static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
        closeChange();
        return true;
    }
    // T-05: after "What Is This?", the next click chooses what it is on in the theme editor.
    if (whatIsThis_ && event->type() == QEvent::MouseButtonPress) {
        if (auto* widget = qobject_cast<QWidget*>(watched); widget && widget->window() == this && themeEditor_ &&
                                                             !themeDock_->isAncestorOf(widget)) {
            whatIsThis_ = false;
            qApp->removeEventFilter(this);
#ifdef Q_OS_MACOS
            qApp->installEventFilter(this);  // K-08 still needs it
#endif
            themeEditor_->selectEntry(themePathAt(widget, static_cast<QMouseEvent*>(event)->globalPosition().toPoint()));
            return true;
        }
    }
    if (event->type() == QEvent::KeyPress) {
        auto* key = static_cast<QKeyEvent*>(event);
        if (auto* menu = qobject_cast<QMenu*>(watched); menu && menuMnemonic(menu, key)) return true;
        // WS-10: Esc in the start screen goes to the empty document.
        if (startScreen_ && startScreen_->isAncestorOf(qobject_cast<QWidget*>(watched)) && key->key() == Qt::Key_Escape) {
            hideStartScreen();
            if (DocumentTab* tab = currentDocument()) tab->setFocus();
            return true;
        }
        // K-04, K-05: in the status bar the arrows go from button to button, Enter chooses; Esc
        // goes back to the document from there and from the side bar.
        auto* widget = qobject_cast<QWidget*>(watched);
        const bool inStatusBar = widget && statusBar_->isAncestorOf(widget);
        const bool inSideBar = (sideBar_ && watched == sideBar_->tree()) || (repositoriesPanel_ && watched == repositoriesPanel_->list());
        if ((inStatusBar || inSideBar) && key->key() == Qt::Key_Escape && key->modifiers() == Qt::NoModifier) {
            if (DocumentTab* tab = currentDocument()) tab->setFocus();
            return true;
        }
        if (inStatusBar && key->modifiers() == Qt::NoModifier) {
            if (key->key() == Qt::Key_Left || key->key() == Qt::Key_Right) {
                QList<QToolButton*> buttons;
                for (QToolButton* b : statusBar_->findChildren<QToolButton*>())
                    if (b->isVisible()) buttons << b;
                std::sort(buttons.begin(), buttons.end(), [](QWidget* a, QWidget* b) {
                    return a->mapToGlobal(QPoint()).x() < b->mapToGlobal(QPoint()).x();
                });
                const qsizetype at = buttons.indexOf(qobject_cast<QToolButton*>(widget));
                const qsizetype next = at + (key->key() == Qt::Key_Right ? 1 : -1);
                if (at >= 0 && next >= 0 && next < buttons.size()) {
                    buttons[next]->installEventFilter(this);
                    buttons[next]->setFocus();
                }
                return true;
            }
            if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
                if (auto* button = qobject_cast<QToolButton*>(widget)) button->click();
                return true;
            }
        }
    }
#ifdef Q_OS_MACOS
    // K-08: Option pressed and released on its own opens the menu, as Alt does elsewhere.
    if (watched == qApp && isActiveWindow()) {
        if (event->type() == QEvent::KeyPress) {
            auto* key = static_cast<QKeyEvent*>(event);
            optionAlone_ = key->key() == Qt::Key_Alt && key->modifiers() == Qt::AltModifier;
        } else if (event->type() == QEvent::KeyRelease) {
            auto* key = static_cast<QKeyEvent*>(event);
            if (key->key() == Qt::Key_Alt && std::exchange(optionAlone_, false) && !QApplication::activePopupWidget())
                openMenuBar();
        } else if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::Wheel) {
            optionAlone_ = false;
        }
        return false;
    }
#endif
    if (auto* bar = qobject_cast<QTabBar*>(watched)) {
        auto* group = qobject_cast<QTabWidget*>(bar->parentWidget());
        if (!group || group->tabBar() != bar) return QMainWindow::eventFilter(watched, event);
        if (event->type() == QEvent::MouseButtonPress) {
            setActiveGroup(group);  // before the tab it shows becomes current
            auto* mouse = static_cast<QMouseEvent*>(event);
            if (mouse->button() == Qt::LeftButton) {
                tabPressPos_ = mouse->position().toPoint();
                tabPressed_ = qobject_cast<DocumentTab*>(group->widget(bar->tabAt(tabPressPos_)));
            }
        } else if (event->type() == QEvent::MouseMove && tabPressed_) {
            // G-04: a tab pulled out of its bar is dragged to a group, or beside one.
            auto* mouse = static_cast<QMouseEvent*>(event);
            const QPoint pos = mouse->position().toPoint();
            const int margin = QApplication::startDragDistance() * 2;
            if ((mouse->buttons() & Qt::LeftButton) && !bar->rect().adjusted(-margin, -margin, margin, margin).contains(pos)) {
                DocumentTab* tab = std::exchange(tabPressed_, nullptr);
                // The bar ends its own move of the tab first.
                QMouseEvent release(QEvent::MouseButtonRelease, mouse->position(), mouse->globalPosition(), Qt::LeftButton,
                                    Qt::NoButton, mouse->modifiers());
                QCoreApplication::sendEvent(bar, &release);
                dragTab(tab);
                return true;
            }
#ifdef PLUMACODE_TERMINAL
        } else if (event->type() == QEvent::ContextMenu && terminals_) {
            // TM-02: a terminal's tab: where it can go.
            auto* menuEvent = static_cast<QContextMenuEvent*>(event);
            if (auto* view = qobject_cast<plumacode::TerminalView*>(group->widget(bar->tabAt(menuEvent->pos())))) {
                terminals_->showMoveMenu(view, menuEvent->globalPos());
                return true;
            }
#endif
        } else if (event->type() == QEvent::MouseButtonRelease) {
            tabPressed_ = nullptr;
            auto* mouse = static_cast<QMouseEvent*>(event);
            if (mouse->button() == Qt::MiddleButton) {
                const int index = group->tabBar()->tabAt(mouse->position().toPoint());
                if (index >= 0 && !closeTerminalTab(group->widget(index))) closeTab(qobject_cast<DocumentTab*>(group->widget(index)));
                return true;
            }
        }
        return QMainWindow::eventFilter(watched, event);
    }
    // F-02: files dropped on an editor are opened, not inserted as text. FT-02: the tree's
    // own drops (seen here too, through the application's filter) copy them into a folder.
    if (sideBar_ && watched == sideBar_->tree()->viewport()) return QMainWindow::eventFilter(watched, event);
    switch (event->type()) {
    case QEvent::DragEnter:
    case QEvent::DragMove: {
        auto* drag = static_cast<QDragMoveEvent*>(event);
        if (qobject_cast<plumamd::MarkdownView*>(static_cast<QWidget*>(watched)->parentWidget()))
            break;  // the Markdown view accepts drops itself; the drop decides what happens
        if (!localFiles(drag->mimeData()).isEmpty()) {
            drag->acceptProposedAction();
            return true;
        }
        break;
    }
    case QEvent::Drop: {
        auto* drop = static_cast<QDropEvent*>(event);
        const QStringList files = localFiles(drop->mimeData());
        // Images dropped on a Markdown document are attached to it (MD-10), not opened.
        if (qobject_cast<plumamd::MarkdownView*>(static_cast<QWidget*>(watched)->parentWidget())) {
            const bool images = !files.isEmpty() && std::all_of(files.cbegin(), files.cend(), [](const QString& f) {
                static const QStringList kImages{QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("jpeg"),
                                                 QStringLiteral("gif"), QStringLiteral("webp"), QStringLiteral("svg"),
                                                 QStringLiteral("bmp")};
                return kImages.contains(QFileInfo(f).suffix().toLower());
            });
            if (images) return QMainWindow::eventFilter(watched, event);
        }
        if (!files.isEmpty()) {
            drop->acceptProposedAction();
            openFiles(files);
            return true;
        }
        break;
    }
    default: break;
    }
    return QMainWindow::eventFilter(watched, event);
}

namespace {
qint64 givenMemory = 0;
}

qint64 MainWindow::physicalMemory() {
    return givenMemory > 0 ? givenMemory : plumacode::physicalMemory();
}

void MainWindow::setPhysicalMemory(qint64 bytes) {
    givenMemory = bytes;
}

bool MainWindow::switchView(bool large) {
    DocumentTab* tab = currentDocument();
    if (!tab || tab->isLargeView() == large) {
        currentChanged();  // the switch shows the view it is in
        return false;
    }
    QString error;
    bool ok = false;
    if (large) {
        ok = tab->showInLargeView(&error);
    } else {
        if (const QString why = tab->viewSwitchBlocked(); !why.isEmpty()) {
            error = why;
        } else if (const qint64 longest = tab->longLineForEditor(); longest > 0) {
            // LV-02: the code editor lays a line out whole at each key (about 0.45 s a MB).
            const double mb = double(longest) / (1024 * 1024);
            QMessageBox box(QMessageBox::Warning, tr("Code Editor"),
                            tr("This text has a line of %1 MB. In the code editor each key in it takes about %2 s.")
                                .arg(QLocale().toString(mb, 'f', 1), QLocale().toString(std::max(0.1, mb * 0.45), 'f', 1)),
                            QMessageBox::Cancel, this);
            box.setObjectName(QStringLiteral("longLineQuestion"));
            box.setInformativeText(tr("The large file view stays fast with lines of any length."));
            QPushButton* open = box.addButton(tr("Open in the Code Editor"), QMessageBox::AcceptRole);
            open->setObjectName(QStringLiteral("openAnyway"));
            box.setDefaultButton(qobject_cast<QPushButton*>(box.button(QMessageBox::Cancel)));
            box.exec();
            if (box.clickedButton() != open) {
                currentChanged();
                return false;
            }
        }
        if (error.isEmpty()) ok = tab->showInCodeEditor(&error);
    }
    if (!ok && !error.isEmpty()) showError(tr("Large File View"), error);
    currentChanged();
    if (ok) tab->setFocus();
    return ok;
}

MainWindow::HugeFileAnswer MainWindow::askToOpenHuge(const QString& path, qint64 size, qint64 needed, qint64 memory) {
    auto gb = [](qint64 bytes) { return QLocale().toString(double(bytes) / (qint64(1) << 30), 'f', 1); };
    QMessageBox box(QMessageBox::Warning, tr("Open File"),
                    tr("%1 is %2 GB. As text it needs about %3 GB of memory, and this computer has %4 GB.")
                        .arg(QFileInfo(path).fileName(), gb(size), gb(needed), gb(memory)),
                    QMessageBox::Cancel, this);
    box.setInformativeText(tr("The large file view and the hex editor read it as it is shown, with little memory."));
    QPushButton* large = box.addButton(tr("Open in Large File View"), QMessageBox::AcceptRole);
    QPushButton* hex = box.addButton(tr("Open in Hex Editor"), QMessageBox::AcceptRole);
    QPushButton* anyway = box.addButton(tr("Open as Text Anyway"), QMessageBox::DestructiveRole);
    box.setDefaultButton(large);
    box.exec();
    if (box.clickedButton() == large) return HugeFileAnswer::Large;
    if (box.clickedButton() == hex) return HugeFileAnswer::Hex;
    if (box.clickedButton() == anyway) return HugeFileAnswer::Open;
    return HugeFileAnswer::Cancel;
}

MainWindow::Answer MainWindow::askToSave(DocumentTab* tab) {
    QMessageBox box(QMessageBox::Warning, tr("Unsaved Changes"),
                    tr("Do you want to save the changes to %1?").arg(tab->fileName()),
                    QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, this);
    box.setInformativeText(tr("Your changes will be lost if you don't save them."));
    box.setDefaultButton(QMessageBox::Save);
    switch (box.exec()) {
    case QMessageBox::Save: return Answer::Save;
    case QMessageBox::Discard: return Answer::Discard;
    default: return Answer::Cancel;
    }
}

bool MainWindow::askSaveAsUtf8(DocumentTab* tab, const QString& reason) {
    QMessageBox box(QMessageBox::Warning, tr("Save"), reason, QMessageBox::Cancel, this);
    box.setInformativeText(tr("Save %1 as UTF-8 instead?").arg(tab->fileName()));
    QPushButton* utf8 = box.addButton(tr("Save as UTF-8"), QMessageBox::AcceptRole);
    box.setDefaultButton(utf8);
    box.exec();
    return box.clickedButton() == utf8;
}

QString MainWindow::askSavePath(DocumentTab* tab) {
    // R-19: a document of a server, or a new one in a window on a server, is saved there. The
    // system's dialog only knows this machine: the path on the server is typed.
    const QString remotePlace = !tab->isUntitled() ? tab->path() : folder_;
    if (const auto remote = plumacode::remote::parse(remotePlace)) {
        const QString start = tab->isUntitled() ? remote->path + u'/' + tab->fileName() : remote->path;
        bool ok = false;
        const QString path = QInputDialog::getText(this, tr("Save As"), tr("Path on %1:").arg(remote->destination),
                                                   QLineEdit::Normal, start, &ok)
                                 .trimmed();
        if (!ok || path.isEmpty()) return {};
        if (!path.startsWith(u'/')) {
            showError(tr("Save As"), tr("Type an absolute path on the server (starting with /)."));
            return {};
        }
        return plumacode::remote::join(remote->destination, path);
    }
    const QString start = tab->isUntitled() ? QDir::homePath() + QLatin1Char('/') + tab->fileName() : tab->path();
    if (settings_->settings().dosFileDialog) return DosFileDialog::getSaveFile(this, tr("Save As"), start);  // K-13
    return QFileDialog::getSaveFileName(this, tr("Save As"), start);
}

QStringList MainWindow::askOpenPaths() {
    QString dir;
    if (DocumentTab* tab = currentDocument(); tab && !tab->isUntitled()) dir = QFileInfo(tab->path()).absolutePath();
    else dir = folder_;
    if (plumacode::paths::isRemote(dir)) dir = QDir::homePath();  // the system's dialog only knows this machine
    if (settings_->settings().dosFileDialog) return DosFileDialog::getOpenFiles(this, tr("Open File"), dir);  // K-13
    return QFileDialog::getOpenFileNames(this, tr("Open File"), dir);
}

QString MainWindow::askOpenFolder() {
    if (settings_->settings().dosFileDialog)  // K-13
        return DosFileDialog::getFolder(this, tr("Open Folder"), folder_.isEmpty() ? QDir::homePath() : folder_);
    return QFileDialog::getExistingDirectory(this, tr("Open Folder"), folder_.isEmpty() ? QDir::homePath() : folder_);
}

void MainWindow::installCommand() {
    const QString script = cli::scriptPath();
    const QString link = QString::fromLatin1(cli::defaultLink);
    if (script.isEmpty()) {
        showError(tr("Install Command"), tr("This copy of PlumaCode has no plumacode command."));
        return;
    }
    QString error;
    cli::Install result = cli::install(script, link, &error);
    if (result == cli::Install::NeedsAdmin && cli::installAsAdmin(script, link, &error))
        result = cli::Install::Installed;
    if (result != cli::Install::Installed) {
        showError(tr("Install Command"), tr("The plumacode command could not be installed. %1").arg(error));
        return;
    }
    QMessageBox::information(this, tr("Install Command"),
                             tr("The plumacode command is installed in %1.\n\n"
                                "Type “plumacode file” in a terminal to open a file, “plumacode .” for "
                                "the current folder, and use “plumacode -w” as EDITOR.")
                                 .arg(QFileInfo(link).absolutePath()));
}

void MainWindow::showEvent(QShowEvent* event) {
    QMainWindow::showEvent(event);
    mac::allowWindowTabs(this);  // Qt turns tabs off for each native window it creates
}

void MainWindow::changeEvent(QEvent* event) {
    QMainWindow::changeEvent(event);
    // Each window has its own menu bar: macOS's window list goes to the active one's menu.
    if (event->type() == QEvent::ActivationChange && isActiveWindow()) {
        mac::setWindowsMenu(windowMenu_);
        showAppMenuOf(this);
    }
}

QList<MainWindow*> MainWindow::appWindows() {
    QList<MainWindow*> list;
    for (QWidget* w : QApplication::topLevelWidgets())
        if (auto* window = qobject_cast<MainWindow*>(w)) list.append(window);
    return list;
}

// MAC-09: the application menu of macOS shows the items of every window's menu bar at once
// (Default Settings, System Integration… and Install Command, once per window): the active
// window's only, so that they also act on it.
void MainWindow::showAppMenuOf(MainWindow* active) {
    for (MainWindow* window : appWindows())
        for (QAction* action : window->appMenuActions_) action->setVisible(window == active);
}

QString MainWindow::askNewFile(const QString& dir) {
    NewFileDialog dialog(dir, this);
    return dialog.exec() == QDialog::Accepted ? dialog.path() : QString();
}

void MainWindow::showError(const QString& title, const QString& text) {
    QMessageBox::warning(this, title, text);
}

// MD-07: "always" is a setting, so it lasts and every window follows it.
void MainWindow::alwaysLoadRemoteImages() {
    QString error;
    if (!settings_->setValue({QStringLiteral("markdown"), QStringLiteral("remoteImages")}, QStringLiteral("always"), &error))
        QMessageBox::warning(this, tr("Remote Images"), tr("The setting could not be saved: %1").arg(error));
}

// ---- TK-01: the folder's tasks ----

void MainWindow::loadTasks() {
    // None on a system without the terminal (their keys would do nothing).
#ifdef PLUMACODE_TERMINAL
    const QString path = folder_.isEmpty() ? QString() : tasks::pathFor(folder_);
#else
    const QString path;
#endif
    // TK-03: a folder on a server: read there (its tasks run in terminals there, TM-05).
    if (!path.isEmpty() && plumacode::paths::isRemote(path)) {
        const QString folder = folder_;
        plumacode::FileSystem::forPath(path)->readFile(path, this, {}, [this, path, folder](QByteArray bytes, plumacode::FileInfo,
                                                                                          plumacode::FileResult result) {
            if (folder_ != folder) return;  // another folder since
            std::optional<QByteArray> content;
            QString error;
            if (result.ok()) content = bytes;
            else if (result.code != plumacode::FileResult::NotFound) error = result.message;
            tasksRead(path, content, error);
        });
        return;
    }
    std::optional<QByteArray> content;
    QString readError;
    if (!path.isEmpty()) {
        QFile file(path);
        if (file.open(QIODevice::ReadOnly)) content = file.readAll();
        else if (file.exists()) readError = file.errorString();
    }
    tasksRead(path, content, readError);
}

void MainWindow::tasksRead(const QString& path, const std::optional<QByteArray>& content, const QString& readError) {
    // What is read: the same as last time (something else changed in the folder), nothing to do.
    const bool same = tasksRead_ && tasksPath_ == path && tasksContent_ == content && readError.isEmpty();
    tasksRead_ = true;
    tasksPath_ = path;
    tasksContent_ = content;
    if (!same) {
        tasks_.clear();
        taskProblems_.clear();
        if (content) tasks_ = tasks::parse(*content, &taskProblems_, Keymap::currentPlatform());
        if (!readError.isEmpty()) taskProblems_ << readError;
        updateLastTaskAction();
    }
    // Watched: the file, and the folders it is made in, for when it appears, goes or is saved by
    // renaming over it (the watcher then lets go of it: watched again on reading).
    if (!tasksWatcher_) {
        tasksWatcher_ = new QFileSystemWatcher(this);
        auto reload = [this] { QTimer::singleShot(100, this, [this] { loadTasks(); }); };
        connect(tasksWatcher_, &QFileSystemWatcher::fileChanged, this, reload);
        connect(tasksWatcher_, &QFileSystemWatcher::directoryChanged, this, reload);
    }
    if (const QStringList watched = tasksWatcher_->files() + tasksWatcher_->directories(); !watched.isEmpty())
        tasksWatcher_->removePaths(watched);
    if (!path.isEmpty() && !plumacode::paths::isRemote(path)) {
        for (const QString& p : {folder_, QFileInfo(path).absolutePath(), path})
            if (QFileInfo::exists(p)) tasksWatcher_->addPath(p);
    }
    if (same) return;
    // One action a task, in the window: its keys work wherever the focus is in it.
    for (QAction* action : std::as_const(taskActions_)) {
        removeAction(action);
        action->deleteLater();
    }
    taskActions_.clear();
    for (const tasks::Task& task : std::as_const(tasks_)) {
        auto* action = new QAction(task.name, this);
        action->setObjectName(QStringLiteral("task:") + task.name);
        const QString name = task.name;
        connect(action, &QAction::triggered, this, [this, name] { runTask(name); });
        addAction(action);
        taskActions_.append(action);
    }
    applyKeymap();
    if (tasksMessage_) tasksMessage_->dismiss();
    if (taskProblems_.isEmpty()) return;
    if (!tasksMessage_) {
        QWidget* frame = windowBar_->parentWidget();
        tasksMessage_ = new InfoBar(frame);
        if (auto* layout = qobject_cast<QBoxLayout*>(frame->layout())) layout->insertWidget(layout->indexOf(windowBar_) + 1, tasksMessage_);
    }
    tasksMessage_->showMessage(tr("Problems in .plumacode/tasks.jsonc (the other tasks work): %1").arg(taskProblems_.join(QStringLiteral("; "))),
                               {{tr("Open Tasks"), [this] { configureTasks(); }}});
}

void MainWindow::fillTasksMenu(QMenu* menu) {
    menu->clear();
    for (QAction* action : std::as_const(taskActions_)) menu->addAction(action);
    if (taskActions_.isEmpty()) {
        QAction* none = menu->addAction(folder_.isEmpty() ? tr("No folder open") : tr("No tasks in this folder"));
        none->setEnabled(false);
    }
    menu->addSeparator();
    if (QAction* configure = commands_.action(QStringLiteral("configure_tasks"))) menu->addAction(configure);
}

void MainWindow::configureTasks() {
    if (folder_.isEmpty()) {
        QMessageBox::information(this, tr("Configure Tasks"), tr("Tasks belong to a folder: open one first (File > Open Folder)."));
        return;
    }
    const QString path = tasks::pathFor(folder_);
    // TK-03: on a server, made there (the folder, then the file with the example) and opened.
    if (plumacode::paths::isRemote(path)) {
        plumacode::FileSystem* fs = plumacode::FileSystem::forPath(path);
        QPointer<MainWindow> self(this);
        fs->stat(path, this, [self, fs, path](plumacode::FileInfo info, plumacode::FileResult) {
            if (!self) return;
            if (info.exists) {
                self->openFile(path);
                return;
            }
            fs->makeFolder(plumacode::paths::parent(path), self, [self, fs, path](plumacode::FileResult) {
                if (!self) return;
                // Made, or there already: the file next.
                fs->writeFile(path, tasks::templateJsonc(), std::nullopt, self,
                              [self, path](plumacode::FileInfo, plumacode::FileResult result) {
                    if (!self) return;
                    if (!result.ok()) {
                        QMessageBox::warning(self, tr("Configure Tasks"), tr("%1 could not be made: %2").arg(path, result.message));
                        return;
                    }
                    self->openFile(path);
                    self->loadTasks();
                });
            });
        });
        return;
    }
    if (!QFileInfo::exists(path)) {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly) || file.write(tasks::templateJsonc()) < 0) {
            QMessageBox::warning(this, tr("Configure Tasks"),
                                 tr("%1 could not be made: %2").arg(QDir::toNativeSeparators(path), file.errorString()));
            return;
        }
    }
    openFile(path);
}

bool MainWindow::runTask(const QString& name) {
#ifdef PLUMACODE_TERMINAL
    for (const tasks::Task& task : std::as_const(tasks_)) {
        if (task.name != name) continue;
        if (!terminals()->runTask(task.name, task.command, tasks::directoryOf(task, folder_))) return false;
        lastTask_ = name;
        updateLastTaskAction();
        return true;
    }
#else
    Q_UNUSED(name);
#endif
    return false;
}

bool MainWindow::runLastTask() {
    return !lastTask_.isEmpty() && runTask(lastTask_);
}

void MainWindow::updateLastTaskAction() {
    QAction* action = commands_.action(QStringLiteral("run_last_task"));
    if (!action) return;
    const bool there = std::any_of(tasks_.cbegin(), tasks_.cend(), [this](const tasks::Task& t) { return t.name == lastTask_; });
    action->setEnabled(there);
}

// ---- TM-01, TM-02: the integrated terminal ----

plumacode::Terminals* MainWindow::terminals() {
#ifdef PLUMACODE_TERMINAL
    if (terminals_) return terminals_;
    terminals_ = new plumacode::Terminals(this);
    plumacode::Terminals::Host host;
    host.directory = [this] {
        // The folder open in the window, else the current file's, else the home folder. TM-05:
        // a folder on a server is the shell's there.
        if (!folder_.isEmpty() && plumacode::paths::isRemote(folder_)) return folder_;
        if (!folder_.isEmpty() && QFileInfo(folder_).isDir()) return folder_;
        if (DocumentTab* tab = currentDocument(); tab && !tab->path().isEmpty()) {
            if (plumacode::paths::isRemote(tab->path())) return plumacode::paths::parent(tab->path());
            return QFileInfo(tab->path()).absolutePath();
        }
        return QDir::homePath();
    };
    host.addTab = [this](QWidget* view, const QString& title) {
        // Something open: the start screen, over the documents, goes (with only an empty
        // Untitled behind it, leaveStartScreenIfOpen would keep it, the terminal hidden).
        hideStartScreen();
        tabs_->addTab(view, title);
        tabs_->setCurrentWidget(view);
    };
    host.removeTab = [this](QWidget* view) {
        for (QTabWidget* group : grid_->groups()) {
            const int index = group->indexOf(view);
            if (index < 0) continue;
            group->removeTab(index);
            view->setParent(nullptr);
            removeIfEmpty(group);
            if (group == tabs_ && group->count() == 0) currentChanged();
            return;
        }
    };
    host.retitle = [this](QWidget* view, const QString& title) {
        for (QTabWidget* group : grid_->groups())
            if (const int index = group->indexOf(view); index >= 0) group->setTabText(index, title);
    };
    host.showTab = [this](QWidget* view) {
        for (QTabWidget* group : grid_->groups())
            if (group->indexOf(view) >= 0) group->setCurrentWidget(view);
    };
    host.focusEditor = [this] {
        if (DocumentTab* tab = currentDocument()) tab->setFocus();
    };
    host.openFile = [this](const QString& path, int line, int column) {
        if (line > 0) openAt(path, line, std::max(0, column - 1));
        else openFile(path);
    };
    terminals_->setHost(std::move(host));
    terminals_->setDefaultArea(terminalArea_);
    applyTerminalSettings();
    applyTerminalKeys();
    return terminals_;
#else
    return nullptr;
#endif
}

void MainWindow::applyTerminalSettings() {
#ifdef PLUMACODE_TERMINAL
    if (!terminals_) return;
    const plumacode::Settings& settings = settings_->settings();
    const QString family = theme_.editor.fontFamily.isEmpty() ? settings.fontFamily : theme_.editor.fontFamily;
    const double size = (theme_.editor.fontSize > 0 ? theme_.editor.fontSize : settings.fontSize) + terminalZoom_;
    terminals_->setAppearance(theme_, family, std::max(6.0, size));
#endif
}

void MainWindow::applyTerminalKeys() {
#ifdef PLUMACODE_TERMINAL
    if (!terminals_) return;
    // The terminal's own commands work from inside it, though the shell would take their keys.
    QList<QKeySequence> keys;
    for (const char* id : {"new_terminal", "toggle_terminal", "terminal_to_tab", "terminal_to_panel", "next_window", "show_command_palette", "show_find",
                           "zoom_in", "zoom_out", "reset_zoom"})
        if (QAction* action = commands_.action(QString::fromLatin1(id)))
            for (const QKeySequence& k : action->shortcuts())
                if (k.count() == 1) keys << k;
    // TK-01: a task's keys run it from inside a terminal too (its own, run again, included).
    for (const tasks::Task& task : std::as_const(tasks_))
        if (task.keys.count() == 1) keys << task.keys;
    terminals_->setAppKeys(keys);
#endif
}

bool MainWindow::findInTerminal(int what) {
#ifdef PLUMACODE_TERMINAL
    plumacode::TerminalView* view = nullptr;
    for (QWidget* w = QApplication::focusWidget(); w && !view; w = w->parentWidget()) view = qobject_cast<plumacode::TerminalView*>(w);
    if (!view || view->window() != this) return false;
    if (what == 0 || view->findText().isEmpty()) view->showFind();
    else view->findNext(what == 1);
    return true;
#else
    Q_UNUSED(what);
    return false;
#endif
}

bool MainWindow::closeTerminalTab(QWidget* page) {
#ifdef PLUMACODE_TERMINAL
    auto* view = qobject_cast<plumacode::TerminalView*>(page);
    if (!view || !terminals_) return false;
    terminals_->close(view);
    return true;
#else
    Q_UNUSED(page);
    return false;
#endif
}

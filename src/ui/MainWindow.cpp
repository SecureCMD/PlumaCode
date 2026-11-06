// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "ui/MainWindow.h"

#include <QApplication>
#include <QCloseEvent>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QGuiApplication>
#include <QTimer>
#include <QHash>
#include <QKeySequence>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QTabBar>
#include <QTabWidget>
#include <QLineEdit>
#include <QVBoxLayout>

#include <Scintilla.h>

#include <QDesktopServices>
#include <QDockWidget>
#include <QHeaderView>
#include <QPointer>
#include <QStyleHints>
#include <QThreadPool>
#include <QTreeWidget>
#include <QUrl>

#include "app/SettingsStore.h"
#include "editor/EditorView.h"
#include "markdown/MarkdownView.h"
#include "markdown/MdOutline.h"
#include "ui/DocumentTab.h"
#include "ui/FindBar.h"
#include "ui/GoToLineBar.h"
#include "ui/InfoBar.h"
#include "ui/StatusBar.h"

namespace {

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
    // Settings before the first document, so that it starts with them.
    settings_ = new SettingsStore(SettingsStore::userPath(), this);
    resolveTheme();
    connect(settings_, &SettingsStore::changed, this, [this] {
        applySettings();
        showSettingsProblems();
    });
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, [this] {
        // The system switched between light and dark.
        if (settings_->settings().theme == plumacode::Settings::ThemeChoice::System) applySettings();
    });
    statusBar_ = new StatusBar(this);
    for (QMenu* menu : {statusBar_->languageMenu(), statusBar_->indentationMenu(), statusBar_->lineEndingMenu(),
                        statusBar_->encodingMenu()})
        viewMenu_->insertMenu(viewTabsSeparator_, menu);

    tabs_ = new QTabWidget(this);
    tabs_->setDocumentMode(true);
    tabs_->setTabsClosable(true);
    tabs_->setMovable(true);
    tabs_->setElideMode(Qt::ElideMiddle);
    tabs_->setUsesScrollButtons(true);
    tabs_->tabBar()->installEventFilter(this);  // middle click closes a tab
    // The tabs, and under them the find and go-to-line bars when they are open.
    auto* central = new QWidget(this);
    central_ = new QVBoxLayout(central);
    central_->setContentsMargins(0, 0, 0, 0);
    central_->setSpacing(0);
    central_->addWidget(tabs_);
    setCentralWidget(central);
    setStatusBar(statusBar_);
    setAcceptDrops(true);
    resize(1000, 700);

    connect(tabs_, &QTabWidget::tabCloseRequested, this, [this](int index) {
        closeTab(qobject_cast<DocumentTab*>(tabs_->widget(index)));
    });
    connect(tabs_, &QTabWidget::currentChanged, this, &MainWindow::currentChanged);
    connect(statusBar_, &StatusBar::reopenRequested, this, [this](plumacode::Encoding encoding) {
        if (DocumentTab* tab = currentDocument()) reopen(tab, encoding);
    });

    // F-05: changes on disk. Editors often save in several steps (write a temporary file,
    // delete, rename), so changes are looked at once things have settled.
    watcher_ = new QFileSystemWatcher(this);
    diskCheckTimer_ = new QTimer(this);
    diskCheckTimer_->setSingleShot(true);
    diskCheckTimer_->setInterval(200);
    connect(watcher_, &QFileSystemWatcher::fileChanged, this, [this](const QString& path) {
        pendingDiskChecks_.insert(path);
        diskCheckTimer_->start();
    });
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
        if (DocumentTab* tab = currentDocument()) checkDisk(tab);
    });
    poll->start();
    connect(qApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        if (state == Qt::ApplicationActive) checkAllDisks();
    });

    newDocument();
    showSettingsProblems();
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
    if (s.theme == Choice::File) {
        hints->setColorScheme(theme_.dark ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light);
        forcedColorScheme_ = true;
    }
}

void MainWindow::applySettings() {
    resolveTheme();
    for (DocumentTab* tab : documents()) tab->applySettings(settings_->settings(), theme_, zoom_);
}

void MainWindow::setZoom(int points) {
    zoom_ = std::clamp(points, -8, 30);
    for (DocumentTab* tab : documents()) tab->setZoom(zoom_);
}

void MainWindow::rememberMarkdownMode(DocumentTab* tab) {
    if (tab->isMarkdownView() && !tab->isUntitled()) markdownSource_.insert(tab->path(), tab->markdownSourceMode());
}

void MainWindow::applyRememberedMarkdownMode(DocumentTab* tab) {
    if (!tab->isMarkdownView()) return;
    const auto it = markdownSource_.constFind(tab->path());
    if (it != markdownSource_.cend()) tab->setMarkdownSourceMode(*it);
}

bool MainWindow::toggleMarkdownMode() {
    DocumentTab* tab = currentDocument();
    if (!tab || !tab->toggleMarkdownMode()) return false;
    rememberMarkdownMode(tab);
    tab->setFocus();
    return true;
}

void MainWindow::openLink(DocumentTab* tab, const QString& link) {
    const QString trimmed = link.trimmed();
    if (trimmed.isEmpty()) return;
    // A heading of this document.
    if (trimmed.startsWith(u'#')) {
        auto slug = [](const QString& text) {  // GitHub's anchors: "My Title!" -> "my-title"
            QString out;
            for (const QChar c : text.toLower()) {
                if (c.isLetterOrNumber() || c == u'-' || c == u'_') out += c;
                else if (c.isSpace()) out += u'-';
            }
            return out;
        };
        const QString anchor = QUrl::fromPercentEncoding(trimmed.mid(1).toUtf8());
        for (const plumamd::OutlineHeading& h : plumamd::outline(QString::fromUtf8(tab->content()))) {
            if (slug(h.text) == anchor.toLower() || h.text.compare(anchor, Qt::CaseInsensitive) == 0) {
                tab->textTarget()->goToLine(h.line + 1, 1);
                return;
            }
        }
        tab->infoBar()->showMessage(tr("There is no heading \"%1\" in this document.").arg(anchor), {{tr("OK"), nullptr}});
        return;
    }
    const QUrl url(trimmed);
    if (url.isValid() && !url.scheme().isEmpty() && !url.isLocalFile() && url.scheme().size() > 1) {
        openExternal(url);  // https:, mailto:… (a one-letter "scheme" is a Windows drive)
        return;
    }
    // A local file, relative to the document.
    QString path = url.isLocalFile() ? url.toLocalFile() : QUrl::fromPercentEncoding(trimmed.toUtf8());
    path = path.section(u'#', 0, 0).section(u'?', 0, 0);
    if (QFileInfo(path).isRelative()) {
        if (tab->isUntitled()) {
            tab->infoBar()->showMessage(tr("Save the document first: %1 is relative to its folder.").arg(path), {{tr("OK"), nullptr}});
            return;
        }
        path = QFileInfo(tab->path()).dir().absoluteFilePath(path);
    }
    const QFileInfo info(path);
    if (!info.exists()) {
        tab->infoBar()->showMessage(tr("Cannot find %1.").arg(QDir::toNativeSeparators(info.absoluteFilePath())),
                                    {{tr("OK"), nullptr}});
        return;
    }
    QFile file(info.absoluteFilePath());
    const bool text = info.isFile() && file.open(QIODevice::ReadOnly) && !plumacode::looksBinary(file.peek(8192));
    if (text) openFile(info.absoluteFilePath());
    else openExternal(QUrl::fromLocalFile(info.absoluteFilePath()));  // folders, images, PDFs…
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

bool MainWindow::openSettings() {
    QString error;
    if (!settings_->ensureFile(&error)) {
        showError(tr("Settings"), tr("Cannot create %1:\n%2").arg(QDir::toNativeSeparators(settings_->path()), error));
        return false;
    }
    if (!openFile(settings_->path())) return false;
    showSettingsProblems();  // next to the file, where they can be fixed
    return true;
}

// Problems in the settings file show in a bar: on the settings file's tab when it is open,
// else on the current document. Fixing them hides it.
void MainWindow::showSettingsProblems() {
    const QStringList& problems = settings_->problems();
    if (settingsMessage_) settingsMessage_->dismiss();
    if (problems.isEmpty()) return;
    DocumentTab* settingsTab = findTab(QFileInfo(settings_->path()).absoluteFilePath());
    DocumentTab* tab = settingsTab ? settingsTab : currentDocument();
    if (!tab) return;
    const QString text = tr("Problems in settings.jsonc (the other settings apply): %1").arg(problems.join(QStringLiteral("; ")));
    QList<InfoBar::Action> actions;
    if (!settingsTab) actions.append({tr("Open Settings"), [this] { openSettings(); }});
    actions.append({tr("OK"), nullptr});
    tab->infoBar()->showMessage(text, actions);
    settingsMessage_ = tab->infoBar();
}

void MainWindow::createMenus() {
    QMenu* file = menuBar()->addMenu(tr("&File"));
    file->addAction(tr("&New File"), QKeySequence::New, this, [this] { newDocument(); });
    file->addAction(tr("&Open…"), QKeySequence::Open, this, [this] { openFiles(askOpenPaths()); });
    file->addSeparator();
    file->addAction(tr("&Save"), QKeySequence::Save, this, [this] {
        if (DocumentTab* tab = currentDocument()) save(tab);
    });
    file->addAction(tr("Save &As…"), QKeySequence::SaveAs, this, [this] {
        if (DocumentTab* tab = currentDocument()) saveAs(tab);
    });
    file->addAction(tr("Save A&ll"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_S), this, [this] { saveAll(); });
    file->addSeparator();
    file->addAction(tr("&Close Tab"), QKeySequence::Close, this, [this] {
        if (DocumentTab* tab = currentDocument()) closeTab(tab);
    });
    file->addSeparator();
    // On macOS this goes to the application menu ("PlumaCode → Settings…", Cmd+,).
    QAction* preferences = file->addAction(tr("Se&ttings…"), QKeySequence::Preferences, this, [this] { openSettings(); });
    preferences->setMenuRole(QAction::PreferencesRole);
    file->addAction(tr("&Quit"), QKeySequence::Quit, qApp, &QApplication::closeAllWindows);

    auto* edit = menuBar()->addMenu(tr("&Edit"));
    // Edit actions go to the find field when it has the focus, else to the document's view.
    using FieldFn = std::function<void(QLineEdit*)>;
    using ViewFn = std::function<void(QTextEdit*)>;
    auto editAction = [this, edit](const QString& text, const QKeySequence& keys, FieldFn field, ViewFn markdown,
                                   int message) {
        edit->addAction(text, keys, this, [this, field, markdown, message] {
            if (auto* line = qobject_cast<QLineEdit*>(QApplication::focusWidget())) {
                field(line);
            } else if (DocumentTab* tab = currentDocument()) {
                if (plumamd::MarkdownView* view = tab->markdownView()) markdown(view);
                else tab->editor()->send(message);
            }
        });
    };
    editAction(tr("&Undo"), QKeySequence::Undo, &QLineEdit::undo, &QTextEdit::undo, SCI_UNDO);
    editAction(tr("&Redo"), QKeySequence::Redo, &QLineEdit::redo, &QTextEdit::redo, SCI_REDO);
    edit->addSeparator();
    editAction(tr("Cu&t"), QKeySequence::Cut, &QLineEdit::cut, &QTextEdit::cut, SCI_CUT);
    editAction(tr("&Copy"), QKeySequence::Copy, &QLineEdit::copy, &QTextEdit::copy, SCI_COPY);
    editAction(tr("&Paste"), QKeySequence::Paste, &QLineEdit::paste, &QTextEdit::paste, SCI_PASTE);
    edit->addSeparator();
    editAction(tr("Select &All"), QKeySequence::SelectAll, &QLineEdit::selectAll, &QTextEdit::selectAll, SCI_SELECTALL);
    edit->addSeparator();
    // Commands of the code editor; the Markdown view does not have them.
    using CodeFn = std::function<void(EditorView*)>;
    auto codeAction = [this](QMenu* menu, const QString& text, const QKeySequence& keys, CodeFn fn) {
        return menu->addAction(text, keys, this, [this, fn] {
            DocumentTab* tab = currentDocument();
            if (tab && !tab->isMarkdownView()) fn(tab->editor());
        });
    };
    codeAction(edit, tr("Toggle &Comment"), QKeySequence(Qt::CTRL | Qt::Key_Slash), &EditorView::toggleComment);

    // Sublime's keys (U-08). On macOS Qt::CTRL is Cmd and Qt::META is Control.
    using K = QKeySequence;
#ifdef Q_OS_MACOS
    const K deleteLine(Qt::META | Qt::SHIFT | Qt::Key_K);
    const K moveUp(Qt::META | Qt::CTRL | Qt::Key_Up), moveDown(Qt::META | Qt::CTRL | Qt::Key_Down);
    const K foldKeys(Qt::CTRL | Qt::ALT | Qt::Key_BracketLeft), unfoldKeys(Qt::CTRL | Qt::ALT | Qt::Key_BracketRight);
    const K matchingBracket(Qt::META | Qt::Key_M);
    const K allOccurrences(Qt::META | Qt::CTRL | Qt::Key_G);
    const K caretAbove(Qt::META | Qt::SHIFT | Qt::Key_Up), caretBelow(Qt::META | Qt::SHIFT | Qt::Key_Down);
#else
    const K deleteLine(Qt::CTRL | Qt::SHIFT | Qt::Key_K);
    const K moveUp(Qt::CTRL | Qt::SHIFT | Qt::Key_Up), moveDown(Qt::CTRL | Qt::SHIFT | Qt::Key_Down);
    const K foldKeys(Qt::CTRL | Qt::SHIFT | Qt::Key_BracketLeft), unfoldKeys(Qt::CTRL | Qt::SHIFT | Qt::Key_BracketRight);
    const K matchingBracket(Qt::CTRL | Qt::Key_M);
    const K allOccurrences(Qt::ALT | Qt::Key_F3);
    const K caretAbove(Qt::CTRL | Qt::ALT | Qt::Key_Up), caretBelow(Qt::CTRL | Qt::ALT | Qt::Key_Down);
#endif

    // E-05.
    QMenu* line = edit->addMenu(tr("&Line"));
    codeAction(line, tr("&Indent"), K(Qt::CTRL | Qt::Key_BracketRight), &EditorView::indentLines);
    codeAction(line, tr("&Unindent"), K(Qt::CTRL | Qt::Key_BracketLeft), &EditorView::outdentLines);
    line->addSeparator();
    codeAction(line, tr("&Duplicate Line"), K(Qt::CTRL | Qt::SHIFT | Qt::Key_D), &EditorView::duplicateLines);
    codeAction(line, tr("D&elete Line"), deleteLine, &EditorView::deleteLines);
    codeAction(line, tr("&Join Lines"), K(Qt::CTRL | Qt::Key_J), &EditorView::joinLines);
    line->addSeparator();
    codeAction(line, tr("Move Line &Up"), moveUp, [](EditorView* e) { e->moveLines(-1); });
    codeAction(line, tr("Move Line Do&wn"), moveDown, [](EditorView* e) { e->moveLines(1); });
    line->addSeparator();
    codeAction(line, tr("Insert Line &Before"), K(Qt::CTRL | Qt::SHIFT | Qt::Key_Return), [](EditorView* e) { e->insertLine(true); });
    codeAction(line, tr("Insert Line &After"), K(Qt::CTRL | Qt::Key_Return), [](EditorView* e) { e->insertLine(false); });
    // E-07.
    QMenu* folding = edit->addMenu(tr("Code &Folding"));
    codeAction(folding, tr("&Fold"), foldKeys, &EditorView::fold);
    codeAction(folding, tr("&Unfold"), unfoldKeys, &EditorView::unfold);
    codeAction(folding, tr("Fold &All"), K(Qt::CTRL | Qt::Key_K, Qt::CTRL | Qt::Key_1), &EditorView::foldAll);
    codeAction(folding, tr("Unfold A&ll"), K(Qt::CTRL | Qt::Key_K, Qt::CTRL | Qt::Key_J), &EditorView::unfoldAll);
    // E-06.
    codeAction(edit, tr("Go to &Matching Bracket"), matchingBracket, &EditorView::goToMatchingBracket);

    // E-02. Esc goes back to a single selection (Scintilla's own key).
    QMenu* selection = menuBar()->addMenu(tr("&Selection"));
    codeAction(selection, tr("Add &Next Occurrence"), K(Qt::CTRL | Qt::Key_D), &EditorView::addNextOccurrence);
    codeAction(selection, tr("&Skip Occurrence"), K(Qt::CTRL | Qt::Key_K, Qt::CTRL | Qt::Key_D), &EditorView::skipOccurrence);
    codeAction(selection, tr("Select All &Occurrences"), allOccurrences, &EditorView::selectAllOccurrences);
    selection->addSeparator();
    codeAction(selection, tr("Split into &Lines"), K(Qt::CTRL | Qt::SHIFT | Qt::Key_L), &EditorView::splitSelectionIntoLines);
    codeAction(selection, tr("Add Caret &Above"), caretAbove, [](EditorView* e) { e->addCaret(-1); });
    codeAction(selection, tr("Add Caret &Below"), caretBelow, [](EditorView* e) { e->addCaret(1); });
    selection->addSeparator();
    codeAction(selection, tr("Expand to Li&ne"), K(Qt::CTRL | Qt::Key_L), &EditorView::expandSelectionToLine);

#ifdef Q_OS_MACOS
    const QKeySequence findNext(Qt::CTRL | Qt::Key_G);
    const QKeySequence findPrevious(Qt::CTRL | Qt::SHIFT | Qt::Key_G);
    const QKeySequence replace(Qt::CTRL | Qt::ALT | Qt::Key_F);
    const QKeySequence goToLine(Qt::META | Qt::Key_G);  // the Control key: Cmd+G is Find Next
#else
    const QKeySequence findNext(Qt::Key_F3);
    const QKeySequence findPrevious(Qt::SHIFT | Qt::Key_F3);
    const QKeySequence replace(Qt::CTRL | Qt::Key_H);
    const QKeySequence goToLine(Qt::CTRL | Qt::Key_G);
#endif
    QMenu* find = menuBar()->addMenu(tr("F&ind"));
    find->addAction(tr("&Find…"), QKeySequence::Find, this, [this] { findBar()->showFind(); });
    find->addAction(tr("Find &Next"), findNext, this, [this] {
        if (findBar()->findField()->text().isEmpty()) findBar()->showFind();
        else findBar()->findNext();
    });
    find->addAction(tr("Find &Previous"), findPrevious, this, [this] {
        if (findBar()->findField()->text().isEmpty()) findBar()->showFind();
        else findBar()->findPrevious();
    });
    find->addAction(tr("&Replace…"), replace, this, [this] { findBar()->showReplace(); });
    find->addSeparator();
    find->addAction(tr("&Go to Line…"), goToLine, this, [this] { goToLineBar()->open(); });

    QMenu* view = menuBar()->addMenu(tr("&View"));
    viewMenu_ = view;
    viewTabsSeparator_ = view->addSeparator();  // the status bar's menus go before it
    // MD-06, MD-11.
    view->addAction(tr("Toggle &Markdown Preview"), QKeySequence(Qt::CTRL | Qt::Key_E), this, [this] { toggleMarkdownMode(); });
    QAction* outlineAction = view->addAction(tr("&Outline"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_O), this, [this] {
        QDockWidget* panel = outlinePanel();
        panel->setVisible(panel->isHidden());
        if (!panel->isHidden()) refreshOutline();
    });
    Q_UNUSED(outlineAction);
    view->addSeparator();
    // U-04: zoom, for every document, until the window closes (the size itself is a setting).
    QAction* zoomIn = view->addAction(tr("Zoom &In"), this, [this] { setZoom(zoom_ + 1); });
    zoomIn->setShortcuts({QKeySequence::ZoomIn, QKeySequence(Qt::CTRL | Qt::Key_Equal)});
    view->addAction(tr("Zoom &Out"), QKeySequence::ZoomOut, this, [this] { setZoom(zoom_ - 1); });
    view->addAction(tr("&Actual Size"), QKeySequence(Qt::CTRL | Qt::Key_0), this, [this] { setZoom(0); });
    view->addSeparator();
    view->addAction(tr("&Next Tab"), QKeySequence::NextChild, this, [this] {
        if (tabs_->count() > 1) tabs_->setCurrentIndex((tabs_->currentIndex() + 1) % tabs_->count());
    });
    view->addAction(tr("&Previous Tab"), QKeySequence::PreviousChild, this, [this] {
        if (tabs_->count() > 1) tabs_->setCurrentIndex((tabs_->currentIndex() + tabs_->count() - 1) % tabs_->count());
    });
}

DocumentTab* MainWindow::addTab() {
    auto* tab = new DocumentTab(tabs_);
    tab->applySettings(settings_->settings(), theme_, zoom_);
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
    connect(tab, &DocumentTab::linkActivated, this, [this, tab](const QString& url) { openLink(tab, url); });
    connect(tab, &DocumentTab::loadFinished, this, [this, tab](bool ok, const QString& error) {
        if (ok) return;
        showError(tr("Open File"), tr("Cannot open %1:\n%2").arg(tab->fileName(), error));
        // A tab opened for this file goes away; one that had a document keeps it.
        if (tab->isPristine()) closeTab(tab);
        else updateTabTitles();
    });
    const int index = tabs_->currentIndex() + 1;  // next to the current tab, as in Sublime
    tabs_->insertTab(index, tab, tab->fileName());
    emit documentAdded(tab);
    return tab;
}

DocumentTab* MainWindow::newDocument() {
    DocumentTab* tab = addTab();
    tab->startNew();
    tabs_->setCurrentWidget(tab);
    tab->setFocus();
    updateTabTitles();
    return tab;
}

DocumentTab* MainWindow::findTab(const QString& absolutePath) const {
    for (DocumentTab* tab : documents())
        if ((!tab->isUntitled() && tab->path() == absolutePath) || tab->loadingPath() == absolutePath) return tab;
    return nullptr;
}

bool MainWindow::openFile(const QString& path) {
    const QFileInfo info(path);
    const QString absolute = info.absoluteFilePath();
    if (DocumentTab* open = findTab(absolute)) {
        tabs_->setCurrentWidget(open);
        open->setFocus();
        return true;
    }
    if (info.isDir()) {
        showError(tr("Open File"), tr("%1 is a folder.").arg(QDir::toNativeSeparators(absolute)));
        return false;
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
        DocumentTab::LoadResult result = tab->load(absolute, &error);
        if (result == DocumentTab::LoadResult::Binary) {
            if (askOpenBinary(absolute))
                result = tab->load(absolute, &error, true);
            else
                ok = false;  // declined: nothing to report
        }
        if (ok && result != DocumentTab::LoadResult::Ok && result != DocumentTab::LoadResult::Loading) {
            showError(tr("Open File"), tr("Cannot open %1:\n%2").arg(QDir::toNativeSeparators(absolute), error));
            ok = false;
        }
    }
    if (!ok) {
        if (created) {
            tabs_->removeTab(tabs_->indexOf(tab));
            tab->deleteLater();
        }
        return false;
    }
    applyRememberedMarkdownMode(tab);
    tabs_->setCurrentWidget(tab);
    tab->setFocus();
    updateTabTitles();
    updateTitle();
    return true;
}

void MainWindow::openFiles(const QStringList& paths) {
    for (const QString& path : paths) openFile(path);
}

bool MainWindow::save(DocumentTab* tab) {
    return tab->isUntitled() ? saveAs(tab) : writeTo(tab, tab->path());
}

bool MainWindow::saveAs(DocumentTab* tab) {
    const QString path = askSavePath(tab);
    if (path.isEmpty()) return false;
    if (DocumentTab* other = findTab(QFileInfo(path).absoluteFilePath()); other && other != tab) {
        showError(tr("Save As"), tr("%1 is open in another tab.").arg(QDir::toNativeSeparators(path)));
        return false;
    }
    return writeTo(tab, path);
}

bool MainWindow::saveAll() {
    for (DocumentTab* tab : documents()) {
        if (!tab->isModified() || tab->isLoading()) continue;
        tabs_->setCurrentWidget(tab);  // so that a dialog shows which file it is about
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
    if (result != DocumentTab::SaveResult::Ok) {
        showError(tr("Save"), tr("Cannot save %1:\n%2").arg(QDir::toNativeSeparators(path), error));
        return false;
    }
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
        tabs_->setCurrentWidget(tab);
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

void MainWindow::restoreDocuments(const QList<RecoveredDocument>& recovered) {
    for (const RecoveredDocument& doc : recovered) {
        DocumentTab* current = currentDocument();
        DocumentTab* tab = current && current->isPristine() ? current : addTab();
        tab->restore(doc.path, doc.format, doc.language, doc.text, doc.stamp);
        tab->infoBar()->showMessage(tr("Unsaved changes recovered after PlumaCode closed unexpectedly."),
                                    {{tr("OK"), nullptr}});
        tabs_->setCurrentWidget(tab);
        checkDisk(tab);  // the file may have changed since
    }
    updateTabTitles();
    updateTitle();
}

void MainWindow::syncWatchedFiles() {
    QStringList wanted;
    for (DocumentTab* tab : documents())
        if (!tab->isUntitled() && QFileInfo::exists(tab->path())) wanted.append(tab->path());
    const QStringList watched = watcher_->files();
    QStringList stale;
    for (const QString& path : watched)
        if (!wanted.contains(path)) stale.append(path);
    if (!stale.isEmpty()) watcher_->removePaths(stale);
    QStringList added;
    for (const QString& path : wanted)
        if (!watched.contains(path)) added.append(path);
    if (!added.isEmpty()) watcher_->addPaths(added);
}

void MainWindow::checkAllDisks() {
    for (DocumentTab* tab : documents()) checkDisk(tab);
    syncWatchedFiles();
}

// F-05: an unmodified document follows its file; a modified one asks, without blocking.
void MainWindow::checkDisk(DocumentTab* tab) {
    if (tab->isLoading()) return;
    switch (tab->checkDisk()) {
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
    rememberMarkdownMode(tab);
    tabs_->removeTab(tabs_->indexOf(tab));
    tab->deleteLater();
    if (tabs_->count() == 0) newDocument();
}

bool MainWindow::confirmClose(DocumentTab* tab) {
    if (!tab->isModified()) return true;
    tabs_->setCurrentWidget(tab);
    switch (askToSave(tab)) {
    case Answer::Save: return save(tab);
    case Answer::Discard: return true;
    case Answer::Cancel: return false;
    }
    return false;
}

bool MainWindow::closeTab(DocumentTab* tab) {
    if (!tab || !confirmClose(tab)) return false;
    discardTab(tab);  // the window always keeps a document
    return true;
}

DocumentTab* MainWindow::currentDocument() const {
    return qobject_cast<DocumentTab*>(tabs_->currentWidget());
}

QList<DocumentTab*> MainWindow::documents() const {
    QList<DocumentTab*> list;
    for (int i = 0; i < tabs_->count(); ++i)
        if (auto* tab = qobject_cast<DocumentTab*>(tabs_->widget(i))) list.append(tab);
    return list;
}

FindBar* MainWindow::findBar() {
    if (!findBar_) {
        findBar_ = new FindBar(this);
        central_->addWidget(findBar_);
        DocumentTab* tab = currentDocument();
        findBar_->setTarget(tab ? tab->textTarget() : nullptr);
    }
    return findBar_;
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

void MainWindow::currentChanged() {
    DocumentTab* tab = currentDocument();
    if (tab) checkDisk(tab);
    statusBar_->setDocument(tab);
    TextTarget* target = tab ? tab->textTarget() : nullptr;
    if (findBar_) findBar_->setTarget(target);
    if (goToLineBar_) goToLineBar_->setTarget(target);
    if (outline_ && !outline_->isHidden()) refreshOutline();
    if (tab && !(findBar_ && findBar_->isVisible())) tab->setFocus();
    updateTitle();
}

// Tab titles: the file name, its folder when two open files share a name, and "●" when the
// document has unsaved changes.
void MainWindow::updateTabTitles() {
    const QList<DocumentTab*> tabs = documents();
    QHash<QString, int> names;
    for (DocumentTab* tab : tabs) ++names[tab->fileName()];
    for (DocumentTab* tab : tabs) {
        QString title = tab->fileName();
        if (!tab->isUntitled() && names.value(title) > 1)
            title += QStringLiteral(" — ") + QFileInfo(tab->path()).dir().dirName();
        if (tab->isModified()) title += QStringLiteral(" ●");
        const int index = tabs_->indexOf(tab);
        if (tabs_->tabText(index) != title) tabs_->setTabText(index, title);
        tabs_->setTabToolTip(index, tab->isUntitled() ? QString() : QDir::toNativeSeparators(tab->path()));
    }
}

void MainWindow::updateTitle() {
    DocumentTab* tab = currentDocument();
    if (!tab) {
        setWindowTitle(QStringLiteral("PlumaCode"));
        return;
    }
    setWindowFilePath(tab->path());
    setWindowModified(tab->isModified());
    setWindowTitle(tab->fileName() + QStringLiteral("[*] — PlumaCode"));
}

void MainWindow::closeEvent(QCloseEvent* event) {
    for (DocumentTab* tab : documents()) {
        if (!confirmClose(tab)) {
            event->ignore();
            return;
        }
    }
    event->accept();
}

void MainWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (!localFiles(event->mimeData()).isEmpty()) event->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent* event) {
    const QStringList files = localFiles(event->mimeData());
    if (files.isEmpty()) return;
    event->acceptProposedAction();
    openFiles(files);
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
    if (watched == tabs_->tabBar()) {
        if (event->type() == QEvent::MouseButtonRelease) {
            auto* mouse = static_cast<QMouseEvent*>(event);
            if (mouse->button() == Qt::MiddleButton) {
                const int index = tabs_->tabBar()->tabAt(mouse->position().toPoint());
                if (index >= 0) closeTab(qobject_cast<DocumentTab*>(tabs_->widget(index)));
                return true;
            }
        }
        return QMainWindow::eventFilter(watched, event);
    }
    // F-02: files dropped on an editor are opened, not inserted as text.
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

bool MainWindow::askOpenBinary(const QString& path) {
    QMessageBox box(QMessageBox::Warning, tr("Open File"),
                    tr("%1 looks like a binary file.").arg(QFileInfo(path).fileName()), QMessageBox::Cancel, this);
    box.setInformativeText(tr("Opening it as text may show unreadable characters, and saving it may damage it."));
    QPushButton* open = box.addButton(tr("Open Anyway"), QMessageBox::AcceptRole);
    box.setDefaultButton(QMessageBox::Cancel);
    box.exec();
    return box.clickedButton() == open;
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
    const QString start = tab->isUntitled() ? QDir::homePath() + QLatin1Char('/') + tab->fileName() : tab->path();
    return QFileDialog::getSaveFileName(this, tr("Save As"), start);
}

QStringList MainWindow::askOpenPaths() {
    QString dir;
    if (DocumentTab* tab = currentDocument(); tab && !tab->isUntitled()) dir = QFileInfo(tab->path()).absolutePath();
    return QFileDialog::getOpenFileNames(this, tr("Open File"), dir);
}

void MainWindow::showError(const QString& title, const QString& text) {
    QMessageBox::warning(this, title, text);
}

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

#include <QStyleHints>

#include "app/SettingsStore.h"
#include "editor/EditorView.h"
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
    for (DocumentTab* tab : documents()) tab->editor()->setZoom(zoom_);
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

    // Edit actions go to the find field when it has the focus, else to the document.
    auto* edit = menuBar()->addMenu(tr("&Edit"));
    auto editAction = [this, edit](const QString& text, const QKeySequence& keys,
                                   std::function<void(QLineEdit*)> field, int message) {
        edit->addAction(text, keys, this, [this, field, message] {
            if (auto* line = qobject_cast<QLineEdit*>(QApplication::focusWidget())) field(line);
            else if (DocumentTab* tab = currentDocument()) tab->editor()->send(message);
        });
    };
    editAction(tr("&Undo"), QKeySequence::Undo, &QLineEdit::undo, SCI_UNDO);
    editAction(tr("&Redo"), QKeySequence::Redo, &QLineEdit::redo, SCI_REDO);
    edit->addSeparator();
    editAction(tr("Cu&t"), QKeySequence::Cut, &QLineEdit::cut, SCI_CUT);
    editAction(tr("&Copy"), QKeySequence::Copy, &QLineEdit::copy, SCI_COPY);
    editAction(tr("&Paste"), QKeySequence::Paste, &QLineEdit::paste, SCI_PASTE);
    edit->addSeparator();
    editAction(tr("Select &All"), QKeySequence::SelectAll, &QLineEdit::selectAll, SCI_SELECTALL);
    edit->addSeparator();
    edit->addAction(tr("Toggle &Comment"), QKeySequence(Qt::CTRL | Qt::Key_Slash), this, [this] {
        if (DocumentTab* tab = currentDocument()) tab->editor()->toggleComment();
    });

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
    // Zooming one editor with the mouse wheel zooms them all.
    connect(tab->editor(), &ScintillaEditBase::zoom, this, [this](int points) {
        if (points != zoom_) setZoom(points);
    });
    connect(tab, &DocumentTab::modifiedChanged, this, [this] {
        updateTabTitles();
        updateTitle();
    });
    connect(tab, &DocumentTab::formatChanged, this, [this] {
        updateTabTitles();  // the path may have changed (Save As)
        updateTitle();
        syncWatchedFiles();
    });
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
        findBar_->setEditor(tab ? tab->editor() : nullptr);
    }
    return findBar_;
}

GoToLineBar* MainWindow::goToLineBar() {
    if (!goToLineBar_) {
        goToLineBar_ = new GoToLineBar(this);
        central_->insertWidget(1, goToLineBar_);
        DocumentTab* tab = currentDocument();
        goToLineBar_->setEditor(tab ? tab->editor() : nullptr);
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
    EditorView* editor = tab ? tab->editor() : nullptr;
    if (findBar_) findBar_->setEditor(editor);
    if (goToLineBar_) goToLineBar_->setEditor(editor);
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
        if (!localFiles(drag->mimeData()).isEmpty()) {
            drag->acceptProposedAction();
            return true;
        }
        break;
    }
    case QEvent::Drop: {
        auto* drop = static_cast<QDropEvent*>(event);
        const QStringList files = localFiles(drop->mimeData());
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

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "ui/git/RepositoryWindow.h"

#include <QAction>
#include <QApplication>
#include <QDesktopServices>
#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QHash>
#include <QImageReader>
#include <QLabel>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QShortcut>
#include <QSplitter>
#include <QStatusBar>
#include <QToolBar>
#include <QTreeWidget>
#include <QUrl>

#include "editor/EditorView.h"
#include "git/GitRepository.h"
#include "git/GitRunner.h"
#include "ui/Chrome.h"
#include "ui/QuickPanel.h"
#include "ui/git/ChangesView.h"
#include "ui/git/DiffView.h"
#include "ui/git/GitSideBar.h"

using namespace plumacode;

namespace {

QHash<const GitRepository*, QPointer<RepositoryWindow>>& windows() {
    static QHash<const GitRepository*, QPointer<RepositoryWindow>> open;
    return open;
}

bool isImage(const QString& path) {
    static const QStringList kinds{QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("jpeg"), QStringLiteral("gif"),
                                   QStringLiteral("bmp"), QStringLiteral("webp"), QStringLiteral("ico")};
    return kinds.contains(QFileInfo(path).suffix().toLower());
}

}  // namespace

RepositoryWindow::RepositoryWindow(GitRepository* repository, QWidget* parent) : QMainWindow(parent), repository_(repository) {
    setAttribute(Qt::WA_DeleteOnClose);
    setObjectName(QStringLiteral("repositoryWindow"));
    windows().insert(repository, this);

    QToolBar* tools = addToolBar(tr("Repository"));
    tools->setObjectName(QStringLiteral("gitToolBar"));
    tools->setMovable(false);
    tools->setToolButtonStyle(Qt::ToolButtonTextOnly);
    QAction* refresh = tools->addAction(tr("&Refresh"), this, [this] {
        if (repository_) repository_->refreshNow();
    });
    refresh->setShortcuts({QKeySequence::Refresh, QKeySequence(Qt::CTRL | Qt::Key_R)});
    refresh->setToolTip(tr("Read the repository again"));
    QAction* switchBranch = tools->addAction(tr("&Switch Branch…"), this, [this] { pickBranch(this, picker_, repository_); });
    switchBranch->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_B));
    switchBranch->setToolTip(tr("Check out another branch"));
    QAction* openFolder = tools->addAction(tr("Open in &Editor"), this, [this] {
        if (repository_) emit openRequested(repository_->root(), 0);
    });
    openFolder->setToolTip(tr("Open the repository's folder in an editor window"));
    auto* spacer = new QWidget(tools);
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    tools->addWidget(spacer);
    branchLabel_ = new QLabel(tools);
    branchLabel_->setObjectName(QStringLiteral("gitBranch"));
    branchLabel_->setContentsMargins(8, 0, 8, 0);
    tools->addWidget(branchLabel_);

    splitter_ = new QSplitter(Qt::Horizontal, this);
    sideBar_ = new GitSideBar(splitter_);
    changes_ = new ChangesView(splitter_);
    diff_ = new DiffView(splitter_);
    splitter_->addWidget(sideBar_);
    splitter_->addWidget(changes_);
    splitter_->addWidget(diff_);
    splitter_->setStretchFactor(0, 0);
    splitter_->setStretchFactor(1, 1);
    splitter_->setStretchFactor(2, 3);
    splitter_->setSizes({220, 320, 660});
    splitter_->setChildrenCollapsible(false);
    setCentralWidget(splitter_);
    statusBar();
    resize(1200, 760);

    connect(sideBar_, &GitSideBar::checkoutRequested, this, [this](const QString& b) { checkout(this, repository_, b, false); });
    connect(sideBar_, &GitSideBar::checkoutRemoteRequested, this, [this](const QString& b) { checkout(this, repository_, b, true); });
    connect(changes_, &ChangesView::fileChosen, this, &RepositoryWindow::showFile);
    connect(changes_, &ChangesView::nothingChosen, diff_, &DiffView::clear);
    connect(changes_, &ChangesView::openRequested, this, [this](const QString& path) {
        if (repository_) emit openRequested(QDir(repository_->root()).filePath(path), 0);
    });
    connect(changes_, &ChangesView::revealRequested, this, [this](const QString& path) {
        if (repository_) reveal(QDir(repository_->root()).filePath(path));
    });
    connect(diff_, &DiffView::openRequested, this, [this](const QString& path, int line) {
        if (repository_ && !path.isEmpty()) emit openRequested(QDir(repository_->root()).filePath(path), line);
    });
    connect(diff_, &DiffView::optionsChanged, this, &RepositoryWindow::reloadDiff);
    connect(repository, &GitRepository::changed, this, &RepositoryWindow::repositoryChanged);
    connect(repository->runner(), &GitRunner::writingChanged, this, [this](bool writing) {
        if (writing) statusBar()->showMessage(tr("Working…"));
        else if (statusBar()->currentMessage() == tr("Working…")) statusBar()->clearMessage();
    });
    // K-03: F6 goes from zone to zone (branches, files, changes); Esc from the changes back.
    auto* next = new QShortcut(QKeySequence(Qt::Key_F6), this);
    connect(next, &QShortcut::activated, this, [this] { cycleFocus(1); });
    auto* previous = new QShortcut(QKeySequence(Qt::SHIFT | Qt::Key_F6), this);
    connect(previous, &QShortcut::activated, this, [this] { cycleFocus(-1); });

    if (repository->loaded()) repositoryChanged();
    changes_->list()->setFocus();
}

RepositoryWindow::~RepositoryWindow() {
    for (auto it = windows().begin(); it != windows().end();) {
        if (!it.value() || it.value() == this) it = windows().erase(it);
        else ++it;
    }
}

RepositoryWindow* RepositoryWindow::of(const GitRepository* repository) { return windows().value(repository); }

void RepositoryWindow::setAppearance(const Theme& theme, const QString& fontFamily, double fontSize) {
    const QString sheet = chrome::styleSheet(theme.ui);
    if (sheet != styleSheet()) setStyleSheet(sheet);
    diff_->setAppearance(theme, fontFamily, fontSize);
    changes_->setColours(theme);
}

bool RepositoryWindow::event(QEvent* event) {
    // Back from another program (a terminal, the editor): what changed there is shown.
    if (event->type() == QEvent::WindowActivate && repository_) repository_->refresh();
    return QMainWindow::event(event);
}

void RepositoryWindow::cycleFocus(int step) {
    const QList<QWidget*> zones{sideBar_->tree(), changes_->list(), diff_->editor()};
    qsizetype at = -1;
    for (qsizetype i = 0; i < zones.size(); ++i)
        if (zones[i]->isAncestorOf(QApplication::focusWidget()) || zones[i] == QApplication::focusWidget()) at = i;
    zones[(at + step + zones.size()) % zones.size()]->setFocus(Qt::TabFocusReason);
}

void RepositoryWindow::repositoryChanged() {
    if (!repository_) return;
    const gitparse::Status& status = repository_->status();
    const QString branch = status.branch.isEmpty() ? tr("detached at %1").arg(status.oid.left(7)) : status.branch;
    setWindowTitle(tr("%1 — %2").arg(repository_->name(), branch));
    QString label = QStringLiteral("⎇ ") + branch;
    if (status.ahead > 0) label += QStringLiteral("  ↑%1").arg(status.ahead);
    if (status.behind > 0) label += QStringLiteral("  ↓%1").arg(status.behind);
    branchLabel_->setText(label);
    branchLabel_->setToolTip(status.upstream.isEmpty() ? tr("The branch follows no remote branch")
                                                       : tr("Follows %1").arg(status.upstream));
    sideBar_->update(*repository_);
    const auto before = changes_->currentFile();
    changes_->setFiles(status.files);
    if (!repository_->lastError().isEmpty()) statusBar()->showMessage(repository_->lastError());
    // The file shown may have changed again.
    if (const auto now = changes_->currentFile()) showFile(*now);
    else if (!before) changes_->chooseFirst();  // nothing chosen yet: the first file, as Tower
}

void RepositoryWindow::showFile(const gitparse::FileChange& file) {
    if (!repository_) return;
    const int request = ++diffRequest_;
    const QPointer<RepositoryWindow> self(this);
    if (isImage(file.path)) {
        const QString full = QDir(repository_->root()).filePath(file.path);
        const QImage after = file.letter() == 'D' ? QImage() : QImage(full);
        if (file.untracked || file.letter() == 'A') {
            diff_->showImages(file.path, {}, after);
            return;
        }
        repository_->headVersion(file.originalPath.isEmpty() ? file.path : file.originalPath,
                                 [self, request, file, after](const QByteArray& bytes, bool) {
            if (!self || request != self->diffRequest_) return;
            self->diff_->showImages(file.path, QImage::fromData(bytes), after);
        });
        return;
    }
    GitRepository::DiffOptions options;
    options.context = diff_->context();
    options.ignoreWhitespace = diff_->ignoreWhitespace();
    repository_->diff(file, options, [self, request, file](const QList<gitparse::FileDiff>& diff, bool truncated, const QString& error) {
        if (!self || request != self->diffRequest_) return;
        if (!error.isEmpty()) self->diff_->showMessage(file.path, error);
        else if (file.submodule) self->diff_->showMessage(file.path, tr("A submodule: its own commits changed."));
        else self->diff_->showDiff(file.path, diff, truncated);
    });
}

void RepositoryWindow::reloadDiff() {
    if (const auto file = changes_->currentFile()) showFile(*file);
}

void RepositoryWindow::checkout(QWidget* parent, GitRepository* repository, const QString& branch, bool remote) {
    if (!repository) return;
    if (!remote && branch == repository->branch()) return;
    const QPointer<QWidget> window(parent);
    const QPointer<GitRepository> repo(repository);
    auto run = std::make_shared<std::function<void(bool)>>();
    *run = [window, repo, branch, remote, run](bool stash) {
        if (!repo) return;
        auto done = [window, repo, branch, remote, run](const GitRepository::Outcome& outcome) {
            if (outcome.blockedByChanges) {
                auto* box = new QMessageBox(QMessageBox::Question, tr("Switch Branch"),
                                            tr("Your changes in the working copy would be overwritten by %1.").arg(branch), QMessageBox::NoButton,
                                            window);
                box->setObjectName(QStringLiteral("gitStashQuestion"));
                box->setInformativeText(tr("PlumaCode can keep them in a stash, switch, and put them back on %1.").arg(branch));
                box->setToolTip(outcome.message);
                QPushButton* stash = box->addButton(tr("&Stash and Switch"), QMessageBox::AcceptRole);
                box->addButton(QMessageBox::Cancel);
                box->setDefaultButton(stash);
                box->setAttribute(Qt::WA_DeleteOnClose);
                QObject::connect(box, &QMessageBox::finished, box, [box, stash, run] {
                    if (box->clickedButton() == stash) (*run)(true);
                });
                box->open();
                return;
            }
            auto* status = window ? window->findChild<QStatusBar*>() : nullptr;
            if (!outcome.ok) {
                auto* box = new QMessageBox(QMessageBox::Warning, tr("Switch Branch"), tr("Could not switch to %1.").arg(branch),
                                            QMessageBox::Ok, window);
                box->setObjectName(QStringLiteral("gitError"));
                box->setInformativeText(outcome.message);
                box->setAttribute(Qt::WA_DeleteOnClose);
                box->open();
            } else if (!outcome.message.isEmpty()) {
                auto* box = new QMessageBox(QMessageBox::Information, tr("Switch Branch"), outcome.message, QMessageBox::Ok, window);
                box->setObjectName(QStringLiteral("gitNote"));
                box->setAttribute(Qt::WA_DeleteOnClose);
                box->open();
            } else if (status) {
                status->showMessage(tr("Switched to %1").arg(remote && repo ? repo->localFor(branch) : branch), 5000);
            }
        };
        if (remote) repo->checkoutRemote(branch, stash, done);
        else repo->switchBranch(branch, stash, done);
    };
    (*run)(false);
}

void RepositoryWindow::pickBranch(QWidget* window, QPointer<QuickPanel>& panel, GitRepository* repository) {
    if (!repository || !window) return;
    if (!panel) panel = new QuickPanel(window);
    // The names, in the order shown: local branches, then remote ones with no local one.
    auto names = std::make_shared<QList<std::pair<QString, bool>>>();
    QList<QuickPanel::Item> items;
    for (const gitparse::Ref& ref : repository->refs()) {
        if (ref.kind != gitparse::Ref::Kind::Local) continue;
        QStringList detail;
        if (ref.head) detail << tr("current");
        if (ref.ahead > 0) detail << QStringLiteral("↑%1").arg(ref.ahead);
        if (ref.behind > 0) detail << QStringLiteral("↓%1").arg(ref.behind);
        items.append({ref.name, detail.join(u' '), int(names->size()), ref.head ? 1 : 0, int(ref.name.lastIndexOf(u'/') + 1)});
        names->append({ref.name, false});
    }
    for (const gitparse::Ref& ref : repository->refs()) {
        if (ref.kind != gitparse::Ref::Kind::Remote || !repository->localFor(ref.name).isEmpty()) continue;
        items.append({ref.name, tr("remote"), int(names->size()), 0, int(ref.name.lastIndexOf(u'/') + 1)});
        names->append({ref.name, true});
    }
    QObject::disconnect(panel, &QuickPanel::accepted, nullptr, nullptr);
    const QPointer<GitRepository> repo(repository);
    QObject::connect(panel, &QuickPanel::accepted, window, [window, repo, names](int id) {
        if (id < 0 || id >= names->size()) return;
        checkout(window, repo, names->at(id).first, names->at(id).second);
    });
    panel->open(items, tr("Branch"));
}

void RepositoryWindow::reveal(const QString& path) {
#if defined(Q_OS_MACOS)
    QProcess::startDetached(QStringLiteral("/usr/bin/open"), {QStringLiteral("-R"), path});
#elif defined(Q_OS_WIN)
    QProcess::startDetached(QStringLiteral("explorer.exe"), {QStringLiteral("/select,") + QDir::toNativeSeparators(path)});
#else
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
#endif
}

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/SideBar.h"

#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDrag>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QTimer>
#include <QFileInfo>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMap>
#include <QMenu>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QUrl>
#include <QPainter>
#include <QStyledItemDelegate>
#include <QTreeView>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <memory>

#include "fs/FileSystem.h"
#include "fs/Paths.h"
#include "ui/FileTreeModel.h"

namespace {

// MR-04: a repository's folder with its branch after the name, dimmed.
class BranchDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        QStyledItemDelegate::paint(painter, option, index);
        const QString branch = index.data(FileTreeModel::BranchRole).toString();
        if (branch.isEmpty()) return;
        QStyleOptionViewItem o(option);
        initStyleOption(&o, index);
        const QStyle* style = o.widget ? o.widget->style() : QApplication::style();
        const QRect text = style->subElementRect(QStyle::SE_ItemViewItemText, &o, o.widget);
        const int margin = style->pixelMetric(QStyle::PM_FocusFrameHMargin, nullptr, o.widget) + 1;
        const int x = text.left() + margin + o.fontMetrics.horizontalAdvance(o.text) + o.fontMetrics.horizontalAdvance(QStringLiteral("  "));
        const QRect room(x, text.top(), text.right() - margin - x, text.height());
        if (room.width() < o.fontMetrics.averageCharWidth() * 3) return;
        QColor colour = o.palette.color(o.state & QStyle::State_Selected ? QPalette::HighlightedText : QPalette::Text);
        colour.setAlphaF(0.5);
        painter->save();
        painter->setPen(colour);
        painter->setFont(o.font);
        painter->drawText(room, Qt::AlignLeft | Qt::AlignVCenter,
                          o.fontMetrics.elidedText(QStringLiteral("⎇ ") + branch, Qt::ElideRight, room.width()));
        painter->restore();
    }
};

// FT-02: the tree's paths in a drag, for another tree (a server's have no file: URL).
const QString kPathsMime = QStringLiteral("application/x-plumacode-paths");

// FT-02: the tree with drag and drop of its files: dragged to a folder they move there (with
// Option on macOS, Control elsewhere, they are copied), dragged out they are files (a local
// one opens in the editor, or goes to Finder); files dropped on it from elsewhere are copied.
// The model is not asked: the files move on disk and the tree lists them again.
class FileTreeView : public QTreeView {
public:
    using QTreeView::QTreeView;

    std::function<QStringList()> dragged;               // what a drag takes (the selection)
    std::function<QString(const QModelIndex&)> folderAt;  // where a drop there goes (none: nowhere)
    // `external`: the paths came from another program (or window).
    std::function<void(const QStringList& paths, const QString& folder, bool copy, bool external)> dropped;

protected:
    void startDrag(Qt::DropActions) override {
        const QStringList paths = dragged ? dragged() : QStringList();
        if (paths.isEmpty()) return;
        auto* mime = new QMimeData;
        mime->setData(kPathsMime, paths.join(u'\n').toUtf8());
        QList<QUrl> urls;
        for (const QString& path : paths)
            if (!plumacode::paths::isRemote(path)) urls.append(QUrl::fromLocalFile(path));
        if (!urls.isEmpty()) mime->setUrls(urls);
        auto* drag = new QDrag(this);
        drag->setMimeData(mime);
        dragging_ = paths;
        drag->exec(Qt::MoveAction | Qt::CopyAction, Qt::MoveAction);
        dragging_.clear();
        // Never removeRows(): what moved is listed again from the disk.
    }

    void dragEnterEvent(QDragEnterEvent* event) override {
        if (!pathsOf(event->mimeData()).isEmpty()) event->acceptProposedAction();
        else event->ignore();
    }

    void dragMoveEvent(QDragMoveEvent* event) override {
        const QModelIndex index = indexAt(event->position().toPoint());
        const QStringList paths = pathsOf(event->mimeData());
        const QString folder = folderAt ? folderAt(index) : QString();
        const bool onFolder = index.isValid() && static_cast<FileTreeModel*>(model())->isDir(index);
        setTarget(folder.isEmpty() || !index.isValid() ? QModelIndex() : onFolder ? index : index.parent(), folder);
        // A collapsed folder held over opens.
        if (index != hover_) {
            hover_ = index;
            if (!expandTimer_) {
                expandTimer_ = new QTimer(this);
                expandTimer_->setSingleShot(true);
                connect(expandTimer_, &QTimer::timeout, this, [this] {
                    if (hover_.isValid() && !isExpanded(hover_)) expand(hover_);
                });
            }
            expandTimer_->start(700);
        }
        if (folder.isEmpty() || paths.isEmpty() || !allowed(paths, folder)) {
            event->ignore();
            return;
        }
        if (!isOurs(event)) event->setDropAction(Qt::CopyAction);
        else event->setDropAction(event->proposedAction() == Qt::CopyAction ? Qt::CopyAction : Qt::MoveAction);
        event->accept();
    }

    void dragLeaveEvent(QDragLeaveEvent* event) override {
        setTarget({}, {});
        hover_ = QPersistentModelIndex();
        QTreeView::dragLeaveEvent(event);
    }

    void dropEvent(QDropEvent* event) override {
        const QString folder = target_;
        setTarget({}, {});
        hover_ = QPersistentModelIndex();
        const QStringList paths = pathsOf(event->mimeData());
        if (folder.isEmpty() || paths.isEmpty() || !allowed(paths, folder) || !dropped) {
            event->ignore();
            return;
        }
        const bool external = !isOurs(event);
        const bool copy = external || event->dropAction() == Qt::CopyAction;
        event->setDropAction(copy ? Qt::CopyAction : Qt::MoveAction);
        event->accept();
        // After the drag's own loop is over: the operation may ask things.
        QTimer::singleShot(0, this, [this, paths, folder, copy, external] { dropped(paths, folder, copy, external); });
    }

    void paintEvent(QPaintEvent* event) override {
        QTreeView::paintEvent(event);
        if (target_.isEmpty()) return;
        // The folder a drop goes to, framed (the whole tree for the root).
        QPainter painter(viewport());
        QColor colour = palette().color(QPalette::Highlight);
        painter.setPen(QPen(colour, 2));
        QRect rect = targetIndex_.isValid() ? visualRect(targetIndex_) : viewport()->rect();
        if (targetIndex_.isValid()) {
            rect.setLeft(0);
            rect.setRight(viewport()->width() - 1);
        }
        painter.drawRect(rect.adjusted(1, 1, -1, -1));
    }

private:
    QStringList dragging_;  // this tree's own drag, while it lasts
    QString target_;
    QPersistentModelIndex targetIndex_;
    QPersistentModelIndex hover_;
    QTimer* expandTimer_ = nullptr;

    bool isOurs(const QDropEvent* event) const { return event->source() == this; }

    static QStringList pathsOf(const QMimeData* mime) {
        if (mime->hasFormat(kPathsMime)) return QString::fromUtf8(mime->data(kPathsMime)).split(u'\n', Qt::SkipEmptyParts);
        QStringList out;
        for (const QUrl& url : mime->urls())
            if (url.isLocalFile()) out.append(QDir::cleanPath(url.toLocalFile()));
        return out;
    }

    // Not a folder into itself, nor (moving) where it already is.
    static bool allowed(const QStringList& paths, const QString& folder) {
        for (const QString& path : paths) {
            if (folder == path || folder.startsWith(path + u'/')) return false;
        }
        return true;
    }

    void setTarget(const QModelIndex& index, const QString& folder) {
        if (folder == target_ && index == targetIndex_) return;
        target_ = folder;
        targetIndex_ = index;
        viewport()->update();
    }
};

}  // namespace

SideBar::SideBar(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_StyledBackground);  // a theme's "ui" colours (ui/Chrome.h)
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    title_ = new QLabel(this);
    title_->setContentsMargins(8, 6, 8, 4);
    QFont bold = title_->font();
    bold.setBold(true);
    title_->setFont(bold);
    layout->addWidget(title_);

    model_ = new FileTreeModel(this);

    auto* view = new FileTreeView(this);
    tree_ = view;
    tree_->setModel(model_);
    tree_->setItemDelegate(new BranchDelegate(tree_));
    tree_->setHeaderHidden(true);
    tree_->setAccessibleName(tr("Folders"));
    tree_->setUniformRowHeights(true);
    tree_->setFrameShape(QFrame::NoFrame);
    tree_->setAnimated(false);
    tree_->setIndentation(14);
    tree_->setExpandsOnDoubleClick(false);
    tree_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    // FT-02: several selected (Command or Shift and a click), and dragged.
    tree_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    tree_->setDragEnabled(true);
    tree_->setAcceptDrops(true);
    tree_->setDragDropMode(QAbstractItemView::DragDrop);
    tree_->setDropIndicatorShown(false);
    view->dragged = [this] { return selectedPaths(); };
    view->folderAt = [this](const QModelIndex& index) -> QString {
        if (root_.isEmpty()) return {};
        if (!index.isValid()) return root_;
        const QString path = model_->filePath(index);
        return model_->isDir(index) ? path : plumacode::paths::parent(path);
    };
    view->dropped = [this](const QStringList& paths, const QString& folder, bool copying, bool external) {
        // FT-03: this machine's files onto a server's folder: sent there.
        if (external && plumacode::paths::isRemote(folder) &&
            std::none_of(paths.cbegin(), paths.cend(), [](const QString& p) { return plumacode::paths::isRemote(p); })) {
            upload(paths, folder);
            return;
        }
        if (copying) copy(paths, folder);
        else move(paths, folder);
    };
    tree_->installEventFilter(this);
    layout->addWidget(tree_);
    connect(tree_, &QTreeView::clicked, this, &SideBar::activate);
    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(tree_, &QTreeView::customContextMenuRequested, this, [this](const QPoint& pos) {
        if (root_.isEmpty()) return;
        // FT-01: on a file or a folder, its menu; below them (an empty folder is all that), the
        // root's, to make files in it.
        const QModelIndex index = tree_->indexAt(pos);
        if (index.isValid()) tree_->setCurrentIndex(index);
        QMenu menu(tree_);
        fillMenu(&menu, index.isValid() ? model_->filePath(index) : root_, !index.isValid() || model_->isDir(index));
        menu.exec(tree_->viewport()->mapToGlobal(pos));
    });
    connect(model_, &FileTreeModel::rootLoaded, this, &SideBar::rootLoaded);
    connect(model_, &FileTreeModel::directoryLoaded, this, [this](const QString& path) {
        if (!showFolder_.isEmpty() && path == showFolder_) {
            showFolder_.clear();
            reveal(std::exchange(showPath_, {}));
        }
    });
    connect(model_, &FileTreeModel::pathLoaded, this, [this](const QString& path) {
        if (path == revealing_) select(std::exchange(revealing_, {}));
        if (!expanding_.isEmpty() && path == expanding_.first()) {
            expanding_.removeFirst();
            if (const QModelIndex index = indexOf(path); index.isValid()) tree_->expand(index);
            expandNext();
        }
    });
    setMinimumWidth(120);
}

void SideBar::setRoot(const QString& folder) {
    if (folder != root_) undo_.clear();  // FT-03: another folder's
    root_ = folder;
    revealing_.clear();
    expanding_.clear();
    title_->setText(folder.isEmpty() ? QString() : plumacode::paths::fileName(folder));
    title_->setToolTip(plumacode::paths::display(folder));
    // A folder on a server is listed through its connection (phase 7).
    if (plumacode::FileSystem* fs = plumacode::FileSystem::forPath(folder); !folder.isEmpty() && fs != model_->fileSystem()) {
        model_->setRoot(QString());
        model_->setFileSystem(fs);
    }
    model_->setRoot(folder);
}

void SideBar::setFilter(const plumacode::FolderFilter& filter) {
    model_->setFilter(filter);
}

QModelIndex SideBar::indexOf(const QString& path) const {
    return model_->index(path);
}

QString SideBar::pathOf(const QModelIndex& index) const {
    return model_->filePath(index);
}

void SideBar::reveal(const QString& path) {
    revealing_ = path;
    model_->load(path);  // pathLoaded() comes now if the folders are listed already
}

QStringList SideBar::expandedFolders() const {
    QStringList out;
    std::function<void(const QModelIndex&)> walk = [&](const QModelIndex& parent) {
        for (int row = 0; row < model_->rowCount(parent); ++row) {
            const QModelIndex index = model_->index(row, 0, parent);
            if (!model_->isDir(index) || !tree_->isExpanded(index)) continue;
            const QString path = model_->filePath(index);
            if (path.startsWith(root_ + u'/')) out.append(path.mid(root_.size() + 1));
            walk(index);
        }
    };
    walk(QModelIndex());
    return out;
}

void SideBar::expandFolders(const QStringList& relative) {
    expanding_.clear();
    for (const QString& r : relative)
        if (!r.isEmpty() && !r.contains(QStringLiteral(".."))) expanding_.append(root_ + u'/' + r);
    expandNext();
}

void SideBar::expandNext() {
    // One at a time: the model lists the folders down to one path at a time.
    if (!expanding_.isEmpty() && revealing_.isEmpty()) model_->load(expanding_.first());
}

void SideBar::setRepositories(const QStringList& roots, const QHash<QString, QString>& branches) {
    repositoryRoots_ = roots;
    model_->setBranches(branches);
}

bool SideBar::inRepository(const QString& path) const {
    for (const QString& root : repositoryRoots_)
        if (path == root || path.startsWith(root + u'/')) return true;
    return false;
}

void SideBar::setStatus(const QHash<QString, QChar>& status, const QColor& modified, const QColor& added) {
    model_->setStatus(status, modified, added);
}

void SideBar::select(const QString& path) {
    const QModelIndex index = indexOf(path);
    if (!index.isValid()) return;
    for (QModelIndex parent = index.parent(); parent.isValid(); parent = parent.parent()) tree_->expand(parent);
    tree_->setCurrentIndex(index);
    tree_->scrollTo(index);
}

void SideBar::activate(const QModelIndex& index) {
    if (!index.isValid()) return;
    // FT-02: a click that adds to the selection, or extends it, only selects.
    if (QGuiApplication::keyboardModifiers() & (Qt::ControlModifier | Qt::ShiftModifier | Qt::MetaModifier)) return;
    if (model_->isDir(index)) tree_->setExpanded(index, !tree_->isExpanded(index));
    else emit fileActivated(model_->filePath(index));
}

bool SideBar::eventFilter(QObject* watched, QEvent* event) {
    // FT-03: Command+Z (Control+Z) in the tree undoes the tree's last operation, not the editor's.
    if (watched == tree_ && event->type() == QEvent::ShortcutOverride &&
        static_cast<QKeyEvent*>(event)->matches(QKeySequence::Undo)) {
        event->accept();
        return true;
    }
    // FT-01: F2 (Save's too) renames and Delete deletes in the tree: the tree's before the window's
    // shortcuts take them.
    if (watched == tree_ && event->type() == QEvent::ShortcutOverride) {
        const auto* key = static_cast<QKeyEvent*>(event);
        const bool treeKey = (key->modifiers() == Qt::NoModifier && (key->key() == Qt::Key_F2 || key->key() == Qt::Key_Delete)) ||
                             (key->modifiers() == Qt::ControlModifier && key->key() == Qt::Key_Backspace);
        if (treeKey && tree_->currentIndex().isValid() && model_->filePath(tree_->currentIndex()) != root_) {
            event->accept();
            return true;
        }
    }
    if (watched == tree_ && event->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->matches(QKeySequence::Undo)) {
        undo();
        return true;
    }
    if (watched == tree_ && event->type() == QEvent::KeyPress) {
        const auto* key = static_cast<QKeyEvent*>(event);
        if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
            activate(tree_->currentIndex());
            return true;
        }
        // FT-01: F2 renames; Delete, or Command+Backspace on macOS (Control+Backspace elsewhere),
        // deletes.
        const QString current = tree_->currentIndex().isValid() ? model_->filePath(tree_->currentIndex()) : QString();
        if (!current.isEmpty() && current != root_ && key->modifiers() == Qt::NoModifier && key->key() == Qt::Key_F2) {
            rename(current);
            return true;
        }
        if ((key->key() == Qt::Key_Delete && key->modifiers() == Qt::NoModifier) ||
            (key->key() == Qt::Key_Backspace && key->modifiers() == Qt::ControlModifier)) {
            // FT-02: all that is selected.
            if (const QStringList selected = selectedPaths(); selected.size() > 1) remove(selected);
            else if (!current.isEmpty() && current != root_) remove(current);
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

// FT-01 ---------------------------------------------------------------------------------------

namespace {

// Why `name` cannot be a file's name in a folder, or nothing.
QString nameProblem(const QString& name) {
    if (name.trimmed().isEmpty()) return SideBar::tr("Type a name.");
    if (name == QLatin1String(".") || name == QLatin1String("..")) return SideBar::tr("“%1” cannot be a name.").arg(name);
    if (name.contains(u'/')) return SideBar::tr("A name cannot have “/” in it.");
#ifdef Q_OS_WIN
    for (const QChar c : QStringLiteral("\\:*?\"<>|"))
        if (name.contains(c)) return SideBar::tr("A name cannot have “%1” in it.").arg(c);
#endif
    return {};
}

}  // namespace

void SideBar::fillMenu(QMenu* menu, const QString& path, bool folder) {
    const bool isRoot = path == root_;
    // FT-03: the last operation, undone.
    if (canUndo()) {
        QAction* undoAction = menu->addAction(tr("&Undo %1").arg(undoText()), this, [this] { undo(); });
        undoAction->setShortcut(QKeySequence::Undo);
        menu->addSeparator();
    }
    // FT-02: on one of several selected, the menu is for them all.
    if (const QStringList selected = selectedPaths(); !isRoot && selected.size() > 1 && selected.contains(path)) {
        const bool local = !plumacode::paths::isRemote(path);
        menu->addAction(tr("Dupli&cate"), this, [this, selected] { duplicate(selected); });
        QAction* removeAction = menu->addAction(local ? tr("Move %n Items to &Trash", nullptr, int(selected.size()))
                                                      : tr("Dele&te %n Items…", nullptr, int(selected.size())),
                                                this, [this, selected] { remove(selected); });
        removeAction->setShortcut(Qt::Key_Delete);
        menu->addSeparator();
        menu->addAction(tr("Copy &Paths"), this, [selected] {
            QStringList shown;
            for (const QString& p : selected) shown << plumacode::paths::display(p);
            QGuiApplication::clipboard()->setText(shown.join(u'\n'));
        });
        menu->addAction(tr("Copy Relative Pat&hs"), this, [this, selected] {
            QStringList shown;
            for (const QString& p : selected) shown << p.mid(root_.size() + 1);
            QGuiApplication::clipboard()->setText(shown.join(u'\n'));
        });
        return;
    }
    const QString dir = folder ? path : plumacode::paths::parent(path);
    const bool local = !plumacode::paths::isRemote(path);
    menu->addAction(tr("New &File…"), this, [this, dir] { newFile(dir); });
    menu->addAction(tr("New Fol&der…"), this, [this, dir] { newFolder(dir); });
    if (!isRoot) {
        menu->addSeparator();
        QAction* renameAction = menu->addAction(tr("&Rename…"), this, [this, path] { rename(path); });
        renameAction->setShortcut(Qt::Key_F2);
        menu->addAction(tr("Dupli&cate"), this, [this, path] { duplicate({path}); });
        QAction* removeAction = menu->addAction(local ? tr("Move to &Trash") : tr("Dele&te…"), this, [this, path] { remove(path); });
        removeAction->setShortcut(Qt::Key_Delete);
    }
    menu->addSeparator();
    menu->addAction(tr("Copy &Path"), this, [path] { QGuiApplication::clipboard()->setText(plumacode::paths::display(path)); });
    if (!isRoot)
        menu->addAction(tr("Copy Relative Pat&h"), this, [this, path] { QGuiApplication::clipboard()->setText(path.mid(root_.size() + 1)); });
    if (local) {
#if defined(Q_OS_MACOS)
        menu->addAction(tr("Reveal in F&inder"), this, [path] { QProcess::startDetached(QStringLiteral("/usr/bin/open"), {QStringLiteral("-R"), path}); });
#elif defined(Q_OS_WIN)
        menu->addAction(tr("Show in &Explorer"), this, [path] {
            QProcess::startDetached(QStringLiteral("explorer.exe"), {QStringLiteral("/select,"), QDir::toNativeSeparators(path)});
        });
#else
        menu->addAction(tr("Open Containing F&older"), this, [path, folder] {
            QDesktopServices::openUrl(QUrl::fromLocalFile(folder ? path : plumacode::paths::parent(path)));
        });
#endif
    }
    if (!isRoot) {
        menu->addSeparator();
        menu->addAction(tr("Open in &New Window"), this, [this, path, folder] { emit openInNewWindowRequested(path, folder); });
        if (inRepository(path)) menu->addAction(tr("Open in &Git"), this, [this, path] { emit openRepositoryRequested(path); });
    }
}

void SideBar::askName(const QString& title, const QString& label, const QString& name, int selectTo,
                      std::function<void(const QString& name, std::function<void(QString error)> answer)> act) {
    if (dialog_) dialog_->close();
    auto* dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(title);
    dialog->setObjectName(QStringLiteral("fileTreeNameDialog"));
    auto* layout = new QVBoxLayout(dialog);
    auto* text = new QLabel(label, dialog);
    text->setWordWrap(true);
    auto* field = new QLineEdit(name, dialog);
    field->setMinimumWidth(320);
    auto* error = new QLabel(dialog);
    error->setObjectName(QStringLiteral("error"));
    error->setWordWrap(true);
    error->hide();
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    layout->addWidget(text);
    layout->addWidget(field);
    layout->addWidget(error);
    layout->addWidget(buttons);
    field->setSelection(0, selectTo < 0 ? int(name.size()) : selectTo);
    QPushButton* ok = buttons->button(QDialogButtonBox::Ok);
    auto fail = [error, ok, field](const QString& message) {
        error->setText(message);
        error->setVisible(!message.isEmpty());
        ok->setEnabled(true);
        field->setEnabled(true);
        field->setFocus();
    };
    connect(field, &QLineEdit::textChanged, dialog, [error] { error->hide(); });
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, dialog, [dialog, field, ok, fail, act] {
        const QString chosen = field->text().trimmed();
        if (const QString problem = nameProblem(chosen); !problem.isEmpty()) return fail(problem);
        ok->setEnabled(false);
        field->setEnabled(false);
        QPointer<QDialog> guard(dialog);
        act(chosen, [guard, fail](QString message) {
            if (!guard) return;
            if (message.isEmpty()) guard->accept();
            else fail(message);
        });
    });
    dialog_ = dialog;
    dialog->open();
    field->setFocus();
}

void SideBar::showAfter(const QString& folder, const QString& path) {
    if (model_->refresh(folder)) {
        showFolder_ = folder;
        showPath_ = path;
    } else {
        reveal(path);
    }
}

void SideBar::newFile(const QString& folder) {
    askName(tr("New File"), tr("A new file in “%1”:").arg(plumacode::paths::fileName(folder)), QString(), -1,
            [this, folder](const QString& name, std::function<void(QString)> answer) {
                const QString path = folder + u'/' + name;
                plumacode::FileSystem::forPath(path)->createFile(path, this, [this, folder, path, name, answer](plumacode::FileResult result) {
                    if (!result.ok()) {
                        answer(result.code == plumacode::FileResult::Exists ? tr("There is already something called “%1” there.").arg(name) : result.message);
                        return;
                    }
                    answer({});
                    pushUndo({Done::Made, tr("New File"), {}, {path}});
                    showAfter(folder, path);
                    emit fileActivated(path);
                });
            });
}

void SideBar::newFolder(const QString& folder) {
    askName(tr("New Folder"), tr("A new folder in “%1”:").arg(plumacode::paths::fileName(folder)), QString(), -1,
            [this, folder](const QString& name, std::function<void(QString)> answer) {
                const QString path = folder + u'/' + name;
                plumacode::FileSystem::forPath(path)->makeFolder(path, this, [this, folder, path, name, answer](plumacode::FileResult result) {
                    if (!result.ok()) {
                        answer(result.code == plumacode::FileResult::Exists ? tr("There is already something called “%1” there.").arg(name) : result.message);
                        return;
                    }
                    answer({});
                    pushUndo({Done::Made, tr("New Folder"), {}, {path}});
                    showAfter(folder, path);
                });
            });
}

void SideBar::rename(const QString& path) {
    if (path.isEmpty() || path == root_) return;
    const QString old = plumacode::paths::fileName(path);
    const QString folder = plumacode::paths::parent(path);
    // The name without its extension selected, as Finder does; a folder's whole.
    const QModelIndex index = indexOf(path);
    const bool isFolder = index.isValid() && model_->isDir(index);
    const qsizetype dot = old.lastIndexOf(u'.');
    askName(tr("Rename"), tr("The new name of “%1”:").arg(old), old, isFolder || dot <= 0 ? -1 : int(dot),
            [this, path, folder, old](const QString& name, std::function<void(QString)> answer) {
                if (name == old) return answer({});
                const QString to = folder + u'/' + name;
                plumacode::FileSystem::forPath(path)->rename(path, to, this, [this, path, folder, to, name, answer](plumacode::FileResult result) {
                    if (!result.ok()) {
                        answer(result.code == plumacode::FileResult::Exists ? tr("There is already something called “%1” there.").arg(name) : result.message);
                        return;
                    }
                    answer({});
                    pushUndo({Done::Moved, tr("Rename"), {{path, to}}, {}});
                    emit renamed(path, to);
                    showAfter(folder, to);
                });
            });
}

void SideBar::remove(const QString& path) {
    if (path.isEmpty() || path == root_) return;
    if (dialog_) dialog_->close();
    plumacode::FileSystem* fs = plumacode::FileSystem::forPath(path);
    const QString name = plumacode::paths::fileName(path);
    const QModelIndex index = indexOf(path);
    const bool isFolder = index.isValid() && model_->isDir(index);
    auto* box = new QMessageBox(this);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setObjectName(QStringLiteral("fileTreeDeleteDialog"));
    box->setIcon(QMessageBox::Warning);
    if (fs->canTrash()) {
        box->setText(isFolder ? tr("Move the folder “%1” and all it has to the Trash?").arg(name)
                              : tr("Move “%1” to the Trash?").arg(name));
        box->addButton(tr("Move to Trash"), QMessageBox::AcceptRole);
    } else {
        box->setText(isFolder ? tr("Delete the folder “%1” and all it has?").arg(name) : tr("Delete “%1”?").arg(name));
        box->setInformativeText(tr("The server has no Trash: it cannot be undone."));
        box->addButton(tr("Delete"), QMessageBox::DestructiveRole);
    }
    box->setDefaultButton(box->addButton(QMessageBox::Cancel));
    connect(box, &QMessageBox::buttonClicked, this, [this, box, fs, path, name](QAbstractButton* button) {
        const QMessageBox::ButtonRole role = box->buttonRole(button);
        if (role != QMessageBox::AcceptRole && role != QMessageBox::DestructiveRole) return;
        fs->remove(path, this, [this, path, name](plumacode::FileResult result) {
            if (!result.ok()) {
                auto* failed = new QMessageBox(QMessageBox::Warning, tr("Delete"), tr("“%1” was not deleted: %2").arg(name, result.message),
                                               QMessageBox::Ok, this);
                failed->setAttribute(Qt::WA_DeleteOnClose);
                failed->open();
                return;
            }
            if (!result.trashed.isEmpty()) pushUndo({Done::Trashed, tr("Delete"), {{path, result.trashed}}, {}});
            emit removed(path);
            model_->refresh(plumacode::paths::parent(path));
        });
    });
    dialog_ = box;
    box->open();
}

// FT-02 ---------------------------------------------------------------------------------------

QStringList SideBar::selectedPaths() const {
    QModelIndexList rows = tree_->selectionModel() ? tree_->selectionModel()->selectedRows() : QModelIndexList();
    // In the tree's order: top to bottom as shown.
    std::sort(rows.begin(), rows.end(), [this](const QModelIndex& a, const QModelIndex& b) {
        return tree_->visualRect(a).top() < tree_->visualRect(b).top();
    });
    QStringList all;
    for (const QModelIndex& index : std::as_const(rows))
        if (const QString path = model_->filePath(index); !path.isEmpty() && path != root_) all.append(path);
    QStringList out;
    for (const QString& path : std::as_const(all)) {
        const bool inside = std::any_of(all.cbegin(), all.cend(), [&path](const QString& other) { return path.startsWith(other + u'/'); });
        if (!inside) out.append(path);
    }
    return out;
}

namespace {

// "report.txt" → "report copy.txt", then "report copy 2.txt"…; a folder's whole name.
QString copyName(const QString& name, bool folder, int n) {
    qsizetype dot = folder ? -1 : name.lastIndexOf(u'.');
    if (dot <= 0) dot = name.size();
    const QString base = name.left(dot);
    return (n == 1 ? SideBar::tr("%1 copy").arg(base) : SideBar::tr("%1 copy %2").arg(base).arg(n)) + name.mid(dot);
}

// One move or copy after another, then all told at once.
struct Batch {
    QStringList left;
    QStringList made;
    QStringList failures;
    QStringList folders;  // listed again at the end (where they came from)
    QList<QPair<QString, QString>> pairs;  // FT-03: what moved (from, to), or went to the Trash
    bool duplicate = false;                // copies beside themselves
};

}  // namespace

void SideBar::move(const QStringList& paths, const QString& folder) {
    auto batch = std::make_shared<Batch>();
    batch->left = paths;
    auto step = std::make_shared<std::function<void()>>();
    // Each step holds itself only weakly: what is under way (the file system's answer) holds it,
    // so nothing is left behind when the window goes first.
    *step = [this, batch, folder, weak = std::weak_ptr(step)] {
        const auto step = weak.lock();
        if (!step) return;
        if (batch->left.isEmpty()) {
            for (const QString& f : std::as_const(batch->folders)) model_->refresh(f);
            if (!batch->pairs.isEmpty()) pushUndo({Done::Moved, tr("Move"), batch->pairs, {}});
            finished(batch->made, batch->failures, tr("Move"));
            return;
        }
        const QString from = batch->left.takeFirst();
        const QString name = plumacode::paths::fileName(from);
        const QString parent = plumacode::paths::parent(from);
        if (parent == folder) return (*step)();  // already there
        if (folder == from || folder.startsWith(from + u'/')) {
            batch->failures << tr("“%1” cannot go into itself.").arg(name);
            return (*step)();
        }
        const QString to = folder + u'/' + name;
        plumacode::FileSystem::forPath(from)->rename(from, to, this, [this, batch, step, from, to, name, parent](plumacode::FileResult result) {
            if (!result.ok()) {
                batch->failures << (result.code == plumacode::FileResult::Exists ? tr("There is already something called “%1” there.").arg(name)
                                                                                  : tr("“%1”: %2").arg(name, result.message));
            } else {
                batch->made << to;
                batch->pairs.append({from, to});
                if (!batch->folders.contains(parent)) batch->folders << parent;
                emit renamed(from, to);
            }
            (*step)();
        });
    };
    (*step)();
}

void SideBar::copy(const QStringList& paths, const QString& folder) {
    auto batch = std::make_shared<Batch>();
    batch->left = paths;
    batch->duplicate = std::all_of(paths.cbegin(), paths.cend(), [&folder](const QString& p) { return plumacode::paths::parent(p) == folder; });
    auto step = std::make_shared<std::function<void()>>();
    // `n`: the copy's number in its name (0: its own name).
    auto attempt = std::make_shared<std::function<void(const QString& from, int n)>>();
    *step = [this, batch, folder, weak = std::weak_ptr(step), attempt] {
        const auto step = weak.lock();
        if (!step) return;
        if (batch->left.isEmpty()) {
            if (!batch->made.isEmpty()) {
                pushUndo({Done::Made, batch->duplicate ? tr("Duplicate") : tr("Copy"), {}, batch->made});
            }
            finished(batch->made, batch->failures, tr("Copy"));
            return;
        }
        const QString from = batch->left.takeFirst();
        if (folder == from || folder.startsWith(from + u'/')) {
            batch->failures << tr("“%1” cannot go into itself.").arg(plumacode::paths::fileName(from));
            return (*step)();
        }
        (*attempt)(from, plumacode::paths::parent(from) == folder ? 1 : 0);
    };
    *attempt = [this, batch, folder, weakStep = std::weak_ptr(step), weakAttempt = std::weak_ptr(attempt)](const QString& from, int n) {
        const auto step = weakStep.lock();
        const auto attempt = weakAttempt.lock();
        if (!step || !attempt) return;
        const QString name = plumacode::paths::fileName(from);
        const QModelIndex index = indexOf(from);
        const bool isFolder = index.isValid() ? model_->isDir(index) : !plumacode::paths::isRemote(from) && QFileInfo(from).isDir();
        const QString to = folder + u'/' + (n == 0 ? name : copyName(name, isFolder, n));
        // A copy within one file system; one from another program is always this machine's.
        plumacode::FileSystem::forPath(folder)->copy(from, to, this, [batch, step, attempt, from, to, n, name](plumacode::FileResult result) {
            if (result.code == plumacode::FileResult::Exists && n < 100) return (*attempt)(from, n + 1);
            if (!result.ok()) batch->failures << tr("“%1”: %2").arg(name, result.message);
            else batch->made << to;
            (*step)();
        });
    };
    (*step)();
}

void SideBar::duplicate(const QStringList& paths) {
    // Each beside itself: grouped by folder, so each folder is listed again once.
    QMap<QString, QStringList> byFolder;
    for (const QString& path : paths) byFolder[plumacode::paths::parent(path)].append(path);
    for (auto it = byFolder.cbegin(); it != byFolder.cend(); ++it) copy(it.value(), it.key());
}

void SideBar::finished(const QStringList& made, const QStringList& failures, const QString& title) {
    if (!made.isEmpty()) showAfter(plumacode::paths::parent(made.last()), made.last());
    if (failures.isEmpty()) return;
    auto* box = new QMessageBox(QMessageBox::Warning, title, failures.join(u'\n'), QMessageBox::Ok, this);
    box->setObjectName(QStringLiteral("fileTreeFailedDialog"));
    box->setAttribute(Qt::WA_DeleteOnClose);
    dialog_ = box;
    box->open();
}

void SideBar::remove(const QStringList& paths) {
    if (paths.size() == 1) return remove(paths.first());
    QStringList all;
    for (const QString& path : paths)
        if (!path.isEmpty() && path != root_) all << path;
    if (all.isEmpty()) return;
    if (dialog_) dialog_->close();
    plumacode::FileSystem* fs = plumacode::FileSystem::forPath(all.first());
    auto* box = new QMessageBox(this);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setObjectName(QStringLiteral("fileTreeDeleteDialog"));
    box->setIcon(QMessageBox::Warning);
    QStringList names;
    for (const QString& path : std::as_const(all)) names << plumacode::paths::fileName(path);
    box->setDetailedText(names.join(u'\n'));
    if (fs->canTrash()) {
        box->setText(tr("Move the %n selected items to the Trash?", nullptr, int(all.size())));
        box->addButton(tr("Move to Trash"), QMessageBox::AcceptRole);
    } else {
        box->setText(tr("Delete the %n selected items?", nullptr, int(all.size())));
        box->setInformativeText(tr("The server has no Trash: it cannot be undone."));
        box->addButton(tr("Delete"), QMessageBox::DestructiveRole);
    }
    box->setDefaultButton(box->addButton(QMessageBox::Cancel));
    connect(box, &QMessageBox::buttonClicked, this, [this, box, fs, all](QAbstractButton* button) {
        const QMessageBox::ButtonRole role = box->buttonRole(button);
        if (role != QMessageBox::AcceptRole && role != QMessageBox::DestructiveRole) return;
        auto batch = std::make_shared<Batch>();
        batch->left = all;
        auto step = std::make_shared<std::function<void()>>();
        *step = [this, fs, batch, weak = std::weak_ptr(step)] {
            const auto step = weak.lock();
            if (!step) return;
            if (batch->left.isEmpty()) {
                for (const QString& f : std::as_const(batch->folders)) model_->refresh(f);
                if (!batch->pairs.isEmpty()) pushUndo({Done::Trashed, tr("Delete"), batch->pairs, {}});
                finished({}, batch->failures, tr("Delete"));
                return;
            }
            const QString path = batch->left.takeFirst();
            fs->remove(path, this, [this, batch, step, path](plumacode::FileResult result) {
                const QString parent = plumacode::paths::parent(path);
                if (!result.ok()) {
                    batch->failures << tr("“%1” was not deleted: %2").arg(plumacode::paths::fileName(path), result.message);
                } else {
                    if (!result.trashed.isEmpty()) batch->pairs.append({path, result.trashed});
                    emit removed(path);
                    if (!batch->folders.contains(parent)) batch->folders << parent;
                }
                (*step)();
            });
        };
        (*step)();
    });
    dialog_ = box;
    box->open();
}

// FT-03 ---------------------------------------------------------------------------------------

namespace {

// One step of a sequence: does its part, then calls `next` (never, if its context is gone).
using SequenceStep = std::function<void(std::function<void()> next)>;

// The steps one after another, then `end`. What is under way holds the rest, nothing else.
void runSequence(std::shared_ptr<QList<SequenceStep>> steps, std::shared_ptr<std::function<void()>> end) {
    if (steps->isEmpty()) return (*end)();
    const SequenceStep step = steps->takeFirst();
    step([steps, end] { runSequence(steps, end); });
}

void sequence(QList<SequenceStep> steps, std::function<void()> end) {
    runSequence(std::make_shared<QList<SequenceStep>>(std::move(steps)), std::make_shared<std::function<void()>>(std::move(end)));
}

}  // namespace

void SideBar::pushUndo(Done done) {
    undo_.append(std::move(done));
    if (undo_.size() > 100) undo_.removeFirst();
}

QString SideBar::undoText() const {
    return undo_.isEmpty() ? QString() : undo_.last().title;
}

void SideBar::undo() {
    if (undo_.isEmpty()) return;
    if (dialog_) dialog_->close();
    const Done last = undo_.takeLast();
    auto failures = std::make_shared<QStringList>();
    auto back = std::make_shared<QStringList>();  // what is where it was again
    auto folders = std::make_shared<QStringList>();
    auto touched = [folders](const QString& path) {
        if (const QString parent = plumacode::paths::parent(path); !folders->contains(parent)) folders->append(parent);
    };
    auto end = [this, failures, back, folders] {
        for (const QString& f : std::as_const(*folders)) model_->refresh(f);
        finished(*back, *failures, tr("Undo"));
    };
    QList<SequenceStep> steps;
    switch (last.kind) {
    case Done::Moved:
        // The last moved first: a folder moved, then something into it, comes apart in order.
        for (auto it = last.pairs.crbegin(); it != last.pairs.crend(); ++it) {
            const QString from = it->second, to = it->first;
            steps << [this, from, to, failures, back, touched](std::function<void()> next) {
                plumacode::FileSystem::forPath(from)->rename(from, to, this, [this, from, to, failures, back, touched, next](plumacode::FileResult result) {
                    if (!result.ok()) {
                        *failures << (result.code == plumacode::FileResult::Exists
                                          ? tr("“%1” cannot go back: there is something called that there now.").arg(plumacode::paths::fileName(to))
                                          : tr("“%1”: %2").arg(plumacode::paths::fileName(from), result.message));
                    } else {
                        *back << to;
                        touched(from);
                        touched(to);
                        emit renamed(from, to);
                    }
                    next();
                });
            };
        }
        break;
    case Done::Trashed:
        for (const auto& [where, inTrash] : last.pairs) {
            steps << [this, where, inTrash, failures, back, touched](std::function<void()> next) {
                plumacode::FileSystem::local()->rename(inTrash, where, this, [this, where, inTrash, failures, back, touched, next](plumacode::FileResult result) {
                    if (!result.ok()) {
                        *failures << (result.code == plumacode::FileResult::Exists
                                          ? tr("“%1” cannot go back: there is something called that there now.").arg(plumacode::paths::fileName(where))
                                          : tr("“%1” is no longer in the Trash.").arg(plumacode::paths::fileName(where)));
                    } else {
                        *back << where;
                        touched(where);
#if !defined(Q_OS_MACOS) && !defined(Q_OS_WIN)
                        // The freedesktop Trash keeps where it was beside it: out of the Trash, gone.
                        const QFileInfo trashed(inTrash);
                        if (trashed.dir().dirName() == QLatin1String("files")) {
                            QDir info(trashed.dir().absolutePath() + QStringLiteral("/../info"));
                            QFile::remove(info.absoluteFilePath(trashed.fileName() + QStringLiteral(".trashinfo")));
                        }
#endif
                    }
                    next();
                });
            };
        }
        break;
    case Done::Made:
        for (auto it = last.made.crbegin(); it != last.made.crend(); ++it) {
            const QString path = *it;
            steps << [this, path, failures, touched](std::function<void()> next) {
                plumacode::FileSystem::forPath(path)->remove(path, this, [this, path, failures, touched, next](plumacode::FileResult result) {
                    if (!result.ok() && result.code != plumacode::FileResult::NotFound) {
                        *failures << tr("“%1” was not deleted: %2").arg(plumacode::paths::fileName(path), result.message);
                    } else {
                        touched(path);
                        emit removed(path);
                    }
                    next();
                });
            };
        }
        break;
    }
    // What was made on a server is gone for good when undone: asked first.
    if (last.kind == Done::Made && !last.made.isEmpty() && !plumacode::FileSystem::forPath(last.made.first())->canTrash()) {
        auto* box = new QMessageBox(this);
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->setObjectName(QStringLiteral("fileTreeDeleteDialog"));
        box->setIcon(QMessageBox::Warning);
        QStringList names;
        for (const QString& p : last.made) names << plumacode::paths::fileName(p);
        box->setText(tr("Undo %1: delete %2?").arg(last.title, names.join(QStringLiteral(", "))));
        box->setInformativeText(tr("The server has no Trash: it cannot be undone."));
        box->addButton(tr("Delete"), QMessageBox::DestructiveRole);
        box->setDefaultButton(box->addButton(QMessageBox::Cancel));
        connect(box, &QMessageBox::buttonClicked, this, [this, box, last, steps, end](QAbstractButton* button) {
            if (box->buttonRole(button) != QMessageBox::DestructiveRole) {
                undo_.append(last);  // still there to undo
                return;
            }
            sequence(steps, end);
        });
        dialog_ = box;
        box->open();
        return;
    }
    sequence(steps, end);
}

void SideBar::upload(const QStringList& local, const QString& folder) {
    auto made = std::make_shared<QStringList>();
    auto failures = std::make_shared<QStringList>();
    QList<SequenceStep> steps;
    for (const QString& path : local)
        steps << [this, path, folder, made, failures](std::function<void()> next) { uploadOne(path, folder, 0, made, failures, next); };
    sequence(steps, [this, made, failures] {
        if (!made->isEmpty()) pushUndo({Done::Made, tr("Copy"), {}, *made});
        finished(*made, *failures, tr("Copy"));
    });
}

void SideBar::uploadOne(const QString& local, const QString& folder, int n, std::shared_ptr<QStringList> made,
                        std::shared_ptr<QStringList> failures, std::function<void()> next) {
    const QFileInfo info(local);
    const QString name = info.fileName();
    if (!info.exists()) {
        *failures << tr("“%1” is no longer there.").arg(name);
        return next();
    }
    const bool isFolder = info.isDir();
    const QString to = folder + u'/' + (n == 0 ? name : copyName(name, isFolder, n));
    plumacode::FileSystem* fs = plumacode::FileSystem::forPath(folder);
    auto made_ = [this, local, folder, n, made, failures, next, to, name, isFolder](plumacode::FileResult result) {
        if (result.code == plumacode::FileResult::Exists && n < 100) return uploadOne(local, folder, n + 1, made, failures, next);
        if (!result.ok()) {
            *failures << tr("“%1”: %2").arg(name, result.message);
            return next();
        }
        *made << to;
        if (isFolder) uploadInto(local, to, failures, next);
        else uploadBytes(local, to, failures, next);
    };
    if (isFolder) fs->makeFolder(to, this, made_);
    else fs->createFile(to, this, made_);
}

void SideBar::uploadInto(const QString& local, const QString& remote, std::shared_ptr<QStringList> failures, std::function<void()> next) {
    plumacode::FileSystem* fs = plumacode::FileSystem::forPath(remote);
    QList<SequenceStep> steps;
    const QFileInfoList entries = QDir(local).entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
    for (const QFileInfo& entry : entries) {
        const QString from = entry.absoluteFilePath();
        const QString to = remote + u'/' + entry.fileName();
        if (entry.isDir()) {
            if (entry.isSymLink()) continue;  // a link to a folder: left out (it could go round)
            steps << [this, fs, from, to, failures](std::function<void()> step) {
                fs->makeFolder(to, this, [this, from, to, failures, step](plumacode::FileResult result) {
                    if (!result.ok()) {
                        *failures << tr("“%1”: %2").arg(plumacode::paths::fileName(to), result.message);
                        return step();
                    }
                    uploadInto(from, to, failures, step);
                });
            };
        } else if (entry.isFile()) {
            steps << [this, fs, from, to, failures](std::function<void()> step) {
                fs->createFile(to, this, [this, from, to, failures, step](plumacode::FileResult result) {
                    if (!result.ok()) {
                        *failures << tr("“%1”: %2").arg(plumacode::paths::fileName(to), result.message);
                        return step();
                    }
                    uploadBytes(from, to, failures, step);
                });
            };
        }
    }
    sequence(steps, next);
}

void SideBar::uploadBytes(const QString& local, const QString& remote, std::shared_ptr<QStringList> failures, std::function<void()> next) {
    plumacode::FileSystem::local()->readFile(local, this, {}, [this, remote, failures, next](QByteArray bytes, plumacode::FileInfo, plumacode::FileResult read) {
        if (!read.ok()) {
            *failures << tr("“%1”: %2").arg(plumacode::paths::fileName(remote), read.message);
            return next();
        }
        plumacode::FileSystem::forPath(remote)->writeFile(remote, bytes, std::nullopt, this,
                                                          [remote, failures, next](plumacode::FileInfo, plumacode::FileResult written) {
                                                              if (!written.ok()) *failures << tr("“%1”: %2").arg(plumacode::paths::fileName(remote), written.message);
                                                              next();
                                                          });
    });
}

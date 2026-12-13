// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/SideBar.h"

#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QUrl>
#include <QPainter>
#include <QStyledItemDelegate>
#include <QTreeView>
#include <QVBoxLayout>

#include <functional>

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

    tree_ = new QTreeView(this);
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
    if (model_->isDir(index)) tree_->setExpanded(index, !tree_->isExpanded(index));
    else emit fileActivated(model_->filePath(index));
}

bool SideBar::eventFilter(QObject* watched, QEvent* event) {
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
        if (!current.isEmpty() && current != root_ &&
            ((key->key() == Qt::Key_Delete && key->modifiers() == Qt::NoModifier) ||
             (key->key() == Qt::Key_Backspace && key->modifiers() == Qt::ControlModifier))) {
            remove(current);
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
    const QString dir = folder ? path : plumacode::paths::parent(path);
    const bool local = !plumacode::paths::isRemote(path);
    menu->addAction(tr("New &File…"), this, [this, dir] { newFile(dir); });
    menu->addAction(tr("New Fol&der…"), this, [this, dir] { newFolder(dir); });
    if (!isRoot) {
        menu->addSeparator();
        QAction* renameAction = menu->addAction(tr("&Rename…"), this, [this, path] { rename(path); });
        renameAction->setShortcut(Qt::Key_F2);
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
            emit removed(path);
            model_->refresh(plumacode::paths::parent(path));
        });
    });
    dialog_ = box;
    box->open();
}

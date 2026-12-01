// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/git/ChangesView.h"

#include <QApplication>
#include <QCheckBox>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QStyledItemDelegate>
#include <QClipboard>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QSet>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

using namespace plumacode;

namespace {

// GT-10: the check box of each file, drawn here so that it looks the same in every theme (the
// system's box is faint, or missing, in a list on some systems), with the state letter after it.
class CheckDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    static QRect box(const QRect& cell) {
        const int side = std::min(cell.height() - 6, 14);
        return {cell.left() + 4, cell.top() + (cell.height() - side) / 2, side, side};
    }

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const QVariant state = index.data(Qt::CheckStateRole);
        if (index.column() != 0 || !state.isValid()) {
            QStyledItemDelegate::paint(painter, option, index);
            return;
        }
        QStyleOptionViewItem opt = option;
        initStyleOption(&opt, index);
        opt.features &= ~QStyleOptionViewItem::HasCheckIndicator;
        const QRect b = box(option.rect);
        // The row's background across the box too, then the letter after it.
        QStyleOptionViewItem panel = opt;
        panel.text.clear();
        const QWidget* w = option.widget;
        QStyle* style = w ? w->style() : QApplication::style();
        style->drawPrimitive(QStyle::PE_PanelItemViewItem, &panel, painter, w);
        opt.rect.setLeft(b.right() + 4);
        QStyledItemDelegate::paint(painter, opt, index);

        const bool selected = option.state & QStyle::State_Selected;
        const QColor ink = option.palette.color(selected ? QPalette::HighlightedText : QPalette::Text);
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        const auto check = Qt::CheckState(state.toInt());
        const QRectF r = QRectF(b).adjusted(0.5, 0.5, -0.5, -0.5);
        if (check == Qt::Unchecked) {
            painter->setPen(QPen(ink, 1));
            painter->setBrush(Qt::NoBrush);
            painter->drawRoundedRect(r, 2, 2);
        } else {
            painter->setPen(Qt::NoPen);
            painter->setBrush(ink);
            painter->drawRoundedRect(r, 2, 2);
            const QColor back = option.palette.color(selected ? QPalette::Highlight : QPalette::Base);
            painter->setPen(QPen(back, std::max(1.5, b.width() / 7.0), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            if (check == Qt::Checked) {
                painter->drawPolyline(QPolygonF{QPointF(r.left() + r.width() * 0.22, r.top() + r.height() * 0.52),
                                                QPointF(r.left() + r.width() * 0.42, r.top() + r.height() * 0.72),
                                                QPointF(r.left() + r.width() * 0.78, r.top() + r.height() * 0.30)});
            } else {
                painter->drawLine(QPointF(r.left() + r.width() * 0.25, r.center().y()), QPointF(r.right() - r.width() * 0.25, r.center().y()));
            }
        }
        painter->restore();
    }

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        QSize size = QStyledItemDelegate::sizeHint(option, index);
        if (index.column() == 0 && index.data(Qt::CheckStateRole).isValid()) size.rwidth() += 22;
        return size;
    }

    bool editorEvent(QEvent* event, QAbstractItemModel* model, const QStyleOptionViewItem& option, const QModelIndex& index) override {
        if (index.column() != 0 || !index.data(Qt::CheckStateRole).isValid()) return QStyledItemDelegate::editorEvent(event, model, option, index);
        // A click on the box (a little around it too) checks or unchecks it; elsewhere it
        // chooses the row, as usual.
        if (event->type() == QEvent::MouseButtonRelease || event->type() == QEvent::MouseButtonDblClick) {
            auto* mouse = static_cast<QMouseEvent*>(event);
            if (mouse->button() != Qt::LeftButton || !box(option.rect).adjusted(-3, -3, 3, 3).contains(mouse->position().toPoint()))
                return false;
            if (event->type() == QEvent::MouseButtonRelease) {
                const auto now = Qt::CheckState(index.data(Qt::CheckStateRole).toInt());
                model->setData(index, now == Qt::Checked ? Qt::Unchecked : Qt::Checked, Qt::CheckStateRole);
            }
            return true;
        }
        return false;
    }
};

}  // namespace

ChangesView::ChangesView(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto* bar = new QWidget(this);
    auto* barLayout = new QHBoxLayout(bar);
    barLayout->setContentsMargins(8, 4, 4, 4);
    all_ = new QCheckBox(bar);
    all_->setObjectName(QStringLiteral("gitStageAll"));
    all_->setToolTip(tr("Stage or unstage all the files"));
    all_->setAccessibleName(tr("Stage all"));
    barLayout->addWidget(all_);
    title_ = new QLabel(tr("Working Copy"), bar);
    QFont f = title_->font();
    f.setBold(true);
    title_->setFont(f);
    barLayout->addWidget(title_, 1);
    treeButton_ = new QToolButton(bar);
    treeButton_->setText(tr("&Tree"));
    treeButton_->setToolTip(tr("Show the files in their folders"));
    treeButton_->setCheckable(true);
    treeButton_->setAutoRaise(true);
    barLayout->addWidget(treeButton_);
    layout->addWidget(bar);

    list_ = new QTreeWidget(this);
    list_->setObjectName(QStringLiteral("gitChanges"));
    list_->setColumnCount(3);
    list_->setHeaderHidden(true);
    list_->header()->setStretchLastSection(true);
    list_->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    list_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    list_->setRootIsDecorated(false);
    list_->setUniformRowHeights(true);
    list_->setContextMenuPolicy(Qt::CustomContextMenu);
    list_->setAccessibleName(tr("Changed files"));
    list_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    list_->setItemDelegate(new CheckDelegate(list_));
    list_->installEventFilter(this);
    layout->addWidget(list_, 1);

    connect(list_, &QTreeWidget::itemChanged, this, &ChangesView::checked);
    connect(all_, &QCheckBox::clicked, this, [this] {
        // Partly checked or not: all in; all checked: all out.
        bool everything = !files_.isEmpty();
        QStringList paths;
        for (const gitparse::FileChange& f : files_) {
            everything = everything && f.hasStaged() && !f.hasUnstaged();
            paths << f.path;
        }
        updateAll();
        if (!paths.isEmpty()) emit stageRequested(paths, !everything);
    });
    connect(treeButton_, &QToolButton::toggled, this, &ChangesView::setTree);
    connect(list_, &QTreeWidget::currentItemChanged, this, &ChangesView::chosen);
    connect(list_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item) {
        const QString path = item->data(0, kPathRole).toString();
        if (!path.isEmpty()) emit openRequested(path);
    });
    connect(list_, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        QTreeWidgetItem* item = list_->itemAt(pos);
        if (!item || item->data(0, kPathRole).toString().isEmpty()) return;
        const QString path = item->data(0, kPathRole).toString();
        const QList<gitparse::FileChange> files = selectedFiles();
        QStringList paths;
        bool anyStaged = false;
        bool anyUnstaged = false;
        for (const gitparse::FileChange& f : files) {
            paths << f.path;
            anyStaged = anyStaged || f.hasStaged();
            anyUnstaged = anyUnstaged || f.hasUnstaged();
        }
        QMenu menu(this);
        QStringList conflicted;
        for (const gitparse::FileChange& f : files)
            if (f.conflicted) conflicted << f.path;
        if (!conflicted.isEmpty()) {
            menu.addAction(tr("Resolve Using &Mine"), this, [this, conflicted] { emit resolveRequested(conflicted, 0); });
            menu.addAction(tr("Resolve Using &Theirs"), this, [this, conflicted] { emit resolveRequested(conflicted, 1); });
            menu.addAction(tr("Mark as &Resolved"), this, [this, conflicted] { emit resolveRequested(conflicted, 2); });
            menu.addSeparator();
        }
        if (anyUnstaged) menu.addAction(tr("&Stage"), this, [this, paths] { emit stageRequested(paths, true); });
        if (anyStaged) menu.addAction(tr("&Unstage"), this, [this, paths] { emit stageRequested(paths, false); });
        menu.addAction(files.size() > 1 ? tr("&Discard Changes in %1 Files…").arg(files.size()) : tr("&Discard Changes…"), this,
                       [this, files] { emit discardRequested(files); });
        menu.addSeparator();
        menu.addAction(tr("&Open in the Editor"), this, [this, path] { emit openRequested(path); });
        menu.addAction(tr("File &History"), this, [this, path] { emit fileHistoryRequested(path); });
        menu.addAction(tr("&Blame"), this, [this, path] { emit blameRequested(path); });
        // GT-44: files on a server are not in this machine's file manager.
        if (revealable_) {
#ifdef Q_OS_MACOS
            menu.addAction(tr("Show in &Finder"), this, [this, path] { emit revealRequested(path); });
#else
            menu.addAction(tr("Show in &Folder"), this, [this, path] { emit revealRequested(path); });
#endif
        }
        menu.addAction(tr("Copy &Path"), this, [path] { QApplication::clipboard()->setText(path); });
        menu.exec(list_->viewport()->mapToGlobal(pos));
    });
}

bool ChangesView::eventFilter(QObject* watched, QEvent* event) {
    // GT-10: Space checks or unchecks the files selected, not only the current one.
    if (watched == list_ && event->type() == QEvent::KeyPress) {
        auto* key = static_cast<QKeyEvent*>(event);
        if (key->key() == Qt::Key_Space && key->modifiers() == Qt::NoModifier) {
            toggleSelected();
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

QList<gitparse::FileChange> ChangesView::selectedFiles() const {
    QSet<QString> paths;
    // A folder of the tree: the files under it.
    std::function<void(const QTreeWidgetItem*)> add = [&](const QTreeWidgetItem* item) {
        const QString path = item->data(0, kPathRole).toString();
        if (!path.isEmpty()) paths.insert(path);
        for (int i = 0; i < item->childCount(); ++i) add(item->child(i));
    };
    for (const QTreeWidgetItem* item : list_->selectedItems()) add(item);
    if (paths.isEmpty())
        if (const auto f = currentFile()) paths.insert(f->path);
    QList<gitparse::FileChange> files;
    for (const gitparse::FileChange& f : files_)
        if (paths.contains(f.path)) files.append(f);
    return files;
}

void ChangesView::toggleSelected() {
    const QList<gitparse::FileChange> files = selectedFiles();
    if (files.isEmpty()) return;
    // As one box: all staged already → out; otherwise all in.
    bool everything = true;
    QStringList paths;
    for (const gitparse::FileChange& f : files) {
        everything = everything && f.hasStaged() && !f.hasUnstaged();
        paths << f.path;
    }
    emit stageRequested(paths, !everything);
}

void ChangesView::checked(QTreeWidgetItem* item) {
    const QString path = item->data(0, kPathRole).toString();
    if (path.isEmpty()) return;
    // Partly staged, clicked: all of it in, as Tower.
    const bool stage = item->checkState(0) != Qt::Unchecked;
    emit stageRequested({path}, stage);
}

void ChangesView::updateAll() {
    int staged = 0;
    int whole = 0;
    for (const gitparse::FileChange& f : files_) {
        if (f.hasStaged()) ++staged;
        if (f.hasStaged() && !f.hasUnstaged()) ++whole;
    }
    const QSignalBlocker block(all_);
    all_->setEnabled(!files_.isEmpty());
    all_->setTristate(staged > 0 && whole < files_.size());
    all_->setCheckState(files_.isEmpty() || staged == 0 ? Qt::Unchecked
                        : whole == files_.size()         ? Qt::Checked
                                                         : Qt::PartiallyChecked);
}

void ChangesView::setColours(const Theme& theme) {
    theme_ = theme;
    build();
}

void ChangesView::setTree(bool tree) {
    if (tree == tree_) return;
    tree_ = tree;
    const QSignalBlocker block(treeButton_);
    treeButton_->setChecked(tree);
    build();
}

void ChangesView::setFiles(const QList<gitparse::FileChange>& files) {
    files_ = files;
    std::stable_sort(files_.begin(), files_.end(), [](const gitparse::FileChange& a, const gitparse::FileChange& b) {
        return a.path.compare(b.path, Qt::CaseInsensitive) < 0;
    });
    int staged = 0;
    for (const gitparse::FileChange& f : files_) staged += f.hasStaged() ? 1 : 0;
    title_->setText(files_.isEmpty() ? tr("Working Copy: no changes")
                    : staged == 0    ? tr("Working Copy: %1 changed").arg(files_.size())
                                     : tr("Working Copy: %1 changed, %2 staged").arg(files_.size()).arg(staged));
    build();
}

QString ChangesView::describe(const gitparse::FileChange& file) const {
    switch (file.letter()) {
    case 'C': return tr("In conflict");
    case 'U': return tr("New, not followed by git yet");
    case 'R': return tr("Renamed from %1").arg(file.originalPath);
    case 'A': return tr("Added");
    case 'D': return tr("Deleted");
    default: return tr("Modified");
    }
}

void ChangesView::build() {
    const auto current = currentFile();
    const QSignalBlocker block(list_);
    list_->clear();
    list_->setRootIsDecorated(tree_);
    auto colour = [this](char letter) {
        const Theme::Editor& e = theme_.editor;
        switch (letter) {
        case 'A':
        case 'U': return QColor::fromRgb(e.diffAdded);
        case 'D':
        case 'C': return QColor::fromRgb(e.diffDeleted);
        default: return QColor::fromRgb(e.diffModified);
        }
    };
    QFont bold = list_->font();
    bold.setBold(true);
    QHash<QString, QTreeWidgetItem*> folders;
    std::function<QTreeWidgetItem*(const QString&)> folderItem = [&](const QString& folder) -> QTreeWidgetItem* {
        if (folder.isEmpty()) return nullptr;
        if (QTreeWidgetItem* known = folders.value(folder)) return known;
        const qsizetype slash = folder.lastIndexOf(u'/');
        QTreeWidgetItem* parent = folderItem(slash < 0 ? QString() : folder.left(slash));
        auto* item = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(list_);
        item->setText(1, slash < 0 ? folder : folder.sliced(slash + 1));
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        item->setExpanded(true);
        folders.insert(folder, item);
        return item;
    };
    QTreeWidgetItem* chosen = nullptr;
    for (const gitparse::FileChange& file : files_) {
        const qsizetype slash = file.path.lastIndexOf(u'/');
        const QString folder = slash < 0 ? QString() : file.path.left(slash);
        const QString name = slash < 0 ? file.path : file.path.sliced(slash + 1);
        QTreeWidgetItem* parent = tree_ ? folderItem(folder) : nullptr;
        auto* item = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(list_);
        const char letter = file.letter();
        item->setText(0, QString(QChar(letter)));
        // GT-10: checked when all its changes are staged, partly when some are.
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
        item->setCheckState(0, !file.hasStaged()    ? Qt::Unchecked
                               : file.hasUnstaged() ? Qt::PartiallyChecked
                                                    : Qt::Checked);
        item->setForeground(0, colour(letter));
        item->setFont(0, bold);
        item->setTextAlignment(0, Qt::AlignCenter);
        item->setText(1, name);
        if (!tree_) {
            item->setText(2, folder);
            QColor dim = list_->palette().color(QPalette::Text);
            dim.setAlphaF(0.55);
            item->setForeground(2, dim);
        }
        if (letter == 'D') {
            QFont struck = list_->font();
            struck.setStrikeOut(true);
            item->setFont(1, struck);
        }
        item->setToolTip(0, describe(file));
        item->setToolTip(1, file.path + u'\n' + describe(file));
        item->setData(0, kPathRole, file.path);
        if (current && current->path == file.path) chosen = item;
    }
    for (QTreeWidgetItem* f : std::as_const(folders)) f->setExpanded(true);
    updateAll();
    list_->setCurrentItem(chosen);
    if (!chosen && current) {
        // Its file is no longer changed.
        emit nothingChosen();
    }
}

std::optional<gitparse::FileChange> ChangesView::currentFile() const {
    const QTreeWidgetItem* item = list_->currentItem();
    if (!item) return std::nullopt;
    const QString path = item->data(0, kPathRole).toString();
    for (const gitparse::FileChange& f : files_)
        if (f.path == path) return f;
    return std::nullopt;
}

bool ChangesView::choose(const QString& path) {
    for (QTreeWidgetItemIterator it(list_); *it; ++it) {
        if ((*it)->data(0, kPathRole).toString() == path) {
            list_->setCurrentItem(*it);
            return true;
        }
    }
    return false;
}

void ChangesView::chooseFirst() {
    for (QTreeWidgetItemIterator it(list_); *it; ++it) {
        if (!(*it)->data(0, kPathRole).toString().isEmpty()) {
            list_->setCurrentItem(*it);
            return;
        }
    }
}

void ChangesView::chosen() {
    if (const auto file = currentFile()) emit fileChosen(*file);
    else emit nothingChosen();
}

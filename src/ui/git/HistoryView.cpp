// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/git/HistoryView.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QMenu>
#include <QDateTime>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QTreeView>
#include <QVBoxLayout>

using namespace plumacode;

namespace {

constexpr int kLaneWidth = 14;

// Lane colours, as Tower's: distinct, readable on light and dark.
QColor laneColour(int i) {
    static const QColor colours[] = {QColor(0x2f, 0x80, 0xed), QColor(0xe5, 0x6b, 0x1f), QColor(0x2e, 0xa0, 0x4f), QColor(0xc0, 0x39, 0x2b),
                                     QColor(0x8e, 0x44, 0xad), QColor(0x16, 0xa0, 0x85), QColor(0xd4, 0xa0, 0x17), QColor(0xd3, 0x54, 0x9a)};
    return colours[((i % 8) + 8) % 8];
}

// The graph, the labels and the subject in the first column.
class SubjectDelegate : public QStyledItemDelegate {
public:
    explicit SubjectDelegate(HistoryModel* model, QObject* parent) : QStyledItemDelegate(parent), model_(model) {}

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        QStyleOptionViewItem opt = option;
        initStyleOption(&opt, index);
        const QString subject = opt.text;
        opt.text.clear();
        const QWidget* w = option.widget;
        QStyle* style = w ? w->style() : QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, w);
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        QRect r = option.rect;
        int x = r.left() + 4;
        if (model_->graph()) {
            const gitlog::Row& row = model_->graphRow(index.row());
            const int top = r.top();
            const int bottom = r.bottom() + 1;
            const int mid = r.center().y();
            auto laneX = [&](int lane) { return r.left() + 4 + lane * kLaneWidth + kLaneWidth / 2; };
            for (const gitlog::Row::Line& l : row.lines) {
                QPen pen(laneColour(l.colour), 2);
                painter->setPen(pen);
                const QPointF a(laneX(l.from), l.fromDot ? mid : top);
                const QPointF b(laneX(l.to), l.toDot ? mid : bottom);
                if (a.x() == b.x()) {
                    painter->drawLine(a, b);
                } else {
                    // A curve from one lane to the other, as the graph's branches and merges.
                    QPainterPath path(a);
                    const qreal m = (a.y() + b.y()) / 2;
                    path.cubicTo(QPointF(a.x(), m), QPointF(b.x(), m), b);
                    painter->drawPath(path);
                }
            }
            QColor dot = laneColour(row.lines.isEmpty() ? 0 : row.lines.first().colour);
            // The dot in its own lane's colour (its first parent's line), not a merged branch's.
            for (const gitlog::Row::Line& l : row.lines) {
                if (l.fromDot && l.to == row.lane) {
                    dot = laneColour(l.colour);
                    break;
                }
            }
            painter->setPen(QPen(dot, 2));
            painter->setBrush(row.merge ? option.palette.color(QPalette::Base) : dot);
            painter->drawEllipse(QPointF(laneX(row.lane), mid), 4, 4);
            x = r.left() + 4 + std::max(row.lanes, 1) * kLaneWidth + 4;
        }
        // The branch and tag labels.
        const gitlog::Commit& c = model_->commit(index.row());
        QFont small = option.font;
        small.setPointSizeF(std::max(7.0, small.pointSizeF() * 0.9));
        const QFontMetrics sm(small);
        painter->setFont(small);
        for (QString ref : c.refs) {
            const bool head = ref.startsWith(QLatin1String("HEAD -> "));
            if (head) ref = ref.sliced(8);
            const bool tag = ref.startsWith(QLatin1String("tag: "));
            if (tag) ref = ref.sliced(5);
            if (ref == u"HEAD") continue;
            const int width = sm.horizontalAdvance(ref) + 10;
            if (x + width > r.right() - 40) break;
            const QRectF box(x, r.top() + 2, width, r.height() - 4);
            const QColor colour = tag ? QColor(0xd4, 0xa0, 0x17) : ref.contains(u'/') && !head ? QColor(0x7f, 0x8c, 0x8d) : QColor(0x2f, 0x80, 0xed);
            painter->setPen(colour);
            painter->setBrush(head ? QBrush(colour) : QBrush(Qt::NoBrush));
            painter->drawRoundedRect(box.adjusted(0.5, 0.5, -0.5, -0.5), 3, 3);
            painter->setPen(head ? QColor(Qt::white) : colour);
            painter->drawText(box, Qt::AlignCenter, ref);
            x += width + 4;
        }
        painter->setFont(option.font);
        painter->setPen(option.palette.color(option.state & QStyle::State_Selected ? QPalette::HighlightedText : QPalette::Text));
        const QRect text(x, r.top(), r.right() - x, r.height());
        painter->drawText(text, Qt::AlignVCenter | Qt::AlignLeft, option.fontMetrics.elidedText(subject, Qt::ElideRight, text.width()));
        painter->restore();
    }

private:
    HistoryModel* model_;
};

}  // namespace

QVariant HistoryModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() >= commits_.size()) return {};
    const gitlog::Commit& c = commits_[index.row()];
    if (role == Qt::DisplayRole) {
        switch (index.column()) {
        case Subject: return c.subject;
        case Author: return c.author;
        case Date: return QDateTime::fromSecsSinceEpoch(c.date).toString(QStringLiteral("yyyy-MM-dd HH:mm"));
        case Hash: return c.oid.left(7);
        }
    } else if (role == Qt::ToolTipRole) {
        if (index.column() == Author) return c.email;
        if (index.column() == Hash) return c.oid;
        if (index.column() == Subject) return c.subject;
    } else if (role == Qt::FontRole && index.column() == Hash) {
        return QFontDatabase::systemFont(QFontDatabase::FixedFont);
    }
    return {};
}

QVariant HistoryModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) return {};
    switch (section) {
    case Subject: return tr("Subject");
    case Author: return tr("Author");
    case Date: return tr("Date");
    case Hash: return tr("Commit");
    }
    return {};
}

void HistoryModel::fetchMore(const QModelIndex&) {
    if (!more_ || asked_) return;
    asked_ = true;
    emit moreWanted();
}

void HistoryModel::clear() {
    beginResetModel();
    commits_.clear();
    rows_.clear();
    layout_.clear();
    more_ = false;
    asked_ = false;
    maxLanes_ = 1;
    endResetModel();
}

void HistoryModel::append(const QList<gitlog::Commit>& commits, bool more) {
    asked_ = false;
    more_ = more;
    if (commits.isEmpty()) return;
    const QList<gitlog::Row> rows = layout_.add(commits);
    beginInsertRows({}, int(commits_.size()), int(commits_.size() + commits.size() - 1));
    commits_ += commits;
    rows_ += rows;
    for (const gitlog::Row& r : rows) maxLanes_ = std::max(maxLanes_, r.lanes);
    endInsertRows();
}

HistoryView::HistoryView(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto* bar = new QWidget(this);
    auto* barLayout = new QHBoxLayout(bar);
    barLayout->setContentsMargins(8, 4, 4, 4);
    title_ = new QLabel(tr("History"), bar);
    QFont bold = title_->font();
    bold.setBold(true);
    title_->setFont(bold);
    barLayout->addWidget(title_);
    scope_ = new QComboBox(bar);
    scope_->setObjectName(QStringLiteral("historyScope"));
    scope_->addItem(tr("This branch"));
    scope_->addItem(tr("All branches"));
    barLayout->addWidget(scope_);
    barLayout->addStretch(1);
    searchKind_ = new QComboBox(bar);
    searchKind_->setObjectName(QStringLiteral("historySearchKind"));
    searchKind_->addItem(tr("Message"));
    searchKind_->addItem(tr("Author"));
    searchKind_->addItem(tr("Commit"));
    searchKind_->addItem(tr("File"));
    barLayout->addWidget(searchKind_);
    search_ = new QLineEdit(bar);
    search_->setObjectName(QStringLiteral("historySearch"));
    search_->setPlaceholderText(tr("Search"));
    search_->setClearButtonEnabled(true);
    search_->setMinimumWidth(160);
    barLayout->addWidget(search_);
    layout->addWidget(bar);

    model_ = new HistoryModel(this);
    list_ = new QTreeView(this);
    list_->setObjectName(QStringLiteral("historyList"));
    list_->setModel(model_);
    list_->setRootIsDecorated(false);
    list_->setUniformRowHeights(true);
    list_->setAllColumnsShowFocus(true);
    list_->setItemDelegateForColumn(HistoryModel::Subject, new SubjectDelegate(model_, list_));
    list_->header()->setStretchLastSection(false);
    list_->header()->setSectionResizeMode(HistoryModel::Subject, QHeaderView::Stretch);
    list_->header()->setSectionResizeMode(HistoryModel::Author, QHeaderView::Interactive);
    list_->header()->resizeSection(HistoryModel::Author, 140);
    list_->header()->setSectionResizeMode(HistoryModel::Date, QHeaderView::ResizeToContents);
    list_->header()->setSectionResizeMode(HistoryModel::Hash, QHeaderView::ResizeToContents);
    list_->setAccessibleName(tr("Commits"));
    layout->addWidget(list_, 1);

    searchTimer_ = new QTimer(this);
    searchTimer_->setSingleShot(true);
    searchTimer_->setInterval(300);
    connect(searchTimer_, &QTimer::timeout, this, &HistoryView::queryChanged);
    connect(search_, &QLineEdit::textChanged, searchTimer_, qOverload<>(&QTimer::start));
    connect(searchKind_, &QComboBox::currentIndexChanged, this, [this] {
        if (!search_->text().isEmpty()) queryChanged();
    });
    connect(scope_, &QComboBox::currentIndexChanged, this, &HistoryView::queryChanged);
    connect(model_, &HistoryModel::moreWanted, this, [this] { load(true); });
    list_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(list_, &QTreeView::customContextMenuRequested, this, [this](const QPoint& pos) {
        const QModelIndex index = list_->indexAt(pos);
        if (!index.isValid()) return;
        const gitlog::Commit commit = model_->commit(index.row());
        QMenu menu(this);
        if (menuHook) menuHook(&menu, commit.oid);
        menu.addSeparator();
        menu.addAction(tr("Copy Commit &Hash"), this, [oid = commit.oid] { QApplication::clipboard()->setText(oid); });
        menu.addAction(tr("Copy &Subject"), this, [s = commit.subject] { QApplication::clipboard()->setText(s); });
        menu.exec(list_->viewport()->mapToGlobal(pos));
    });
    connect(list_->selectionModel(), &QItemSelectionModel::currentRowChanged, this, [this](const QModelIndex& now) {
        if (now.isValid()) emit commitChosen(model_->commit(now.row()).oid);
    });
}

void HistoryView::setRepository(GitRepository* repository) { repository_ = repository; }

void HistoryView::setColours(const Theme&) { list_->viewport()->update(); }

void HistoryView::showRef(const QString& ref) {
    const bool special = query_.reflog || !query_.lines.isEmpty() || (!query_.path.isEmpty() && search_->text().isEmpty());
    const bool changed = ref != query_.ref || model_->rowCount() == 0 || special;
    if (special) query_ = {};
    query_.ref = ref;
    title_->setText(ref.isEmpty() ? tr("History") : tr("History of %1").arg(ref));
    {
        const QSignalBlocker block(scope_);
        // A branch of the side bar: its own history.
        scope_->setEnabled(ref.isEmpty());
        if (!ref.isEmpty()) scope_->setCurrentIndex(0);
    }
    if (changed) {
        keep_.clear();
        load(false);
    }
}

void HistoryView::queryChanged() {
    const QString text = search_->text().trimmed();
    query_.grep.clear();
    query_.author.clear();
    query_.path.clear();
    query_.all = scope_->currentIndex() == 1 && query_.ref.isEmpty();
    if (!text.isEmpty()) {
        switch (searchKind_->currentIndex()) {
        case 0: query_.grep = text; break;
        case 1: query_.author = text; break;
        case 2: break;  // a commit: below
        case 3: query_.path = text; break;
        }
    }
    // A commit searched for: load() starts from it.
    keep_ = currentOid();
    load(false);
}

QString HistoryView::signature() const {
    if (!repository_) return {};
    QString s = repository_->status().oid;
    for (const gitparse::Ref& r : repository_->refs()) s += r.fullName + r.oid;
    return s;
}

void HistoryView::reload() {
    keep_ = currentOid();
    load(false);
}

void HistoryView::refreshIfMoved() {
    if (signature() != signature_) reload();
}

void HistoryView::load(bool more) {
    if (!repository_) return;
    GitRepository::LogQuery q = query_;
    if (!more) {
        model_->clear();
        signature_ = signature();
    }
    q.skip = model_->rowCount();
    // Searching: no graph (the commits found are not one line of history).
    model_->setGraph(q.grep.isEmpty() && q.author.isEmpty() && q.path.isEmpty() && !q.reflog && q.lines.isEmpty());
    if (searchKind_->currentIndex() == 2 && !search_->text().trimmed().isEmpty()) q.ref = search_->text().trimmed(), q.all = false;
    const int request = ++request_;
    loading_ = true;
    const QPointer<HistoryView> self(this);
    repository_->log(q, [self, request, q](const QList<gitlog::Commit>& commits, const QString& error) {
        if (!self || request != self->request_) return;
        self->loading_ = false;
        Q_UNUSED(error);  // a hash that is not there, a path never in it: nothing found
        self->model_->append(commits, commits.size() == q.count);
        if (!self->keep_.isEmpty() && self->choose(self->keep_)) self->keep_.clear();
        else if (!self->list_->currentIndex().isValid() && self->model_->rowCount() > 0)
            self->list_->setCurrentIndex(self->model_->index(0, 0));
    });
}

void HistoryView::setTitle(const QString& title) { title_->setText(title); }

void HistoryView::showQuery(const GitRepository::LogQuery& query, const QString& title) {
    query_ = query;
    {
        const QSignalBlocker a(search_);
        const QSignalBlocker b(scope_);
        search_->clear();
        scope_->setCurrentIndex(0);
        scope_->setEnabled(false);
    }
    title_->setText(title);
    keep_.clear();
    load(false);
}

void HistoryView::showReflog() {
    GitRepository::LogQuery q;
    q.reflog = true;
    showQuery(q, tr("Reflog: where HEAD has been"));
}

void HistoryView::showFileHistory(const QString& path) {
    GitRepository::LogQuery q;
    q.path = path;
    showQuery(q, tr("History of %1").arg(path));
}

void HistoryView::showLineHistory(const QString& path, int first, int last) {
    GitRepository::LogQuery q;
    q.lines = QStringLiteral("%1,%2:%3").arg(first).arg(last).arg(path);
    showQuery(q, first == last ? tr("History of line %1 of %2").arg(first).arg(path) : tr("History of lines %1–%2 of %3").arg(first).arg(last).arg(path));
}

QString HistoryView::currentOid() const {
    const QModelIndex i = list_->currentIndex();
    return i.isValid() ? model_->commit(i.row()).oid : QString();
}

bool HistoryView::choose(const QString& oid) {
    for (int r = 0; r < model_->rowCount(); ++r) {
        if (model_->commit(r).oid == oid) {
            list_->setCurrentIndex(model_->index(r, 0));
            list_->scrollTo(model_->index(r, 0));
            return true;
        }
    }
    return false;
}

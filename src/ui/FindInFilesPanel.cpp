// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/FindInFilesPanel.h"

#include <QAction>
#include <QCoreApplication>
#include <QDir>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QStyledItemDelegate>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "fs/Paths.h"

namespace {

constexpr int kOrderRole = Qt::UserRole + 1;  // files: their place in the search
constexpr int kPathRole = Qt::UserRole + 2;   // files: relative path
constexpr int kLineRole = Qt::UserRole + 3;   // matches
constexpr int kColumnRole = Qt::UserRole + 4;
constexpr int kBytesRole = Qt::UserRole + 5;
constexpr int kStartRole = Qt::UserRole + 6;
constexpr int kLengthRole = Qt::UserRole + 7;

// "1 match", "3 matches": the English text, without a translation loaded.
QString count(int n, const char* one, const char* many) {
    return n == 1 ? QCoreApplication::translate("FindInFilesPanel", one)
                  : QCoreApplication::translate("FindInFilesPanel", many).arg(n);
}

QToolButton* toggle(QWidget* parent, const QString& text, const QString& tip) {
    auto* button = new QToolButton(parent);
    button->setText(text);
    button->setToolTip(tip);
    button->setAccessibleName(tip);  // NF-07: not ".*" or "Aa"
    button->setCheckable(true);
    button->setAutoRaise(true);
    button->setFocusPolicy(Qt::NoFocus);
    return button;
}

// A match: its line number, dimmed, then the line with the match marked.
class ResultDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        if (!index.parent().isValid()) {  // a file
            QStyledItemDelegate::paint(painter, option, index);
            return;
        }
        QStyleOptionViewItem opt = option;
        initStyleOption(&opt, index);
        const QString text = opt.text;
        opt.text.clear();
        opt.widget->style()->drawControl(QStyle::CE_ItemViewItem, &opt, painter, opt.widget);  // background, selection
        painter->save();
        const QPalette::ColorRole role = opt.state & QStyle::State_Selected ? QPalette::HighlightedText : QPalette::Text;
        const QFontMetrics fm(opt.font);
        QRect rect = opt.rect.adjusted(4, 0, -4, 0);
        // The line number, right-aligned in a column.
        QColor dim = opt.palette.color(role);
        dim.setAlphaF(0.55f);
        painter->setPen(dim);
        painter->setFont(opt.font);
        const int numberWidth = fm.horizontalAdvance(QStringLiteral("00000"));
        painter->drawText(QRect(rect.left(), rect.top(), numberWidth, rect.height()), Qt::AlignVCenter | Qt::AlignRight,
                          QString::number(index.data(kLineRole).toInt()));
        rect.setLeft(rect.left() + numberWidth + 12);
        // The line, with the match on a highlight.
        const int start = index.data(kStartRole).toInt();
        const int length = index.data(kLengthRole).toInt();
        const QString before = text.left(start);
        const QString match = text.mid(start, length);
        const int matchX = rect.left() + fm.horizontalAdvance(before);
        const int matchWidth = fm.horizontalAdvance(match);
        if (length > 0 && matchX < rect.right()) {
            QColor mark = opt.palette.color(QPalette::Active, QPalette::Highlight);
            mark.setAlphaF(opt.state & QStyle::State_Selected ? 0.0f : 0.35f);
            painter->setPen(Qt::NoPen);
            painter->setBrush(mark);
            painter->drawRoundedRect(QRectF(matchX - 1, rect.top() + 2, matchWidth + 2, rect.height() - 4), 3, 3);
        }
        painter->setPen(opt.palette.color(role));
        painter->drawText(rect, Qt::AlignVCenter | Qt::AlignLeft, fm.elidedText(text, Qt::ElideRight, rect.width()));
        painter->restore();
    }
};

}  // namespace

FindInFilesPanel::FindInFilesPanel(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_StyledBackground);  // a theme's "ui" colours (ui/Chrome.h)
    finder_ = new plumacode::FindInFiles(this);
    connect(finder_, &plumacode::FindInFiles::found, this, &FindInFilesPanel::addResults);
    connect(finder_, &plumacode::FindInFiles::finished, this, &FindInFilesPanel::finished);
    connect(finder_, &plumacode::FindInFiles::failed, this, &FindInFilesPanel::setStatus);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 4, 6, 0);
    layout->setSpacing(4);
    auto* row = new QHBoxLayout;
    row->setSpacing(4);
    regex_ = toggle(this, QStringLiteral(".*"), tr("Regular Expression"));
    matchCase_ = toggle(this, QStringLiteral("Aa"), tr("Match Case"));
    wholeWord_ = toggle(this, QStringLiteral("“ab”"), tr("Whole Word"));
    for (QToolButton* b : {regex_, matchCase_, wholeWord_}) row->addWidget(b);
    find_ = new QLineEdit(this);
    find_->setPlaceholderText(tr("Find in files"));
    find_->setAccessibleName(tr("Find in files"));
    find_->installEventFilter(this);
    row->addWidget(find_, 3);
    where_ = new QLineEdit(this);
    where_->setPlaceholderText(tr("Where: *.cpp, -build/"));
    where_->setAccessibleName(tr("Where"));
    where_->setToolTip(tr("Comma-separated: \"*.cpp\" searches only those files, \"-*.min.js\" leaves files out, "
                          "\"-build/\" leaves folders out."));
    where_->installEventFilter(this);
    row->addWidget(where_, 2);
    auto* findButton = new QToolButton(this);
    findButton->setText(tr("Find"));
    findButton->setFocusPolicy(Qt::NoFocus);
    connect(findButton, &QToolButton::clicked, this, &FindInFilesPanel::search);
    row->addWidget(findButton);
    auto* closeButton = new QToolButton(this);
    closeButton->setText(QStringLiteral("✕"));
    closeButton->setToolTip(tr("Close (Esc)"));
    closeButton->setAccessibleName(tr("Close"));
    closeButton->setAutoRaise(true);
    closeButton->setFocusPolicy(Qt::NoFocus);
    connect(closeButton, &QToolButton::clicked, this, &FindInFilesPanel::close);
    row->addWidget(closeButton);
    layout->addLayout(row);

    status_ = new QLabel(this);
    status_->setContentsMargins(4, 0, 4, 0);
    layout->addWidget(status_);

    results_ = new QTreeWidget(this);
    results_->setHeaderHidden(true);
    results_->setAccessibleName(tr("Results"));
    results_->setUniformRowHeights(true);
    results_->setFrameShape(QFrame::NoFrame);
    results_->setIndentation(12);
    results_->setItemDelegate(new ResultDelegate(results_));
    QFont code = QFontDatabase::systemFont(QFontDatabase::FixedFont);  // the lines are code
    code.setPointSizeF(results_->font().pointSizeF());
    results_->setFont(code);
    results_->installEventFilter(this);
    layout->addWidget(results_, 1);
    connect(results_, &QTreeWidget::itemClicked, this, &FindInFilesPanel::activate);
    setMinimumHeight(120);
}

void FindInFilesPanel::setSource(const QString& root, std::function<QStringList()> files) {
    root_ = root;
    files_ = std::move(files);
}

void FindInFilesPanel::open(const QString& text) {
    show();
    if (!text.isEmpty()) find_->setText(text);
    find_->setFocus();
    find_->selectAll();
}

void FindInFilesPanel::close() {
    finder_->cancel();
    hide();
    emit closed();
}

plumacode::SearchOptions FindInFilesPanel::options() const {
    return {regex_->isChecked(), matchCase_->isChecked(), wholeWord_->isChecked()};
}

void FindInFilesPanel::setOptions(const plumacode::SearchOptions& options) {
    regex_->setChecked(options.regex);
    matchCase_->setChecked(options.matchCase);
    wholeWord_->setChecked(options.wholeWord);
}

QString FindInFilesPanel::status() const {
    return status_->text();
}

void FindInFilesPanel::setStatus(const QString& text) {
    status_->setText(text);
}

bool FindInFilesPanel::search() {
    if (root_.isEmpty()) {
        setStatus(tr("Open a folder to find in its files."));
        return false;
    }
    plumacode::FindInFilesRequest request;
    request.root = root_;
    // A server's agent lists the files itself (R-18): no need to wait for the index.
    const bool remote = plumacode::paths::isRemote(root_);
    request.files = files_ && !remote ? files_() : QStringList();
    request.filter = filter_;
    waiting_ = !remote && request.files.isEmpty() && listing_;
    if (waiting_) {
        results_->clear();
        setStatus(tr("Listing the folder's files…"));
        return true;
    }
    request.pattern = find_->text();
    request.options = options();
    request.where = where_->text();
    results_->clear();
    matches_ = 0;
    fileCount_ = 0;
    QString error;
    if (!finder_->start(request, &error)) {
        setStatus(error.isEmpty() ? tr("Nothing to find.") : tr("Invalid: %1").arg(error));
        return false;
    }
    searchedRoot_ = root_;
    setStatus(tr("Searching…"));
    return true;
}

void FindInFilesPanel::addResults(const QList<plumacode::FileMatches>& files) {
    const bool first = results_->topLevelItemCount() == 0;
    QFont bold = results_->font();
    bold.setBold(true);
    for (const plumacode::FileMatches& file : files) {
        auto* item = new QTreeWidgetItem;
        item->setText(0, QStringLiteral("%1  (%2)").arg(file.path).arg(file.matches.size()));
        item->setFont(0, bold);
        item->setData(0, kOrderRole, file.order);
        item->setData(0, kPathRole, file.path);
        item->setToolTip(0, plumacode::paths::display(searchedRoot_ + u'/' + file.path));
        for (const plumacode::LineMatch& m : file.matches) {
            auto* child = new QTreeWidgetItem(item);
            child->setText(0, m.text);
            child->setData(0, kLineRole, m.line);
            child->setData(0, kColumnRole, qint64(m.column));
            child->setData(0, kBytesRole, qint64(m.bytes));
            child->setData(0, kStartRole, m.start);
            child->setData(0, kLengthRole, m.length);
        }
        // In the order of the files, whichever finished first.
        int lo = 0;
        int hi = results_->topLevelItemCount();
        while (lo < hi) {
            const int mid = (lo + hi) / 2;
            if (results_->topLevelItem(mid)->data(0, kOrderRole).toInt() < file.order) lo = mid + 1;
            else hi = mid;
        }
        results_->insertTopLevelItem(lo, item);
        item->setExpanded(true);
        matches_ += int(file.matches.size());
        ++fileCount_;
    }
    setStatus(tr("Searching… %1 in %2").arg(count(matches_, "1 match", "%1 matches"), count(fileCount_, "1 file", "%1 files")));
    if (first && results_->topLevelItemCount() > 0) results_->scrollToTop();
}

void FindInFilesPanel::finished(int searched, int matches, bool complete) {
    Q_UNUSED(matches);
    QString text;
    if (matches_ == 0) text = tr("No results in %1").arg(count(searched, "1 file", "%1 files"));
    else text = tr("%1 in %2").arg(count(matches_, "1 match", "%1 matches"), count(fileCount_, "1 file", "%1 files"));
    if (!complete && matches_ > 0) text += tr(" (stopped)");
    setStatus(text);
}

void FindInFilesPanel::activate(QTreeWidgetItem* item) {
    if (!item) return;
    if (!item->parent()) {  // a file: its first match
        if (item->childCount() == 0) return;
        item = item->child(0);
    }
    results_->setCurrentItem(item);
    const QString path = searchedRoot_ + u'/' + item->parent()->data(0, kPathRole).toString();
    emit openRequested(path, item->data(0, kLineRole).toInt(), item->data(0, kColumnRole).toLongLong(),
                       item->data(0, kBytesRole).toLongLong());
}

void FindInFilesPanel::filesListed() {
    listing_ = false;
    if (waiting_) search();
}

bool FindInFilesPanel::showResult(int step) {
    // Every match, in order; the current one, if any, is where the step starts.
    QList<QTreeWidgetItem*> all;
    for (int f = 0; f < results_->topLevelItemCount(); ++f) {
        QTreeWidgetItem* file = results_->topLevelItem(f);
        for (int m = 0; m < file->childCount(); ++m) all.append(file->child(m));
    }
    if (all.isEmpty()) return false;
    const qsizetype current = all.indexOf(results_->currentItem());
    qsizetype next = current < 0 ? (step > 0 ? 0 : all.size() - 1) : (current + step + all.size()) % all.size();
    activate(all[next]);
    results_->scrollToItem(all[next]);
    return true;
}

bool FindInFilesPanel::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::KeyPress) {
        const auto* key = static_cast<QKeyEvent*>(event);
        if (key->key() == Qt::Key_Escape) {
            close();
            return true;
        }
        if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
            if (watched == results_) activate(results_->currentItem());
            else search();
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

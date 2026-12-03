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
#include <QMenu>
#include <QPainter>
#include <QPushButton>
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

// The texts count() is given, for lupdate (they were not translated).
[[maybe_unused]] constexpr const char* kCountTexts[] = {
    QT_TRANSLATE_NOOP("FindInFilesPanel", "1 match"),        QT_TRANSLATE_NOOP("FindInFilesPanel", "%1 matches"),
    QT_TRANSLATE_NOOP("FindInFilesPanel", "1 file"),         QT_TRANSLATE_NOOP("FindInFilesPanel", "%1 files"),
    QT_TRANSLATE_NOOP("FindInFilesPanel", "1 filtered out"), QT_TRANSLATE_NOOP("FindInFilesPanel", "%1 filtered out"),
};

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

    // B-21: a view of the side bar, as VS Code's Search: the fields one under another.
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 6, 6, 0);
    layout->setSpacing(4);
    auto* findRow = new QHBoxLayout;
    findRow->setSpacing(2);
    find_ = new QLineEdit(this);
    find_->setPlaceholderText(tr("Find in files"));
    find_->setAccessibleName(tr("Find in files"));
    find_->installEventFilter(this);
    findRow->addWidget(find_, 1);
    regex_ = toggle(this, QStringLiteral(".*"), tr("Regular Expression"));
    matchCase_ = toggle(this, QStringLiteral("Aa"), tr("Match Case"));
    wholeWord_ = toggle(this, QStringLiteral("“ab”"), tr("Whole Word"));
    for (QToolButton* b : {regex_, matchCase_, wholeWord_}) findRow->addWidget(b);
    layout->addLayout(findRow);

    // B-22: what the matches become.
    auto* replaceRow = new QHBoxLayout;
    replaceRow->setSpacing(2);
    replace_ = new QLineEdit(this);
    replace_->setPlaceholderText(tr("Replace"));
    replace_->setAccessibleName(tr("Replace With"));
    replace_->setToolTip(tr("With a regular expression, $1 to $99 are its groups and $0 the whole match."));
    replace_->installEventFilter(this);
    replaceRow->addWidget(replace_, 1);
    replaceAllButton_ = new QToolButton(this);
    replaceAllButton_->setText(tr("Replace All"));
    replaceAllButton_->setToolTip(tr("Replace every match in every file (Cmd/Ctrl+Alt+Enter)"));
    replaceAllButton_->setFocusPolicy(Qt::NoFocus);
    connect(replaceAllButton_, &QToolButton::clicked, this, [this] { askToReplace(); });
    replaceRow->addWidget(replaceAllButton_);
    layout->addLayout(replaceRow);

    where_ = new QLineEdit(this);
    where_->setPlaceholderText(tr("Where: *.cpp, -build/"));
    where_->setAccessibleName(tr("Where"));
    where_->setToolTip(tr("Comma-separated: \"*.cpp\" searches only those files, \"-*.min.js\" leaves files out, "
                          "\"-build/\" leaves folders out."));
    where_->installEventFilter(this);
    layout->addWidget(where_);

    // B-23: filters on the results, one after another, as `grep -v | grep -v`.
    filterField_ = new QLineEdit(this);
    filterField_->setPlaceholderText(tr("Filter results: text, +text, path:folder/"));
    filterField_->setAccessibleName(tr("Filter Results"));
    filterField_->setToolTip(tr("Enter adds a filter on the results, applied to what the previous ones left:\n"
                                "text  leaves out the lines with it (as written: case, quotes, spaces)\n"
                                "+text  keeps only the lines with it\n"
                                "path:folder/  the same with the files' paths\n"
                                "/regex/  a regular expression (/regex/i: any case)"));
    filterField_->installEventFilter(this);
    layout->addWidget(filterField_);
    filterList_ = new QWidget(this);
    filterRows_ = new QVBoxLayout(filterList_);
    filterRows_->setContentsMargins(0, 0, 0, 0);
    filterRows_->setSpacing(0);
    filterList_->hide();
    layout->addWidget(filterList_);

    // Replace All asks here, in the view, before it changes the files.
    confirm_ = new QWidget(this);
    auto* confirmColumn = new QVBoxLayout(confirm_);
    confirmColumn->setContentsMargins(4, 2, 0, 2);
    confirmColumn->setSpacing(4);
    confirmText_ = new QLabel(confirm_);
    confirmText_->setWordWrap(true);
    confirmColumn->addWidget(confirmText_);
    auto* confirmRow = new QHBoxLayout;
    confirmRow->setSpacing(4);
    confirmRow->addStretch();
    auto* yes = new QToolButton(confirm_);
    yes->setText(tr("Replace"));
    auto* no = new QToolButton(confirm_);
    no->setText(tr("Cancel"));
    confirmRow->addWidget(yes);
    confirmRow->addWidget(no);
    confirmColumn->addLayout(confirmRow);
    connect(yes, &QToolButton::clicked, this, [this] {
        confirm_->hide();
        replaceAll();
    });
    connect(no, &QToolButton::clicked, this, [this] {
        confirm_->hide();
        find_->setFocus();
    });
    confirm_->hide();
    layout->addWidget(confirm_);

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
    // B-22: a file's or a match's own replace.
    results_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(results_, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        QTreeWidgetItem* item = results_->itemAt(pos);
        if (!item) return;
        QMenu menu(this);
        if (replacer_) {
            if (item->parent()) menu.addAction(tr("Replace"), this, [this, item] { replaceMatch(item); });
            menu.addAction(tr("Replace in This File"), this, [this, item] { replaceInFile(item); });
            menu.addSeparator();
        }
        // B-23: a filter from a result.
        QTreeWidgetItem* file = item->parent() ? item->parent() : item;
        const QString path = file->data(0, kPathRole).toString();
        if (item->parent()) {
            // The line as it is (without the "…" of a long one's cut), at once.
            QString line = item->text(0);
            if (line.startsWith(u'…')) line.remove(0, 1);
            if (line.endsWith(u'…')) line.chop(1);
            plumacode::ResultFilter filter;
            filter.text = line.trimmed();
            if (!filter.text.isEmpty())
                menu.addAction(tr("Filter Out Lines Like This"), this, [this, filter] { addFilter(filter); });
        }
        menu.addAction(tr("Filter Out This File"), this, [this, path] { addFilter(QStringLiteral("path:") + path); });
        const qsizetype slash = path.lastIndexOf(u'/');
        if (slash > 0)
            menu.addAction(tr("Filter Out This Folder"), this,
                           [this, path, slash] { addFilter(QStringLiteral("path:") + path.left(slash + 1)); });
        menu.exec(results_->viewport()->mapToGlobal(pos));
    });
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
    // B-21: a view of the side bar stays; the focus goes back to the document.
    if (confirm_) confirm_->hide();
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
    counting_ = false;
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
    visible_ = 0;
    visibleFiles_ = 0;
    removed_.fill(0, filters_.size());
    updateFilterCounts();
    QString error;
    if (!finder_->start(request, &error)) {
        setStatus(error.isEmpty() ? tr("Nothing to find.") : tr("Invalid: %1").arg(error));
        return false;
    }
    searchedRoot_ = root_;
    searchedPattern_ = request.pattern;
    searchedOptions_ = request.options;
    confirm_->hide();
    complete_ = true;
    counting_ = true;
    setStatus(tr("Searching…"));
    return true;
}

void FindInFilesPanel::addResults(const QList<plumacode::FileMatches>& files) {
    const bool first = results_->topLevelItemCount() == 0;
    QFont bold = results_->font();
    bold.setBold(true);
    for (const plumacode::FileMatches& file : files) {
        auto* item = new QTreeWidgetItem;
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
        visible_ += filterFile(item);
    }
    if (!filters_.isEmpty()) updateFilterCounts();
    updateStatus();
    if (first && results_->topLevelItemCount() > 0) results_->scrollToTop();
}

void FindInFilesPanel::finished(int searched, int matches, bool complete) {
    Q_UNUSED(matches);
    searchedFiles_ = searched;
    complete_ = complete;
    updateStatus();
    if (!note_.isEmpty()) setStatus(note_ + u' ' + status());
    note_.clear();
}

QString FindInFilesPanel::countText() const {
    QString text = tr("%1 in %2").arg(count(visible_, "1 match", "%1 matches"), count(visibleFiles_, "1 file", "%1 files"));
    if (visible_ < matches_) text += u' ' + tr("(%1 filtered out)").arg(matches_ - visible_);
    return text;
}

void FindInFilesPanel::updateStatus() {
    if (!counting_) return;
    if (isSearching()) {
        setStatus(matches_ == 0 ? tr("Searching…") : tr("Searching… %1").arg(countText()));
        return;
    }
    QString text = matches_ == 0 ? tr("No results in %1").arg(count(searchedFiles_, "1 file", "%1 files")) : countText();
    if (!complete_ && matches_ > 0) text += tr(" (stopped)");
    setStatus(text);
}

// The file's matches the filters leave out, hidden, and the file if none is left. Returns how
// many are left; counts what each filter left out.
int FindInFilesPanel::filterFile(QTreeWidgetItem* file) {
    const QString path = file->data(0, kPathRole).toString();
    int shown = 0;
    for (int m = 0; m < file->childCount(); ++m) {
        QTreeWidgetItem* match = file->child(m);
        const int stage = plumacode::stageRemoving(filters_, match->text(0), path);
        match->setHidden(stage >= 0);
        if (stage >= 0) ++removed_[stage];
        else ++shown;
    }
    file->setHidden(shown == 0);
    file->setText(0, QStringLiteral("%1  (%2)").arg(path).arg(shown));
    if (shown > 0) ++visibleFiles_;
    return shown;
}

void FindInFilesPanel::applyFilters() {
    removed_.fill(0, filters_.size());
    visible_ = 0;
    visibleFiles_ = 0;
    for (int i = 0; i < results_->topLevelItemCount(); ++i) visible_ += filterFile(results_->topLevelItem(i));
    updateFilterCounts();
    updateStatus();
    confirm_->hide();  // what it would replace has changed
}

bool FindInFilesPanel::addFilter(const QString& text) {
    QString error;
    std::optional<plumacode::ResultFilter> filter = plumacode::ResultFilter::parse(text, &error);
    if (!filter) {
        if (!error.isEmpty()) setStatus(tr("Invalid filter: %1").arg(error));
        return false;
    }
    addFilter(*filter);
    return true;
}

void FindInFilesPanel::addFilter(const plumacode::ResultFilter& filter) {
    filters_.append(filter);
    showFilters();
    applyFilters();
}

void FindInFilesPanel::editFilter(int index) {
    if (index < 0 || index >= filters_.size()) return;
    editing_ = index;
    filterField_->setText(filters_[index].written());
    filterField_->setFocus();
    filterField_->selectAll();
    showFilters();  // the one being edited, marked
}

void FindInFilesPanel::cancelEdit() {
    if (editing_ < 0) return;
    editing_ = -1;
    filterField_->clear();
    showFilters();
}

// Enter in the filter field: a new filter, or the one being edited changed in its place
// (emptied, removed).
bool FindInFilesPanel::commitFilter() {
    const QString text = filterField_->text();
    if (editing_ < 0) {
        if (!addFilter(text)) return false;
        filterField_->clear();
        return true;
    }
    const int index = editing_;
    if (text.trimmed().isEmpty()) {
        editing_ = -1;
        removeFilter(index);
        return true;
    }
    QString error;
    std::optional<plumacode::ResultFilter> filter = plumacode::ResultFilter::parse(text, &error);
    if (!filter) {
        if (!error.isEmpty()) setStatus(tr("Invalid filter: %1").arg(error));
        return false;
    }
    filter->enabled = filters_[index].enabled;
    filters_[index] = *filter;
    editing_ = -1;
    filterField_->clear();
    showFilters();
    applyFilters();
    return true;
}

void FindInFilesPanel::removeFilter(int index) {
    if (index < 0 || index >= filters_.size()) return;
    if (editing_ >= 0) {  // what was being edited is gone or has moved
        editing_ = -1;
        filterField_->clear();
    }
    filters_.removeAt(index);
    showFilters();
    applyFilters();
}

void FindInFilesPanel::setFilterEnabled(int index, bool enabled) {
    if (index < 0 || index >= filters_.size() || filters_[index].enabled == enabled) return;
    filters_[index].enabled = enabled;
    showFilters();
    applyFilters();
}

void FindInFilesPanel::clearFilters() {
    if (filters_.isEmpty()) return;
    if (editing_ >= 0) {
        editing_ = -1;
        filterField_->clear();
    }
    filters_.clear();
    showFilters();
    applyFilters();
}

// One row per filter, in their order: the filter (a click turns it off and on), how many it
// left out, and × to remove it; then Clear Filters.
void FindInFilesPanel::showFilters() {
    while (QLayoutItem* row = filterRows_->takeAt(0)) {
        if (row->widget()) row->widget()->deleteLater();
        delete row;
    }
    filterButtons_.clear();
    filterCounts_.clear();
    for (int i = 0; i < filters_.size(); ++i) {
        const plumacode::ResultFilter& f = filters_[i];
        auto* row = new QWidget(filterList_);
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(2);
        auto* button = new QPushButton(row);
        button->setObjectName(QStringLiteral("resultFilter"));
        button->setFlat(true);
        button->setFocusPolicy(Qt::NoFocus);
        button->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);  // a long one is cut, not the view widened
        // A list, not a row of buttons: on the panel, its text to the left (ui/Chrome.cpp colours it).
        button->setStyleSheet(QStringLiteral("QPushButton { text-align: left; border: none; padding: 1px 4px; }"));
        QFont font = button->font();
        font.setStrikeOut(!f.enabled);
        button->setFont(font);
        const QString what = f.keep ? (f.onPath ? tr("Keeps only the files whose path has %1") : tr("Keeps only the lines with %1"))
                                    : (f.onPath ? tr("Leaves out the files whose path has %1") : tr("Leaves out the lines with %1"));
        button->setToolTip(what.arg(f.text) + u'\n' + (f.enabled ? tr("Click to turn it off.") : tr("Off: click to turn it on.")) +
                           u'\n' + tr("Right-click to edit it."));
        button->setAccessibleName(what.arg(f.text));
        connect(button, &QPushButton::clicked, this, [this, i] { setFilterEnabled(i, !filters_[i].enabled); });
        // Its menu: edit it (in the filter field), turn it off or on, remove it.
        button->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(button, &QPushButton::customContextMenuRequested, this, [this, i, button](const QPoint& pos) {
            if (i >= filters_.size()) return;
            QMenu menu(this);
            menu.addAction(tr("Edit Filter"), this, [this, i] { editFilter(i); });
            menu.addAction(filters_[i].enabled ? tr("Turn Off") : tr("Turn On"), this,
                           [this, i] { setFilterEnabled(i, !filters_[i].enabled); });
            menu.addAction(tr("Remove Filter"), this, [this, i] { removeFilter(i); });
            menu.exec(button->mapToGlobal(pos));
        });
        if (i == editing_) {  // being edited in the field
            QFont edited = button->font();
            edited.setItalic(true);
            button->setFont(edited);
        }
        h->addWidget(button, 1);
        auto* left = new QLabel(row);
        left->setContentsMargins(4, 0, 4, 0);
        h->addWidget(left);
        auto* remove = new QToolButton(row);
        remove->setObjectName(QStringLiteral("removeResultFilter"));
        remove->setText(QStringLiteral("×"));
        remove->setAutoRaise(true);
        remove->setFocusPolicy(Qt::NoFocus);
        remove->setToolTip(tr("Remove Filter"));
        remove->setAccessibleName(tr("Remove Filter"));
        connect(remove, &QToolButton::clicked, this, [this, i] { removeFilter(i); });
        h->addWidget(remove);
        filterRows_->addWidget(row);
        filterButtons_.append(button);
        filterCounts_.append(left);
    }
    if (filters_.size() > 1) {
        auto* clear = new QToolButton(filterList_);
        clear->setObjectName(QStringLiteral("clearResultFilters"));
        clear->setText(tr("Clear Filters"));
        clear->setAutoRaise(true);
        clear->setFocusPolicy(Qt::NoFocus);
        connect(clear, &QToolButton::clicked, this, &FindInFilesPanel::clearFilters);
        filterRows_->addWidget(clear, 0, Qt::AlignRight);
    }
    filterList_->setVisible(!filters_.isEmpty());
    updateFilterCounts();
}

void FindInFilesPanel::updateFilterCounts() {
    for (int i = 0; i < filterButtons_.size() && i < filters_.size(); ++i) {
        const plumacode::ResultFilter& f = filters_[i];
        filterButtons_[i]->setText((f.keep ? QStringLiteral("+ ") : QStringLiteral("− ")) +
                                   (f.onPath ? QStringLiteral("path:") : QString()) + (f.regex ? f.text : u'“' + f.text + u'”'));
        // How many it left out, beside it.
        filterCounts_[i]->setText(f.enabled ? QString::number(leftOutBy(i)) : QString());
        filterCounts_[i]->setToolTip(count(leftOutBy(i), "1 filtered out", "%1 filtered out"));
    }
}

void FindInFilesPanel::activate(QTreeWidgetItem* item) {
    if (!item) return;
    if (!item->parent()) {  // a file: its first match the filters leave
        QTreeWidgetItem* first = nullptr;
        for (int m = 0; m < item->childCount() && !first; ++m)
            if (!item->child(m)->isHidden()) first = item->child(m);
        if (!first) return;
        item = first;
    }
    results_->setCurrentItem(item);
    const QString path = searchedRoot_ + u'/' + item->parent()->data(0, kPathRole).toString();
    emit openRequested(path, item->data(0, kLineRole).toInt(), item->data(0, kColumnRole).toLongLong(),
                       item->data(0, kBytesRole).toLongLong());
}

void FindInFilesPanel::askToReplace() {
    if (!replacer_ || isSearching() || visible_ == 0) {
        if (visible_ == 0 && !isSearching()) setStatus(tr("Nothing to replace: find first."));
        return;
    }
    confirmText_->setText(tr("Replace %1 in %2 with “%3”?")
                              .arg(count(visible_, "1 match", "%1 matches"), count(visibleFiles_, "1 file", "%1 files"), replace_->text()));
    if (visible_ < matches_)
        confirmText_->setText(confirmText_->text() + u' ' + tr("The %1 filtered out stay as they are.").arg(matches_ - visible_));
    confirm_->show();
}

bool FindInFilesPanel::isAskingToReplace() const {
    return confirm_ && !confirm_->isHidden();
}

int FindInFilesPanel::replaceAll() {
    QList<QTreeWidgetItem*> files;
    for (int i = 0; i < results_->topLevelItemCount(); ++i) files << results_->topLevelItem(i);
    return replaceItems(files, nullptr);
}

int FindInFilesPanel::replaceInFile(QTreeWidgetItem* item) {
    if (!item) return 0;
    return replaceItems({item->parent() ? item->parent() : item}, nullptr);
}

int FindInFilesPanel::replaceMatch(QTreeWidgetItem* match) {
    if (!match || !match->parent()) return 0;
    return replaceItems({match->parent()}, match);
}

int FindInFilesPanel::replaceItems(const QList<QTreeWidgetItem*>& files, QTreeWidgetItem* onlyMatch) {
    if (!replacer_ || files.isEmpty() || isSearching()) return 0;
    plumacode::TextSearch matcher;
    if (!matcher.setPattern(searchedPattern_, searchedOptions_)) return 0;
    int replaced = 0, changedFiles = 0, failed = 0;
    auto where = [](QTreeWidgetItem* match) {
        return std::pair{match->data(0, kLineRole).toInt(), qsizetype(match->data(0, kColumnRole).toLongLong())};
    };
    for (QTreeWidgetItem* file : files) {
        if (file->isHidden()) continue;  // B-23: what the filters leave out stays
        const QString path = searchedRoot_ + u'/' + file->data(0, kPathRole).toString();
        std::optional<QList<std::pair<int, qsizetype>>> at;
        if (onlyMatch) {
            at = QList{where(onlyMatch)};
        } else {
            QList<std::pair<int, qsizetype>> shown;
            for (int m = 0; m < file->childCount(); ++m)
                if (!file->child(m)->isHidden()) shown << where(file->child(m));
            if (shown.size() < file->childCount()) at = shown;  // only those the filters leave
        }
        const int n = replacer_(path, matcher, replace_->text(), at);
        if (n < 0) ++failed;
        else if (n > 0) {
            replaced += n;
            ++changedFiles;
        }
    }
    note_ = tr("Replaced %1 in %2.").arg(count(replaced, "1 match", "%1 matches"), count(changedFiles, "1 file", "%1 files"));
    if (failed > 0) note_ += u' ' + tr("%1 could not be changed.").arg(count(failed, "1 file", "%1 files"));
    // The results again, without what was replaced.
    find_->setText(searchedPattern_);
    setOptions(searchedOptions_);
    search();
    return replaced;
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
        for (int m = 0; m < file->childCount(); ++m)
            if (!file->child(m)->isHidden()) all.append(file->child(m));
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
            if (watched == filterField_ && editing_ >= 0) cancelEdit();  // B-23: the edit, not the view
            else close();
            return true;
        }
        if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
            // B-22: Cmd/Ctrl+Alt+Enter, as VS Code's Replace All.
            if ((key->modifiers() & Qt::ControlModifier) && (key->modifiers() & Qt::AltModifier)) {
                askToReplace();
                return true;
            }
            if (watched == results_) activate(results_->currentItem());
            else if (watched == filterField_) commitFilter();
            else search();
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

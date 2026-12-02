// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/QuickPanel.h"

#include <QAccessible>
#include <QApplication>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QMenuBar>
#include <QPainter>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

#include <algorithm>
#include <numeric>

#include "core/FuzzyMatcher.h"

namespace {

constexpr int kPositionsRole = Qt::UserRole + 1;
constexpr int kDetailRole = Qt::UserRole + 2;
constexpr int kVisibleRows = 12;
constexpr int kNameBonus = 20;  // a match within the name alone, not the category or folder

// Draws an item's text with the matched characters in bold, and its detail on the right.
class ItemDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        QStyleOptionViewItem opt = option;
        initStyleOption(&opt, index);
        const QString text = opt.text;
        // The selected row: the selection colour, see-through, under the ordinary text colour,
        // which reads well on every system and theme (styles differ in what they draw).
        painter->save();
        // A theme that styles the window (ui/Chrome.h) gets its own selection colours, solid,
        // as a text screen draws a selected line.
        const bool themed = opt.widget && opt.widget->style()->inherits("QStyleSheetStyle");
        const bool selected = opt.state & QStyle::State_Selected;
        if (selected && themed) {
            painter->fillRect(opt.rect, opt.palette.color(QPalette::Active, QPalette::Highlight));
        } else if (selected) {
            QColor highlight = opt.palette.color(QPalette::Active, QPalette::Highlight);
            highlight.setAlphaF(0.35f);
            painter->setRenderHint(QPainter::Antialiasing);
            painter->setPen(Qt::NoPen);
            painter->setBrush(highlight);
            painter->drawRoundedRect(QRectF(opt.rect).adjusted(1, 1, -1, -1), 4, 4);
        }
        const QPalette::ColorRole role = selected && themed ? QPalette::HighlightedText : QPalette::Text;
        QRect rect = opt.rect.adjusted(10, 0, -10, 0);

        QFont bold = opt.font;
        bold.setBold(true);

        // The detail first, so that the text knows how much room is left. The text (a name)
        // keeps its room; a detail too long for the rest (a path) loses its middle.
        const QString detail = index.data(kDetailRole).toString();
        if (!detail.isEmpty()) {
            QColor dim = opt.palette.color(role);
            dim.setAlphaF(0.6f);
            painter->setPen(dim);
            painter->setFont(opt.font);
            const int room = std::max(0, rect.width() - QFontMetrics(bold).horizontalAdvance(text) - 16);
            const QString shown = opt.fontMetrics.elidedText(detail, Qt::ElideMiddle, room);
            if (!shown.isEmpty()) {
                painter->drawText(rect, Qt::AlignVCenter | Qt::AlignRight, shown);
                rect.setRight(rect.right() - opt.fontMetrics.horizontalAdvance(shown) - 16);
            }
        }

        const QList<int> positions = index.data(kPositionsRole).value<QList<int>>();
        painter->setPen(opt.palette.color(role));
        int x = rect.left();
        qsizetype next = 0;
        for (qsizetype i = 0; i < text.size() && x < rect.right();) {
            const bool matched = next < positions.size() && positions[next] == i;
            // A run of characters with the same weight.
            qsizetype end = i + 1;
            if (matched) {
                ++next;
                while (end < text.size() && next < positions.size() && positions[next] == end) {
                    ++end;
                    ++next;
                }
            } else {
                while (end < text.size() && (next >= positions.size() || positions[next] != end)) ++end;
            }
            const QString run = text.mid(i, end - i);
            const QFont& font = matched ? bold : opt.font;
            painter->setFont(font);
            const int width = QFontMetrics(font).horizontalAdvance(run);
            const QRect runRect(x, rect.top(), rect.right() - x, rect.height());
            painter->drawText(runRect, Qt::AlignVCenter | Qt::AlignLeft, QFontMetrics(font).elidedText(run, Qt::ElideRight, runRect.width()));
            x += width;
            i = end;
        }
        painter->restore();
    }

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        QSize size = QStyledItemDelegate::sizeHint(option, index);
        size.setHeight(std::max(size.height(), option.fontMetrics.height() + 10));
        return size;
    }
};

}  // namespace

QuickPanel::QuickPanel(QWidget* parent) : QFrame(parent) {
    setFrameShape(QFrame::StyledPanel);
    setAutoFillBackground(true);
    setBackgroundRole(QPalette::Window);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 6, 6, 6);
    layout->setSpacing(4);
    field_ = new QLineEdit(this);
    field_->setClearButtonEnabled(false);
    field_->installEventFilter(this);
    list_ = new QListWidget(this);
    list_->setFocusPolicy(Qt::NoFocus);
    list_->setItemDelegate(new ItemDelegate(list_));
    list_->setUniformItemSizes(true);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setFrameShape(QFrame::NoFrame);
    layout->addWidget(field_);
    layout->addWidget(list_);
    connect(field_, &QLineEdit::textChanged, this, &QuickPanel::filter);
    // NF-07: the focus stays in the field; screen readers hear the row that the arrows move to,
    // as when the list itself has the focus.
    list_->setAccessibleName(tr("Results"));
    connect(list_, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0 && row < shown_.size()) emit highlighted(shown_[row].id);
        if (row < 0 || !QAccessible::isActive() || !isOpen()) return;
        QAccessibleEvent event(list_, QAccessible::Focus);
        event.setChild(row);
        QAccessible::updateAccessibility(&event);
    });
    connect(list_, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        list_->setCurrentItem(item);
        accept();
    });
    // Clicking anywhere else closes it.
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget*, QWidget* now) {
        if (isOpen() && now && now != field_ && !isAncestorOf(now)) close();
    });
    parent->installEventFilter(this);  // follows the window's size
    hide();
}

QuickPanel::~QuickPanel() {
    // Destroying widgets moves the focus: the panel must not hear about it half destroyed.
    disconnect(qApp, nullptr, this, nullptr);
}

void QuickPanel::open(const QList<Item>& items, const QString& placeholder) {
    if (!isOpen()) {
        QWidget* focus = QApplication::focusWidget();
        returnFocus_ = focus && !isAncestorOf(focus) ? focus : nullptr;
    }
    items_ = items;
    lastPattern_.clear();
    candidates_.clear();
    field_->setPlaceholderText(placeholder);
    field_->setAccessibleName(placeholder);
    field_->blockSignals(true);
    field_->clear();
    field_->blockSignals(false);
    filter();
    place();
    show();
    raise();
    field_->setFocus(Qt::PopupFocusReason);
}

void QuickPanel::close() {
    hold_ = Qt::NoModifier;
    if (!isOpen()) return;
    hide();
    if (returnFocus_) returnFocus_->setFocus(Qt::PopupFocusReason);
    emit closed();
}

void QuickPanel::setItems(const QList<Item>& items) {
    items_ = items;
    lastPattern_.clear();
    candidates_.clear();
    filter();
}

QString QuickPanel::query() const {
    const QString text = field_->text();
    return lineSuffix_ ? text.section(u':', 0, 0) : text;
}

QList<QuickPanel::Item> QuickPanel::shown() const {
    return shown_;
}

int QuickPanel::currentRow() const {
    return list_->currentRow();
}

void QuickPanel::setCurrentRow(int row) {
    if (list_->count() > 0) list_->setCurrentRow(std::clamp(row, 0, list_->count() - 1));
}

void QuickPanel::filter() {
    const QString query = this->query();
    // The characters that must match, folded, without spaces.
    auto fold = [](QChar c) {
        const char16_t u = c.unicode();
        return u < 128 ? QChar(u >= 'A' && u <= 'Z' ? char16_t(u + 32) : u) : c.toCaseFolded();
    };
    QString pattern;
    for (const QChar c : query)
        if (!c.isSpace()) pattern += fold(c);
    // Typing one more character narrows the last results: only those can still match. With
    // tens of thousands of files (Goto Anything), this keeps each key press short.
    const bool narrowing = !lastPattern_.isEmpty() && pattern.startsWith(lastPattern_);
    QList<qsizetype> all;
    if (!narrowing) {
        all.resize(items_.size());
        std::iota(all.begin(), all.end(), qsizetype(0));
    }
    const QList<qsizetype>& look = narrowing ? candidates_ : all;
    struct Scored {
        int score;
        qsizetype order;
        plumacode::FuzzyMatch match;
    };
    QList<Scored> scored;
    QList<qsizetype> matched;
    for (const qsizetype i : look) {
        const Item& item = items_[i];
        // The characters in order, at all: most items fail here, before any scoring.
        if (!pattern.isEmpty()) {
            qsizetype j = 0;
            for (const QChar c : item.text)
                if (fold(c) == pattern[j] && ++j == pattern.size()) break;
            if (j < pattern.size()) continue;
        }
        matched.append(i);
        std::optional<plumacode::FuzzyMatch> match = plumacode::fuzzyMatch(query, item.text);
        if (!match) continue;
        if (item.nameStart > 0) {
            if (auto name = plumacode::fuzzyMatch(query, QStringView(item.text).sliced(item.nameStart));
                name && name->score + kNameBonus >= match->score) {
                for (int& p : name->positions) p += item.nameStart;
                name->score += kNameBonus;
                match = std::move(name);
            }
        }
        // Recently used items first when nothing is typed, and a little ahead otherwise.
        const int score = query.trimmed().isEmpty() ? item.recent : match->score + item.recent * 4;
        scored.append({score, i, std::move(*match)});
    }
    lastPattern_ = pattern;
    candidates_ = std::move(matched);
    // The best ones, in order (ties keep the items' order).
    auto better = [](const Scored& a, const Scored& b) { return a.score != b.score ? a.score > b.score : a.order < b.order; };
    if (scored.size() > maxShown()) {
        std::partial_sort(scored.begin(), scored.begin() + maxShown(), scored.end(), better);
        scored.resize(maxShown());
    } else {
        std::sort(scored.begin(), scored.end(), better);
    }

    list_->setUpdatesEnabled(false);
    list_->clear();
    shown_.clear();
    for (const Scored& s : scored) {
        const Item& item = items_[s.order];
        shown_.append(item);
        auto* row = new QListWidgetItem(item.text, list_);
        row->setData(kPositionsRole, QVariant::fromValue(s.match.positions));
        row->setData(kDetailRole, item.detail);
    }
    if (list_->count() > 0) list_->setCurrentRow(0);
    list_->setUpdatesEnabled(true);
    if (isOpen()) place();
}

void QuickPanel::accept() {
    const int row = list_->currentRow();
    if (row < 0 || row >= shown_.size()) {
        if (lineSuffix_ && field_->text().contains(u':')) {
            close();
            emit accepted(-1);
        }
        return;
    }
    const int id = shown_[row].id;
    close();
    emit accepted(id);
}

void QuickPanel::move(int rows) {
    const int count = list_->count();
    if (count == 0) return;
    int row = list_->currentRow() + rows;
    if (std::abs(rows) == 1) row = (row + count) % count;  // the arrows wrap around
    list_->setCurrentRow(std::clamp(row, 0, count - 1));
}

// At the top of the window, centred, as wide as fits up to 640 pixels.
void QuickPanel::place() {
    QWidget* window = parentWidget();
    const int width = std::min(640, window->width() - 32);
    const int rowHeight = list_->sizeHintForRow(0) > 0 ? list_->sizeHintForRow(0) : fontMetrics().height() + 10;
    int top = 8;
    if (auto* main = qobject_cast<QMainWindow*>(window); main && main->centralWidget())
        top += main->centralWidget()->geometry().top();  // below the toolbars and menus
    // And below a menu bar drawn inside the window (macOS's copy, K-09), which is part of it.
    for (const QMenuBar* bar : window->findChildren<QMenuBar*>())
        if (bar->isVisible() && !bar->isNativeMenuBar()) top = std::max(top, bar->mapTo(window, QPoint(0, bar->height())).y() + 8);
    // As many rows as fit in the window, up to kVisibleRows.
    const int room = window->height() - top - 8 - field_->sizeHint().height() - 16;
    const int rows = std::max(0, std::min({int(list_->count()), kVisibleRows, room / std::max(rowHeight, 1)}));
    list_->setFixedHeight(rows * rowHeight + (rows > 0 ? 2 : 0));
    list_->setVisible(rows > 0);
    adjustSize();
    setGeometry((window->width() - width) / 2, top, width, sizeHint().height());
}

bool QuickPanel::eventFilter(QObject* watched, QEvent* event) {
    if (watched == parentWidget()) {
        if (event->type() == QEvent::Resize && isOpen()) place();
        return false;
    }
    if (watched == field_ && event->type() == QEvent::KeyRelease && hold_ != Qt::NoModifier) {
        // Letting go of the key held since the panel opened (Ctrl of Ctrl+Tab) chooses.
        const int key = static_cast<QKeyEvent*>(event)->key();
        if ((hold_ == Qt::ControlModifier && key == Qt::Key_Control) || (hold_ == Qt::MetaModifier && key == Qt::Key_Meta) ||
            (hold_ == Qt::AltModifier && key == Qt::Key_Alt)) {
            accept();
            return true;
        }
    }
    if (watched == field_ && event->type() == QEvent::KeyPress) {
        auto* key = static_cast<QKeyEvent*>(event);
        switch (key->key()) {
        case Qt::Key_Tab:
        case Qt::Key_Backtab:
            // Held open (Ctrl+Tab): Tab and Shift+Tab go on through the list.
            if (hold_ == Qt::NoModifier) break;
            move(key->key() == Qt::Key_Tab ? 1 : -1);
            return true;
        case Qt::Key_Escape: close(); return true;
        case Qt::Key_Return:
        case Qt::Key_Enter: accept(); return true;
        case Qt::Key_Up: move(-1); return true;
        case Qt::Key_Down: move(1); return true;
        case Qt::Key_PageUp: move(-kVisibleRows); return true;
        case Qt::Key_PageDown: move(kVisibleRows); return true;
        default: break;
        }
    }
    return QFrame::eventFilter(watched, event);
}

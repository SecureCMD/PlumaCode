// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/FindBar.h"

#include <QAction>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QRegularExpression>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QStyle>
#include <QTimer>
#include <QToolButton>


using plumacode::TextRange;

namespace {

// Time spent counting matches or marking them on screen per change; a huge document shows
// "1000+" instead of blocking typing.
constexpr int kCountBudgetMs = 30;
constexpr int kTypingBudgetMs = 60;
constexpr int kMaxSelections = 10000;

QToolButton* toggle(QWidget* parent, const QString& text, const QString& tip, const QKeySequence& shortcut) {
    auto* button = new QToolButton(parent);
    button->setText(text);
    button->setCheckable(true);
    button->setAutoRaise(true);
    button->setFocusPolicy(Qt::NoFocus);
    button->setToolTip(QStringLiteral("%1 (%2)").arg(tip, shortcut.toString(QKeySequence::NativeText)));
    button->setAccessibleName(tip);  // NF-07: not ".*" or "Aa"
    auto* action = new QAction(button);
    action->setShortcut(shortcut);
    action->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    QObject::connect(action, &QAction::triggered, button, &QToolButton::toggle);
    parent->addAction(action);
    return button;
}

QKeySequence optionShortcut(Qt::Key key) {
#ifdef Q_OS_MACOS
    return QKeySequence(Qt::CTRL | Qt::ALT | key);  // Cmd+Option, as in Sublime Text
#else
    return QKeySequence(Qt::ALT | key);
#endif
}

QToolButton* button(QWidget* parent, const QString& text, const QString& tip = {}, const QString& name = {}) {
    auto* b = new QToolButton(parent);
    b->setText(text);
    b->setToolTip(tip);
    if (!name.isEmpty()) b->setAccessibleName(name);  // NF-07: not "↑" or "✕"
    b->setFocusPolicy(Qt::NoFocus);
    return b;
}

}  // namespace

FindBar::FindBar(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_StyledBackground);  // a theme's "ui" colours (ui/Chrome.h)
    // B-20: it floats over the document, framed.
    // With the system's look (no theme "ui" section, which colours it), its own background.
    setStyleSheet(QStringLiteral("FindBar { border: 1px solid palette(mid); border-radius: 4px; }"
                                 "FindBar[plain=\"true\"] { background: palette(window); }"
                                 "QLineEdit[state=\"none\"], QLineEdit[state=\"error\"] { color: #d1242f; }"));

    auto* grid = new QGridLayout(this);
    grid->setContentsMargins(6, 4, 6, 4);
    grid->setHorizontalSpacing(4);
    grid->setVerticalSpacing(4);

    auto* toggles = new QHBoxLayout;
    toggles->setSpacing(0);
    regex_ = toggle(this, QStringLiteral(".*"), tr("Regular Expression"), optionShortcut(Qt::Key_R));
    matchCase_ = toggle(this, QStringLiteral("Aa"), tr("Match Case"), optionShortcut(Qt::Key_C));
    wholeWord_ = toggle(this, QStringLiteral("“ab”"), tr("Whole Word"), optionShortcut(Qt::Key_W));
    for (QToolButton* b : {regex_, matchCase_, wholeWord_}) {
        toggles->addWidget(b);
        connect(b, &QToolButton::toggled, this, &FindBar::searchAsYouType);
    }
    grid->addLayout(toggles, 0, 0);

    find_ = new QLineEdit(this);
    find_->setPlaceholderText(tr("Find"));
    find_->setAccessibleName(tr("Find"));
    find_->setClearButtonEnabled(true);
    find_->installEventFilter(this);
    grid->addWidget(find_, 0, 1);
    connect(find_, &QLineEdit::textEdited, this, &FindBar::searchAsYouType);

    status_ = new QLabel(this);
    status_->setMinimumWidth(status_->fontMetrics().horizontalAdvance(QStringLiteral("00000 of 00000")));
    status_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    grid->addWidget(status_, 0, 2);

    auto* findButtons = new QHBoxLayout;
    findButtons->setSpacing(2);
    QToolButton* previous = button(this, QStringLiteral("↑"), tr("Find Previous (Shift+Enter)"), tr("Find Previous"));
    QToolButton* next = button(this, QStringLiteral("↓"), tr("Find Next (Enter)"), tr("Find Next"));
    QToolButton* all = button(this, tr("Find All"), tr("Select every match (Alt+Enter)"));
    QToolButton* closeButton = button(this, QStringLiteral("✕"), tr("Close (Esc)"), tr("Close"));
    closeButton->setAutoRaise(true);
    for (QToolButton* b : {previous, next, all, closeButton}) findButtons->addWidget(b);
    connect(previous, &QToolButton::clicked, this, &FindBar::findPrevious);
    connect(next, &QToolButton::clicked, this, &FindBar::findNext);
    connect(all, &QToolButton::clicked, this, &FindBar::selectAll);
    connect(closeButton, &QToolButton::clicked, this, &FindBar::close);
    grid->addLayout(findButtons, 0, 3);

    replace_ = new QLineEdit(this);
    replace_->setPlaceholderText(tr("Replace"));
    replace_->setAccessibleName(tr("Replace With"));
    replace_->installEventFilter(this);
    grid->addWidget(replace_, 1, 1);
    replaceRow_ = new QWidget(this);
    auto* replaceButtons = new QHBoxLayout(replaceRow_);
    replaceButtons->setContentsMargins(0, 0, 0, 0);
    replaceButtons->setSpacing(2);
    QToolButton* one = button(replaceRow_, tr("Replace"), tr("Replace and find the next match (Enter)"));
    QToolButton* every = button(replaceRow_, tr("Replace All"));
    replaceButtons->addWidget(one);
    replaceButtons->addWidget(every);
    replaceButtons->addStretch();
    connect(one, &QToolButton::clicked, this, &FindBar::replaceNext);
    connect(every, &QToolButton::clicked, this, &FindBar::replaceAll);
    grid->addWidget(replaceRow_, 1, 3);
    grid->setColumnStretch(1, 1);

    refresh_ = new QTimer(this);
    refresh_->setSingleShot(true);
    refresh_->setInterval(150);
    connect(refresh_, &QTimer::timeout, this, [this] {
        highlighted_ = {-1, -1};
        updateCount();
        highlightVisible();
    });
    hide();
}

void FindBar::setTarget(TextTarget* target) {
    if (target == live()) return;
    for (const QMetaObject::Connection& c : connections_) disconnect(c);
    connections_.clear();
    if (TextTarget* old = live()) old->clearFindHighlights();
    target_ = target;
    guard_ = target ? target->widget() : nullptr;
    highlighted_ = {-1, -1};
    if (!target) {
        setStatus({}, "");
        return;
    }
    start_ = target->selection().start;
    connections_ = target->watch(this, {[this] { scheduleRefresh(); },
                                        [this] {
                                            if (isVisible()) highlightVisible();
                                        },
                                        [this] {
                                            if (isVisible()) updateCount();
                                        }});
    if (isVisible()) {
        updateCount();
        highlightVisible();
    }
}

plumacode::SearchOptions FindBar::options() const {
    return {regex_->isChecked(), matchCase_->isChecked(), wholeWord_->isChecked()};
}

void FindBar::setOptions(const plumacode::SearchOptions& options) {
    const QSignalBlocker a(regex_), b(matchCase_), c(wholeWord_);
    regex_->setChecked(options.regex);
    matchCase_->setChecked(options.matchCase);
    wholeWord_->setChecked(options.wholeWord);
    searchAsYouType();
}

bool FindBar::isReplaceShown() const {
    return replaceRow_->isVisibleTo(this);
}

QString FindBar::status() const {
    return status_->text();
}

void FindBar::showFind() {
    open(false);
}

void FindBar::showReplace() {
    open(true);
}

void FindBar::open(bool replace) {
    replace_->setVisible(replace);
    replaceRow_->setVisible(replace);
    if (TextTarget* t = live()) {
        // A selection within a line is what to look for.
        const TextRange sel = t->selection();
        if (sel.end > sel.start && t->selectionCount() == 1) {
            const QByteArrayView selected = t->text().sliced(sel.start, sel.end - sel.start);
            if (!selected.contains('\n') && selected.size() <= 1000) {
                QString text = QString::fromUtf8(selected);
                if (regex_->isChecked()) text = QRegularExpression::escape(text);
                find_->setText(text);
            }
        }
        start_ = sel.start;
    }
    show();
    find_->setFocus();
    find_->selectAll();
    highlighted_ = {-1, -1};
    compile();
    updateCount();
    highlightVisible();
}

void FindBar::close() {
    hide();
    refresh_->stop();
    if (TextTarget* t = live()) {
        t->clearFindHighlights();
        t->widget()->setFocus();
    }
    highlighted_ = {-1, -1};
}

bool FindBar::compile() {
    QString error;
    valid_ = search_.setPattern(find_->text(), options(), &error);
    if (!valid_) setStatus(tr("Invalid: %1").arg(error), "error");
    return valid_;
}

void FindBar::searchAsYouType() {
    highlighted_ = {-1, -1};
    TextTarget* t = live();
    if (!compile() || !t) {
        if (t) t->clearFindHighlights();
        return;
    }
    if (!search_.isEmpty()) {
        // From where the search started, so that typing more narrows it down there; a huge
        // document is only searched for a moment (Enter searches all of it).
        const QByteArrayView text = t->text();
        std::optional<TextRange> match;
        const QDeadlineTimer deadline(kTypingBudgetMs);
        const auto first = [&](TextRange m) {
            match = m;
            return false;
        };
        if (search_.forEach(text, start_, -1, first, deadline) && !match)
            search_.forEach(text, 0, start_, first, deadline);
        if (match) select(match);
    }
    updateCount();
    highlightVisible();
}

std::optional<TextRange> FindBar::find(bool forward, bool wrap) const {
    TextTarget* t = live();
    if (!t || !valid_ || search_.isEmpty()) return std::nullopt;
    const QByteArrayView text = t->text();
    const auto [from, to] = t->selection();
    if (forward) {
        std::optional<TextRange> match = search_.findForward(text, to);
        // An empty match where the caret already is (a regular expression like "^"): the next.
        if (match && match->start == match->end && match->start == to && from == to)
            match = to < text.size() ? search_.findForward(text, t->positionAfter(to)) : std::nullopt;
        if (!match && wrap) match = search_.findForward(text, 0, from + 1);
        return match;
    }
    std::optional<TextRange> match = search_.findBackward(text, from);
    if (!match && wrap) match = search_.findBackward(text, text.size(), to);
    return match;
}

bool FindBar::select(std::optional<TextRange> match) {
    TextTarget* t = live();
    if (!match || !t) return false;
    t->select(*match);
    start_ = match->start;
    updateCount();  // editors report the new selection only when they repaint
    highlightVisible();
    return true;
}

bool FindBar::findNext() {
    if (!compile()) return false;
    const bool found = select(find(true, true));
    if (!found && !search_.isEmpty()) setStatus(tr("No results"), "none");
    return found;
}

bool FindBar::findPrevious() {
    if (!compile()) return false;
    const bool found = select(find(false, true));
    if (!found && !search_.isEmpty()) setStatus(tr("No results"), "none");
    return found;
}

int FindBar::selectAll() {
    TextTarget* t = live();
    if (!t || !compile() || search_.isEmpty()) return 0;
    QList<TextRange> matches;
    search_.forEach(t->text(), 0, -1, [&](TextRange m) {
        matches.append(m);
        return matches.size() < kMaxSelections;
    });
    if (matches.isEmpty()) {
        setStatus(tr("No results"), "none");
        return 0;
    }
    if (!t->selectAll(matches)) {
        // An editor without multiple selections: the first match, and the count.
        select(matches.first());
        setStatus(tr("%n match(es); this editor selects one at a time", nullptr, int(matches.size())), "");
        return int(matches.size());
    }
    close();
    return int(matches.size());
}

bool FindBar::replaceNext() {
    TextTarget* t = live();
    if (!t || !compile() || search_.isEmpty() || t->isReadOnly()) return false;
    const QByteArrayView text = t->text();
    const auto [from, to] = t->selection();
    // The selection is replaced only if it is a match; otherwise this finds the next one.
    const std::optional<TextRange> current = search_.findForward(text, from, from + 1);
    if (current && current->start == from && current->end == to) {
        const QByteArray with = search_.replacement(text, *current, replace_->text());
        t->replace({{*current, with}});
        t->select({from + with.size(), from + with.size()});
    }
    return findNext();
}

int FindBar::replaceAll() {
    TextTarget* t = live();
    if (!t || !compile() || search_.isEmpty() || t->isReadOnly()) return 0;
    const QList<std::pair<TextRange, QByteArray>> all = search_.replacements(t->text(), replace_->text());
    if (all.isEmpty()) {
        setStatus(tr("No results"), "none");
        return 0;
    }
    t->replace(all);
    refresh_->stop();
    highlighted_ = {-1, -1};
    updateCount();
    highlightVisible();
    setStatus(tr("Replaced %n", nullptr, int(all.size())), "");
    return int(all.size());
}

void FindBar::updateCount() {
    TextTarget* t = live();
    if (!t || !valid_) return;
    if (search_.isEmpty()) {
        setStatus({}, "");
        return;
    }
    const auto [from, to] = t->selection();
    int total = 0;
    int current = 0;
    const bool complete = search_.forEach(t->text(), 0, -1, [&](TextRange m) {
        ++total;
        if (m.start == from && m.end == to) current = total;
        return true;
    }, QDeadlineTimer(kCountBudgetMs));
    if (total == 0 && complete) setStatus(tr("No results"), "none");
    else if (!complete) setStatus(tr("%1+ matches").arg(total), "");
    else if (current > 0) setStatus(tr("%1 of %2").arg(current).arg(total), "");
    else setStatus(tr("%n match(es)", nullptr, total), "");
}

void FindBar::highlightVisible() {
    TextTarget* t = live();
    if (!t || !isVisible()) return;
    const TextRange range = t->visibleRange();
    if (range == highlighted_) return;
    highlighted_ = range;
    QList<TextRange> matches;
    if (valid_ && !search_.isEmpty()) {
        search_.forEach(t->text(), range.start, range.end, [&](TextRange m) {
            matches.append(m);
            return matches.size() < kMaxSelections;
        }, QDeadlineTimer(kCountBudgetMs));
    }
    t->setFindHighlights(range, matches);
}

void FindBar::scheduleRefresh() {
    if (isVisible()) refresh_->start();
}

void FindBar::setStatus(const QString& text, const char* state) {
    status_->setText(text);
    if (find_->property("state").toByteArray() != state) {
        find_->setProperty("state", QByteArray(state));
        find_->style()->unpolish(find_);
        find_->style()->polish(find_);
    }
}

bool FindBar::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() != QEvent::KeyPress) return QWidget::eventFilter(watched, event);
    auto* key = static_cast<QKeyEvent*>(event);
    if (key->key() == Qt::Key_Escape) {
        close();
        return true;
    }
    if (key->key() != Qt::Key_Return && key->key() != Qt::Key_Enter) return QWidget::eventFilter(watched, event);
    const Qt::KeyboardModifiers mods = key->modifiers() & ~Qt::KeypadModifier;
    if (watched == replace_) {
        if (mods & (Qt::ControlModifier | Qt::AltModifier)) replaceAll();
        else replaceNext();
    } else if (mods & Qt::AltModifier) {
        selectAll();
    } else if (mods & Qt::ShiftModifier) {
        findPrevious();
    } else {
        findNext();
    }
    return true;
}

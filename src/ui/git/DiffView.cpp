// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/git/DiffView.h"

#include <QCheckBox>
#include <QContextMenuEvent>
#include <QMenu>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QMap>
#include <QPixmap>
#include <QScrollArea>
#include <QSplitter>
#include <QStackedWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include <Scintilla.h>

#include <functional>

#include "core/LanguageRegistry.h"
#include "core/WordDiff.h"
#include "editor/EditorView.h"

using namespace plumacode;

namespace {

constexpr int kHeaderMarker = 17;
constexpr int kWordRemoved = INDICATOR_CONTAINER + 6;
constexpr int kWordAdded = INDICATOR_CONTAINER + 7;
constexpr int kHeaderText = INDICATOR_CONTAINER + 8;

// The sign of a diff line in the margin: '+', '-' or nothing (context, hunk headers).
char sign(char kind) { return kind == '+' || kind == '-' ? kind : ' '; }

sptr_t bgr(Rgb rgb) { return sptr_t(((rgb & 0xFF) << 16) | (rgb & 0xFF00) | ((rgb >> 16) & 0xFF)); }

// The code editor, with two margins of line numbers (the old and the new) instead of one.
class DiffEditor : public EditorView {
public:
    explicit DiffEditor(QWidget* parent) : EditorView(parent) {
        // One margin with both numbers: Scintilla keeps one text per line for all its text
        // margins. The second margin draws nothing: its mask makes the backgrounds paint.
        send(SCI_SETMARGINTYPEN, 0, SC_MARGIN_RTEXT);
        send(SCI_SETMARGINSENSITIVEN, 1, 0);
        send(SCI_SETMARGINMASKN, 1, (1 << kCompareRemoved) | (1 << kCompareAdded) | (1 << kHeaderMarker));
        send(SCI_MARKERDEFINE, kHeaderMarker, SC_MARK_BACKGROUND);
        send(SCI_INDICSETSTYLE, kWordRemoved, INDIC_FULLBOX);
        send(SCI_INDICSETSTYLE, kWordAdded, INDIC_FULLBOX);
        for (int i : {kWordRemoved, kWordAdded}) {
            send(SCI_INDICSETALPHA, i, 110);
            send(SCI_INDICSETOUTLINEALPHA, i, 0);
            send(SCI_INDICSETUNDER, i, 1);
        }
        send(SCI_INDICSETSTYLE, kHeaderText, INDIC_TEXTFORE);
        send(SCI_SETCARETLINEVISIBLE, 0);
    }
    int digits = 2;
    bool single = false;  // GT-35: one column of the two: one number
    std::function<void(const QPoint&)> menu;

protected:
    void contextMenuEvent(QContextMenuEvent* event) override {
        if (menu) menu(event->pos());
    }
    void updateLineNumberMargin() override {
        const QByteArray number(std::max(digits, 2), '9');
        // The numbers and the line's sign, + or - (as GitHub and `git diff` show it).
        const QByteArray sample = single ? "_" + number + " +" : "_" + number + "  " + number + " +";
        send(SCI_SETMARGINWIDTHN, 0, send(SCI_TEXTWIDTH, STYLE_LINENUMBER, reinterpret_cast<sptr_t>(sample.constData())) + 8);
        send(SCI_SETMARGINWIDTHN, 1, 0);
        send(SCI_SETMARGINWIDTHN, 2, 0);  // no folding
    }
};

}  // namespace

DiffView::DiffView(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    auto* bar = new QWidget(this);
    bar->setObjectName(QStringLiteral("diffBar"));
    auto* barLayout = new QHBoxLayout(bar);
    barLayout->setContentsMargins(8, 4, 4, 4);
    title_ = new QLabel(bar);
    title_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    title_->setMinimumWidth(40);
    barLayout->addWidget(title_, 1);
    auto button = [&](const QString& text, const QString& tip) {
        auto* b = new QToolButton(bar);
        b->setText(text);
        b->setToolTip(tip);
        b->setAutoRaise(true);
        barLayout->addWidget(b);
        return b;
    };
    less_ = button(QStringLiteral("−"), tr("Fewer lines around each change"));
    more_ = button(QStringLiteral("+"), tr("More lines around each change"));
    whitespace_ = new QCheckBox(tr("Ignore &whitespace"), bar);
    barLayout->addWidget(whitespace_);
    split_ = button(tr("Two &Columns"), tr("The old version at the left, the new at the right"));
    split_->setObjectName(QStringLiteral("diffSideBySide"));
    split_->setCheckable(true);
    open_ = button(tr("&Open"), tr("Open the file in the editor"));
    layout->addWidget(bar);

    stack_ = new QStackedWidget(this);
    editor_ = new DiffEditor(stack_);
    editor_->setObjectName(QStringLiteral("diffEditor"));
    message_ = new QLabel(stack_);
    message_->setAlignment(Qt::AlignCenter);
    message_->setWordWrap(true);
    message_->setObjectName(QStringLiteral("diffMessage"));
    auto* scroll = new QScrollArea(stack_);
    imagesPage_ = scroll;
    images_ = new QWidget;
    auto* imagesLayout = new QHBoxLayout(images_);
    before_ = new QLabel(images_);
    after_ = new QLabel(images_);
    for (QLabel* l : {before_, after_}) {
        l->setAlignment(Qt::AlignCenter);
        imagesLayout->addWidget(l, 1);
    }
    scroll->setWidget(images_);
    scroll->setWidgetResizable(true);
    // GT-35: the two columns.
    auto* sides = new QSplitter(Qt::Horizontal, stack_);
    sides_ = sides;
    auto* leftEditor = new DiffEditor(sides);
    auto* rightEditor = new DiffEditor(sides);
    leftEditor->single = rightEditor->single = true;
    leftEditor->setObjectName(QStringLiteral("diffLeft"));
    rightEditor->setObjectName(QStringLiteral("diffRight"));
    left_ = leftEditor;
    right_ = rightEditor;
    sides->addWidget(left_);
    sides->addWidget(right_);
    sides->setChildrenCollapsible(false);
    stack_->addWidget(editor_);
    stack_->addWidget(message_);
    stack_->addWidget(scroll);
    stack_->addWidget(sides_);
    // Scrolling together, down and across.
    auto follow = [this](EditorView* from, EditorView* to) {
        auto sync = [this, from, to] {
            if (syncing_) return;
            syncing_ = true;
            to->setScrollPosition(from->scrollPosition());  // SS-01: to the pixel
            to->send(SCI_SETXOFFSET, from->send(SCI_GETXOFFSET));
            syncing_ = false;
        };
        connect(from, &ScintillaEditBase::updateUi, this, sync);
        connect(from, &EditorView::smoothScrolled, this, sync);
    };
    follow(left_, right_);
    follow(right_, left_);
    connect(split_, &QToolButton::toggled, this, [this](bool on) {
        if (stack_->currentWidget() == editor_ && on) renderSides();
        else if (stack_->currentWidget() == sides_ && !on) stack_->setCurrentWidget(editor_);
        placeButtons();
    });
    for (EditorView* side : {left_, right_}) {
        connect(side, &ScintillaEditBase::doubleClick, this, [this](Scintilla::Position, Scintilla::Position line) {
            emit openRequested(path_, sideLines_.value(int(line)));
        });
    }
    layout->addWidget(stack_, 1);

    connect(less_, &QToolButton::clicked, this, [this] {
        if (context_ == 0) return;
        context_ = context_ > 10 ? context_ - 10 : context_ - 1;
        updateHeader();
        emit optionsChanged();
    });
    connect(more_, &QToolButton::clicked, this, [this] {
        context_ = context_ >= 10 ? context_ + 10 : context_ + 1;
        updateHeader();
        emit optionsChanged();
    });
    connect(whitespace_, &QCheckBox::toggled, this, &DiffView::optionsChanged);
    connect(open_, &QToolButton::clicked, this, [this] {
        const auto line = int(editor_->send(SCI_LINEFROMPOSITION, editor_->send(SCI_GETCURRENTPOS)));
        emit openRequested(path_, stack_->currentWidget() == editor_ ? fileLine(line) : 0);
    });
    static_cast<DiffEditor*>(editor_)->menu = [this](const QPoint& pos) { contextMenu(pos); };
    // The hunks' buttons follow the text as it scrolls, is selected (Stage Lines) or resized.
    connect(editor_, &ScintillaEditBase::updateUi, this, [this] { placeButtons(); });
    connect(editor_, &ScintillaEditBase::resized, this, [this] { placeButtons(); });
    connect(editor_, &ScintillaEditBase::doubleClick, this, [this](Scintilla::Position, Scintilla::Position line) {
        emit openRequested(path_, fileLine(int(line)));
    });
    clear();
}

bool DiffView::ignoreWhitespace() const { return whitespace_->isChecked(); }

void DiffView::setOptions(int context, bool ignoreWhitespace) {
    context_ = std::max(0, context);
    const QSignalBlocker block(whitespace_);
    whitespace_->setChecked(ignoreWhitespace);
    updateHeader();
}

void DiffView::setAppearance(const Theme& theme, const QString& fontFamily, double fontSize) {
    theme_ = theme;
    editor_->setAppearance(theme, fontFamily, fontSize);
    left_->setAppearance(theme, fontFamily, fontSize);
    right_->setAppearance(theme, fontFamily, fontSize);
    const Theme::Editor& e = theme.editor;
    for (EditorView* view : {editor_, left_, right_}) {
        view->send(SCI_MARKERSETBACK, kHeaderMarker, bgr(e.currentLine == e.background ? e.lineNumberBackground : e.currentLine));
        view->send(SCI_INDICSETFORE, kWordRemoved, bgr(e.diffDeleted));
        view->send(SCI_INDICSETFORE, kWordAdded, bgr(e.diffAdded));
        view->send(SCI_INDICSETFORE, kHeaderText, bgr(e.lineNumber));
    }
    // The hunks' buttons: on the editor's colours (a light theme on a dark system, too).
    const QString hex = QStringLiteral("#%1");
    auto colour = [&hex](Rgb rgb) { return hex.arg(rgb & 0xFFFFFF, 6, 16, QLatin1Char('0')); };
    buttonStyle_ = QStringLiteral("QToolButton { background: %1; color: %2; border: 1px solid %3; border-radius: 3px; padding: 1px 8px; }"
                                  "QToolButton:hover { border-color: %2; }"
                                  "QToolButton:pressed { background: %3; }")
                       .arg(colour(e.background), colour(e.foreground), colour(e.lineNumber));
    for (QWidget* bar : std::as_const(buttonBars_)) bar->setStyleSheet(buttonStyle_);
    QPalette p = message_->palette();
    p.setColor(QPalette::Window, QColor::fromRgb(e.background));
    p.setColor(QPalette::WindowText, QColor::fromRgb(e.lineNumber));
    message_->setPalette(p);
    message_->setAutoFillBackground(true);
}

void DiffView::updateHeader() {
    const bool text = stack_->currentWidget() == editor_ || stack_->currentWidget() == sides_ || stack_->currentWidget() == message_;
    less_->setEnabled(text && context_ > 0);
    more_->setEnabled(text);
    open_->setEnabled(!path_.isEmpty());
    less_->setToolTip(tr("Fewer lines around each change (now %1)").arg(context_));
    more_->setToolTip(tr("More lines around each change (now %1)").arg(context_));
}

void DiffView::clear() { showMessage({}, tr("Choose a file to see its changes.")); }

void DiffView::showMessage(const QString& path, const QString& message) {
    path_ = path;
    title_->setText(path);
    message_->setText(message);
    stack_->setCurrentWidget(message_);
    kinds_.clear();
    fileLines_.clear();
    oldLines_.clear();
    newLines_.clear();
    where_.clear();
    updateHeader();
    placeButtons();
}

void DiffView::showImages(const QString& path, const QImage& before, const QImage& after) {
    path_ = path;
    title_->setText(path);
    auto show = [](QLabel* label, const QImage& image, const QString& none) {
        if (image.isNull()) {
            label->setPixmap({});
            label->setText(none);
        } else {
            label->setPixmap(QPixmap::fromImage(image));
            label->setToolTip(tr("%1 × %2").arg(image.width()).arg(image.height()));
        }
    };
    show(before_, before, tr("(new)"));
    show(after_, after, tr("(deleted)"));
    stack_->setCurrentWidget(imagesPage_);
    kinds_.clear();
    fileLines_.clear();
    oldLines_.clear();
    newLines_.clear();
    where_.clear();
    updateHeader();
    placeButtons();
}

void DiffView::showDiff(const QString& path, const QList<gitparse::FileDiff>& diff, bool truncated) {
    showChanges(path, {}, diff, truncated, {});
}

void DiffView::showChanges(const QString& path, const QList<gitparse::FileDiff>& staged, const QList<gitparse::FileDiff>& unstaged,
                           bool truncated, Actions actions) {
    // The same file read again (the window came to the front, a hunk was staged): where it was
    // scrolled to stays, and so does the selection if nothing changed.
    const bool same = path == path_ && (stack_->currentWidget() == editor_ || stack_->currentWidget() == sides_);
    const QByteArray oldKinds = kinds_;
    const auto firstLine = editor_->send(SCI_GETFIRSTVISIBLELINE);
    path_ = path;
    actions_ = actions;
    sections_[0] = staged;
    sections_[1] = unstaged;
    QString title = path;
    for (const QList<gitparse::FileDiff>* list : {&staged, &unstaged})
        for (const gitparse::FileDiff& f : *list)
            if ((f.renamed || f.copied) && !f.oldPath.isEmpty() && f.oldPath != f.newPath)
                title = tr("%1 (from %2)").arg(path, f.oldPath);
    title_->setText(title);

    // An empty diff: only the mode, or a rename with nothing else changed.
    bool hasHunks[2] = {false, false};
    for (int s = 0; s < 2; ++s)
        for (const gitparse::FileDiff& f : sections_[s]) hasHunks[s] = hasHunks[s] || !f.hunks.isEmpty();
    if (!hasHunks[0] && !hasHunks[1]) {
        QString note = tr("No changes in the text.");
        for (const QList<gitparse::FileDiff>* list : {&staged, &unstaged}) {
            for (const gitparse::FileDiff& f : *list) {
                if (f.binary) note = tr("A binary file: its changes cannot be shown as text.");
                else if (f.renamed) note = tr("Renamed from %1, with no other changes.").arg(f.oldPath);
                else if (!f.oldMode.isEmpty() && !f.newMode.isEmpty()) note = tr("Its mode changed from %1 to %2.").arg(f.oldMode, f.newMode);
            }
        }
        showMessage(path, note);
        return;
    }

    QByteArray text;
    kinds_.clear();
    fileLines_.clear();
    oldLines_.clear();
    newLines_.clear();
    where_.clear();
    editor_->send(SCI_ANNOTATIONCLEARALL);
    QList<QByteArray> oldNumbers;
    QList<QByteArray> newNumbers;
    struct Word {
        int line;
        worddiff::Range range;
        bool added;
    };
    QList<Word> words;
    int maxLine = 0;
    auto add = [&](const QByteArray& line, char kind, int oldLine, int newLine, int fileLine, Where where) {
        QByteArray shown = line;
        if (shown.endsWith('\r')) shown.chop(1);
        if (!kinds_.isEmpty()) text.append('\n');
        text.append(shown);
        kinds_.append(kind);
        fileLines_.append(fileLine);
        oldLines_.append(oldLine);
        newLines_.append(newLine);
        where_.append(where);
        oldNumbers.append(oldLine > 0 ? QByteArray::number(oldLine) : QByteArray());
        newNumbers.append(newLine > 0 ? QByteArray::number(newLine) : QByteArray());
        maxLine = std::max({maxLine, oldLine, newLine});
    };
    // Titles only when there are both parts: a file staged or not staged as a whole says so
    // with its check box.
    const bool titles = hasHunks[0] && hasHunks[1];
    for (int s = 0; s < 2; ++s) {
        if (!hasHunks[s]) continue;
        if (titles) add((s == 0 ? tr("Staged") : tr("Not staged")).toUtf8(), 'S', 0, 0, 0, {});
        for (int fi = 0; fi < sections_[s].size(); ++fi) {
            const gitparse::FileDiff& f = sections_[s][fi];
            for (int hi = 0; hi < f.hunks.size(); ++hi) {
                const gitparse::Hunk& h = f.hunks[hi];
                QByteArray header = QByteArray("@@ -%1,%2 +%3,%4 @@").replace("%1", QByteArray::number(h.oldStart))
                                        .replace("%2", QByteArray::number(h.oldCount)).replace("%3", QByteArray::number(h.newStart))
                                        .replace("%4", QByteArray::number(h.newCount));
                if (!h.section.isEmpty()) header += ' ' + h.section;
                add(header, 'h', 0, 0, std::max(1, h.newStart), {s, fi, hi, -1});
                int nextNew = h.newStart;
                for (qsizetype i = 0; i < h.lines.size(); ++i) {
                    const gitparse::DiffLine& l = h.lines[i];
                    if (l.kind == gitparse::DiffLine::Kind::Removed) {
                        // A run of removed lines and the added ones after it: their words
                        // paired line by line.
                        qsizetype r = i;
                        while (r < h.lines.size() && h.lines[r].kind == gitparse::DiffLine::Kind::Removed) ++r;
                        qsizetype a = r;
                        while (a < h.lines.size() && h.lines[a].kind == gitparse::DiffLine::Kind::Added) ++a;
                        const qsizetype removed = r - i;
                        const qsizetype added = a - r;
                        const int first = int(kinds_.size());
                        for (qsizetype k = i; k < a; ++k) {
                            const gitparse::DiffLine& d = h.lines[k];
                            const bool isAdded = d.kind == gitparse::DiffLine::Kind::Added;
                            add(d.text, isAdded ? '+' : '-', d.oldLine, d.newLine, isAdded ? d.newLine : std::max(1, nextNew),
                                {s, fi, hi, int(k)});
                            if (isAdded) nextNew = d.newLine + 1;
                        }
                        for (qsizetype k = 0; k < std::min(removed, added); ++k) {
                            QByteArray before = h.lines[i + k].text;
                            QByteArray after = h.lines[r + k].text;
                            if (before.endsWith('\r')) before.chop(1);
                            if (after.endsWith('\r')) after.chop(1);
                            const worddiff::Changes c = worddiff::compare(before, after);
                            for (const worddiff::Range& w : c.removed) words.append({first + int(k), w, false});
                            for (const worddiff::Range& w : c.added) words.append({first + int(removed + k), w, true});
                        }
                        i = a - 1;
                        continue;
                    }
                    const bool isAdded = l.kind == gitparse::DiffLine::Kind::Added;
                    add(l.text, isAdded ? '+' : ' ', l.oldLine, l.newLine, l.newLine, {s, fi, hi, int(i)});
                    nextNew = l.newLine + 1;
                }
            }
        }
    }
    if (truncated) add(tr("… the rest of the changes are too long to show.").toUtf8(), 'h', 0, 0, 0, {});

    auto* e = static_cast<DiffEditor*>(editor_);
    if (same && kinds_ == oldKinds && text == e->content()) {
        if (split_->isChecked() && stack_->currentWidget() != sides_) renderSides();
        updateHeader();
        placeButtons();
        return;
    }
    e->digits = int(QByteArray::number(maxLine).size());
    e->setLanguage(LanguageRegistry::forPath(path));
    e->send(SCI_SETREADONLY, 0);
    e->setContent(text);
    e->send(SCI_SETREADONLY, 1);
    e->send(SCI_EMPTYUNDOBUFFER);
    const int width = std::max(e->digits, 2);
    for (int line = 0; line < kinds_.size(); ++line) {
        const QByteArray numbers = oldNumbers[line].rightJustified(width, ' ') + "  " + newNumbers[line].rightJustified(width, ' ') + ' ' + sign(kinds_[line]);
        e->send(SCI_MARGINSETTEXT, line, reinterpret_cast<sptr_t>(numbers.constData()));
        e->send(SCI_MARGINSETSTYLE, line, STYLE_LINENUMBER);
        const char kind = kinds_[line];
        if (kind == '-') e->send(SCI_MARKERADD, line, EditorView::kCompareRemoved);
        else if (kind == '+') e->send(SCI_MARKERADD, line, EditorView::kCompareAdded);
        else if (kind == 'h' || kind == 'S') {
            e->send(SCI_MARKERADD, line, kHeaderMarker);
            const sptr_t start = e->send(SCI_POSITIONFROMLINE, line);
            e->send(SCI_SETINDICATORCURRENT, kHeaderText);
            e->send(SCI_INDICATORFILLRANGE, start, e->send(SCI_GETLINEENDPOSITION, line) - start);
        }
    }
    for (const Word& w : words) {
        const sptr_t start = e->send(SCI_POSITIONFROMLINE, w.line);
        e->send(SCI_SETINDICATORCURRENT, w.added ? kWordAdded : kWordRemoved);
        e->send(SCI_INDICATORFILLRANGE, start + w.range.start, w.range.length);
    }
    e->send(SCI_GOTOPOS, 0);
    if (same) e->send(SCI_SETFIRSTVISIBLELINE, firstLine);
    stack_->setCurrentWidget(editor_);
    truncated_ = truncated;
    if (split_->isChecked()) renderSides();
    updateHeader();
    placeButtons();
}

bool DiffView::sideBySide() const { return split_->isChecked(); }

void DiffView::setSideBySide(bool on) { split_->setChecked(on); }

void DiffView::renderSides() {
    struct Side {
        QByteArray text;
        QByteArray kinds;
        QList<QByteArray> numbers;
        struct Word {
            int line;
            worddiff::Range range;
        };
        QList<Word> words;
        void add(const QByteArray& line, char kind, int number) {
            QByteArray shown = line;
            if (shown.endsWith('\r')) shown.chop(1);
            if (!kinds.isEmpty()) text.append('\n');
            text.append(shown);
            kinds.append(kind);
            numbers.append(number > 0 ? QByteArray::number(number) : QByteArray());
        }
    };
    Side left;
    Side right;
    sideLines_.clear();
    int maxLine = 0;
    bool hasHunks[2] = {false, false};
    for (int s = 0; s < 2; ++s)
        for (const gitparse::FileDiff& f : sections_[s]) hasHunks[s] = hasHunks[s] || !f.hunks.isEmpty();
    const bool titles = hasHunks[0] && hasHunks[1];
    auto both = [&](const QByteArray& line, char kind, int oldLine, int newLine, int fileLine) {
        left.add(line, kind, oldLine);
        right.add(line, kind, newLine);
        sideLines_.append(fileLine);
        maxLine = std::max({maxLine, oldLine, newLine});
    };
    for (int s = 0; s < 2; ++s) {
        if (!hasHunks[s]) continue;
        if (titles) both((s == 0 ? tr("Staged") : tr("Not staged")).toUtf8(), 'S', 0, 0, 0);
        for (const gitparse::FileDiff& f : sections_[s]) {
            for (const gitparse::Hunk& h : f.hunks) {
                QByteArray header = "@@ -" + QByteArray::number(h.oldStart) + ',' + QByteArray::number(h.oldCount) + " +"
                                  + QByteArray::number(h.newStart) + ',' + QByteArray::number(h.newCount) + " @@";
                if (!h.section.isEmpty()) header += ' ' + h.section;
                both(header, 'h', 0, 0, std::max(1, h.newStart));
                int nextNew = h.newStart;
                for (qsizetype i = 0; i < h.lines.size(); ++i) {
                    const gitparse::DiffLine& l = h.lines[i];
                    if (l.kind == gitparse::DiffLine::Kind::Context) {
                        both(l.text, ' ', l.oldLine, l.newLine, l.newLine);
                        nextNew = l.newLine + 1;
                        continue;
                    }
                    // A run of removed lines and the added ones after it, side by side.
                    qsizetype r = i;
                    while (r < h.lines.size() && h.lines[r].kind == gitparse::DiffLine::Kind::Removed) ++r;
                    qsizetype a = r;
                    while (a < h.lines.size() && h.lines[a].kind == gitparse::DiffLine::Kind::Added) ++a;
                    const qsizetype removed = r - i;
                    const qsizetype added = a - r;
                    for (qsizetype k = 0; k < std::max(removed, added); ++k) {
                        const int row = int(left.kinds.size());
                        if (k < removed) left.add(h.lines[i + k].text, '-', h.lines[i + k].oldLine);
                        else left.add({}, '.', 0);
                        if (k < added) {
                            right.add(h.lines[r + k].text, '+', h.lines[r + k].newLine);
                            nextNew = h.lines[r + k].newLine + 1;
                        } else {
                            right.add({}, '.', 0);
                        }
                        sideLines_.append(k < added ? h.lines[r + k].newLine : std::max(1, nextNew));
                        if (k < removed) maxLine = std::max(maxLine, h.lines[i + k].oldLine);
                        if (k < added) maxLine = std::max(maxLine, h.lines[r + k].newLine);
                        if (k < removed && k < added) {
                            QByteArray before = h.lines[i + k].text;
                            QByteArray after = h.lines[r + k].text;
                            if (before.endsWith('\r')) before.chop(1);
                            if (after.endsWith('\r')) after.chop(1);
                            const worddiff::Changes c = worddiff::compare(before, after);
                            for (const worddiff::Range& w : c.removed) left.words.append({row, w});
                            for (const worddiff::Range& w : c.added) right.words.append({row, w});
                        }
                    }
                    i = a - 1;
                }
            }
        }
    }
    if (truncated_) both(tr("… the rest of the changes are too long to show.").toUtf8(), 'h', 0, 0, 0);
    leftKinds_ = left.kinds;
    rightKinds_ = right.kinds;
    const int digits = int(QByteArray::number(maxLine).size());
    const int width = std::max(digits, 2);
    auto fill = [&](EditorView* view, const Side& side, int wordIndicator) {
        auto* e = static_cast<DiffEditor*>(view);
        e->digits = digits;
        e->setLanguage(LanguageRegistry::forPath(path_));
        e->send(SCI_SETREADONLY, 0);
        e->setContent(side.text);
        e->send(SCI_SETREADONLY, 1);
        e->send(SCI_EMPTYUNDOBUFFER);
        for (int line = 0; line < side.kinds.size(); ++line) {
            const QByteArray number = side.numbers[line].rightJustified(width, ' ') + ' ' + sign(side.kinds[line]);
            e->send(SCI_MARGINSETTEXT, line, reinterpret_cast<sptr_t>(number.constData()));
            e->send(SCI_MARGINSETSTYLE, line, STYLE_LINENUMBER);
            const char kind = side.kinds[line];
            if (kind == '-') e->send(SCI_MARKERADD, line, EditorView::kCompareRemoved);
            else if (kind == '+') e->send(SCI_MARKERADD, line, EditorView::kCompareAdded);
            else if (kind == 'h' || kind == 'S' || kind == '.') e->send(SCI_MARKERADD, line, kHeaderMarker);
            if (kind == 'h' || kind == 'S') {
                const sptr_t start = e->send(SCI_POSITIONFROMLINE, line);
                e->send(SCI_SETINDICATORCURRENT, kHeaderText);
                e->send(SCI_INDICATORFILLRANGE, start, e->send(SCI_GETLINEENDPOSITION, line) - start);
            }
        }
        e->send(SCI_SETINDICATORCURRENT, wordIndicator);
        for (const Side::Word& w : side.words)
            e->send(SCI_INDICATORFILLRANGE, e->send(SCI_POSITIONFROMLINE, w.line) + w.range.start, w.range.length);
        e->send(SCI_GOTOPOS, 0);
    };
    fill(left_, left, kWordRemoved);
    fill(right_, right, kWordAdded);
    stack_->setCurrentWidget(sides_);
}

QList<gitparse::PatchPart> DiffView::partsAt(int viewLine, bool* lines) const {
    if (lines) *lines = false;
    if (viewLine < 0 || viewLine >= where_.size() || where_[viewLine].section < 0) return {};
    const Where at = where_[viewLine];
    // The selection's changed lines in the same hunk.
    const auto from = int(editor_->send(SCI_LINEFROMPOSITION, editor_->send(SCI_GETSELECTIONSTART)));
    const auto to = int(editor_->send(SCI_LINEFROMPOSITION, editor_->send(SCI_GETSELECTIONEND)));
    QList<int> chosen;
    if (editor_->send(SCI_GETSELECTIONEMPTY) == 0) {
        for (int l = from; l <= to && l < where_.size(); ++l) {
            const Where w = where_[l];
            if (w.section == at.section && w.file == at.file && w.hunk == at.hunk && w.line >= 0 && kinds_[l] != ' ') chosen << w.line;
        }
    }
    if (lines) *lines = !chosen.isEmpty();
    return {{at.hunk, chosen}};
}

void DiffView::act(Action action, int viewLine) {
    if (viewLine < 0 || viewLine >= where_.size()) return;
    const Where at = where_[viewLine];
    if (at.section < 0 || at.file < 0) return;
    const QList<gitparse::PatchPart> parts = partsAt(viewLine, nullptr);
    if (parts.isEmpty()) return;
    emit actionRequested(action, sections_[at.section][at.file], parts);
}

QList<QToolButton*> DiffView::hunkButtons() const {
    QList<QToolButton*> buttons;
    for (QWidget* bar : buttonBars_)
        if (bar->isVisible())
            for (QToolButton* b : bar->findChildren<QToolButton*>())
                if (!b->isHidden()) buttons << b;
    return buttons;
}

void DiffView::placeButtons() {
    // GT-11: on each hunk header on screen, at the right, as in Tower.
    const bool shown = stack_->currentWidget() == editor_ && (actions_.stage || actions_.discard);
    const auto first = int(editor_->send(SCI_GETFIRSTVISIBLELINE));
    const auto count = int(editor_->send(SCI_LINESONSCREEN)) + 1;
    int used = 0;
    for (int line = first; shown && line < std::min<int>(first + count, where_.size()); ++line) {
        if (kinds_[line] != 'h' || where_[line].section < 0) continue;
        const Where at = where_[line];
        bool lines = false;
        partsAt(line, &lines);
        if (used == buttonBars_.size()) {
            auto* bar = new QWidget(editor_->viewport());
            bar->setObjectName(QStringLiteral("diffHunkButtons"));
            bar->setStyleSheet(buttonStyle_);
            auto* layout = new QHBoxLayout(bar);
            layout->setContentsMargins(0, 0, 0, 0);
            layout->setSpacing(4);
            for (int i = 0; i < 2; ++i) {
                auto* b = new QToolButton(bar);
                b->setAutoRaise(false);
                b->setCursor(Qt::ArrowCursor);
                b->setFocusPolicy(Qt::NoFocus);
                layout->addWidget(b);
            }
            buttonBars_.append(bar);
        }
        QWidget* bar = buttonBars_[used++];
        const QList<QToolButton*> buttons = bar->findChildren<QToolButton*>();
        auto set = [this, line](QToolButton* b, Action action, const QString& text, const QString& tip) {
            b->setText(text);
            b->setToolTip(tip);
            b->setProperty("action", int(action));
            b->disconnect();
            connect(b, &QToolButton::clicked, this, [this, action, line] { act(action, line); });
            b->show();
        };
        if (at.section == 0) {
            set(buttons[0], Action::Unstage, lines ? tr("Unstage Lines") : tr("Unstage Hunk"),
                tr("Take these changes out of the next commit"));
            buttons[1]->hide();
        } else {
            if (actions_.stage) set(buttons[0], Action::Stage, lines ? tr("Stage Lines") : tr("Stage Hunk"),
                                    tr("Put these changes in the next commit"));
            else buttons[0]->hide();
            if (actions_.discard) set(buttons[1], Action::Discard, lines ? tr("Discard Lines…") : tr("Discard Hunk…"),
                                      tr("Throw these changes away from the working copy"));
            else buttons[1]->hide();
        }
        bar->adjustSize();
        const sptr_t pos = editor_->send(SCI_POSITIONFROMLINE, line);
        const auto y = int(editor_->send(SCI_POINTYFROMPOSITION, 0, pos));
        const auto height = int(editor_->send(SCI_TEXTHEIGHT, line));
        const int x = editor_->viewport()->width() - bar->width() - 6;
        bar->move(x, y + (height - bar->height()) / 2);
        bar->show();
        bar->raise();
    }
    for (int i = used; i < buttonBars_.size(); ++i) buttonBars_[i]->hide();
}

void DiffView::contextMenu(const QPoint& pos) {
    const sptr_t at = editor_->send(SCI_POSITIONFROMPOINT, pos.x(), pos.y());
    const auto line = int(editor_->send(SCI_LINEFROMPOSITION, at));
    QMenu menu(this);
    if (line >= 0 && line < where_.size() && where_[line].section >= 0) {
        bool lines = false;
        partsAt(line, &lines);
        if (where_[line].section == 0) {
            menu.addAction(lines ? tr("&Unstage Lines") : tr("&Unstage Hunk"), this, [this, line] { act(Action::Unstage, line); });
        } else {
            if (actions_.stage)
                menu.addAction(lines ? tr("&Stage Lines") : tr("&Stage Hunk"), this, [this, line] { act(Action::Stage, line); });
            if (actions_.discard)
                menu.addAction(lines ? tr("&Discard Lines…") : tr("&Discard Hunk…"), this, [this, line] { act(Action::Discard, line); });
        }
        if (!menu.isEmpty()) menu.addSeparator();
    }
    if (menuHook && line >= 0 && line < kinds_.size()) {
        const qsizetype before = menu.actions().size();
        menuHook(&menu, line);
        if (menu.actions().size() > before) menu.addSeparator();
    }
    QAction* copy = menu.addAction(tr("&Copy"), this, [this] { editor_->send(SCI_COPY); });
    copy->setEnabled(editor_->send(SCI_GETSELECTIONEMPTY) == 0);
    menu.addAction(tr("Open in the &Editor"), this, [this, line] { emit openRequested(path_, fileLine(line)); });
    menu.exec(editor_->mapToGlobal(pos));
}

int DiffView::fileLine(int viewLine) const {
    if (viewLine < 0 || viewLine >= fileLines_.size()) return 0;
    return fileLines_[viewLine];
}

QByteArray DiffView::text() const { return stack_->currentWidget() == editor_ ? editor_->content() : QByteArray(); }

DiffView::LineInfo DiffView::lineInfo(int viewLine) const {
    if (viewLine < 0 || viewLine >= kinds_.size()) return {};
    return {kinds_[viewLine], oldLines_.value(viewLine), newLines_.value(viewLine)};
}

std::pair<int, int> DiffView::selectedLines() const {
    const auto start = int(editor_->send(SCI_LINEFROMPOSITION, editor_->send(SCI_GETSELECTIONSTART)));
    const sptr_t endPos = editor_->send(SCI_GETSELECTIONEND);
    auto end = int(editor_->send(SCI_LINEFROMPOSITION, endPos));
    // A selection that ends at the start of a line does not take that line.
    if (end > start && editor_->send(SCI_POSITIONFROMLINE, end) == endPos) --end;
    return {start, end};
}

int DiffView::viewLineOf(bool newVersion, int line) const {
    const QList<int>& lines = newVersion ? newLines_ : oldLines_;
    for (qsizetype i = 0; i < lines.size(); ++i)
        if (lines[i] == line && (newVersion ? kinds_[i] != '-' : kinds_[i] != '+')) return int(i);
    return -1;
}

void DiffView::setNotes(const QList<std::pair<int, QString>>& notes) {
    editor_->send(SCI_ANNOTATIONCLEARALL);
    QMap<int, QStringList> byLine;
    for (const auto& [line, text] : notes)
        if (line >= 0 && line < kinds_.size()) byLine[line] << text;
    for (auto it = byLine.cbegin(); it != byLine.cend(); ++it) {
        const QByteArray text = it.value().join(QStringLiteral("\n\n")).toUtf8();
        editor_->send(SCI_ANNOTATIONSETTEXT, it.key(), reinterpret_cast<sptr_t>(text.constData()));
        editor_->send(SCI_ANNOTATIONSETSTYLE, it.key(), EditorView::kPeekStyle);
    }
    editor_->send(SCI_ANNOTATIONSETVISIBLE, byLine.isEmpty() ? ANNOTATION_HIDDEN : ANNOTATION_BOXED);
}

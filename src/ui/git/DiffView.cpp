// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "ui/git/DiffView.h"

#include <QCheckBox>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QPixmap>
#include <QScrollArea>
#include <QStackedWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include <Scintilla.h>

#include "core/LanguageRegistry.h"
#include "core/WordDiff.h"
#include "editor/EditorView.h"

using namespace plumacode;

namespace {

constexpr int kHeaderMarker = 17;
constexpr int kWordRemoved = INDICATOR_CONTAINER + 6;
constexpr int kWordAdded = INDICATOR_CONTAINER + 7;
constexpr int kHeaderText = INDICATOR_CONTAINER + 8;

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

protected:
    void updateLineNumberMargin() override {
        const QByteArray number(std::max(digits, 2), '9');
        const QByteArray sample = "_" + number + "  " + number;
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
    stack_->addWidget(editor_);
    stack_->addWidget(message_);
    stack_->addWidget(scroll);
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
    const Theme::Editor& e = theme.editor;
    editor_->send(SCI_MARKERSETBACK, kHeaderMarker, bgr(e.currentLine == e.background ? e.lineNumberBackground : e.currentLine));
    editor_->send(SCI_INDICSETFORE, kWordRemoved, bgr(e.diffDeleted));
    editor_->send(SCI_INDICSETFORE, kWordAdded, bgr(e.diffAdded));
    editor_->send(SCI_INDICSETFORE, kHeaderText, bgr(e.lineNumber));
    QPalette p = message_->palette();
    p.setColor(QPalette::Window, QColor::fromRgb(e.background));
    p.setColor(QPalette::WindowText, QColor::fromRgb(e.lineNumber));
    message_->setPalette(p);
    message_->setAutoFillBackground(true);
}

void DiffView::updateHeader() {
    const bool text = stack_->currentWidget() == editor_ || stack_->currentWidget() == message_;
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
    updateHeader();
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
    updateHeader();
}

void DiffView::showDiff(const QString& path, const QList<gitparse::FileDiff>& diff, bool truncated) {
    path_ = path;
    QString title = path;
    for (const gitparse::FileDiff& f : diff)
        if ((f.renamed || f.copied) && !f.oldPath.isEmpty() && f.oldPath != f.newPath)
            title = tr("%1 (from %2)").arg(path, f.oldPath);
    title_->setText(title);

    // An empty diff: only the mode, or a rename with nothing else changed.
    bool hasHunks = false;
    for (const gitparse::FileDiff& f : diff) hasHunks = hasHunks || !f.hunks.isEmpty();
    if (!hasHunks) {
        QString note = tr("No changes in the text.");
        for (const gitparse::FileDiff& f : diff) {
            if (f.binary) note = tr("A binary file: its changes cannot be shown as text.");
            else if (f.renamed) note = tr("Renamed from %1, with no other changes.").arg(f.oldPath);
            else if (!f.oldMode.isEmpty() && !f.newMode.isEmpty()) note = tr("Its mode changed from %1 to %2.").arg(f.oldMode, f.newMode);
        }
        showMessage(path, note);
        return;
    }

    QByteArray text;
    kinds_.clear();
    fileLines_.clear();
    QList<QByteArray> oldNumbers;
    QList<QByteArray> newNumbers;
    struct Word {
        int line;
        worddiff::Range range;
        bool added;
    };
    QList<Word> words;
    int maxLine = 0;
    auto add = [&](const QByteArray& line, char kind, int oldLine, int newLine, int fileLine) {
        QByteArray shown = line;
        if (shown.endsWith('\r')) shown.chop(1);
        if (!kinds_.isEmpty()) text.append('\n');
        text.append(shown);
        kinds_.append(kind);
        fileLines_.append(fileLine);
        oldNumbers.append(oldLine > 0 ? QByteArray::number(oldLine) : QByteArray());
        newNumbers.append(newLine > 0 ? QByteArray::number(newLine) : QByteArray());
        maxLine = std::max({maxLine, oldLine, newLine});
    };
    for (const gitparse::FileDiff& f : diff) {
        for (const gitparse::Hunk& h : f.hunks) {
            QByteArray header = QByteArray("@@ -%1,%2 +%3,%4 @@").replace("%1", QByteArray::number(h.oldStart))
                                    .replace("%2", QByteArray::number(h.oldCount)).replace("%3", QByteArray::number(h.newStart))
                                    .replace("%4", QByteArray::number(h.newCount));
            if (!h.section.isEmpty()) header += ' ' + h.section;
            add(header, 'h', 0, 0, std::max(1, h.newStart));
            int nextNew = h.newStart;
            for (qsizetype i = 0; i < h.lines.size(); ++i) {
                const gitparse::DiffLine& l = h.lines[i];
                if (l.kind == gitparse::DiffLine::Kind::Removed) {
                    // A run of removed lines and the added ones after it: their words paired
                    // line by line.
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
                        add(d.text, isAdded ? '+' : '-', d.oldLine, d.newLine, isAdded ? d.newLine : std::max(1, nextNew));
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
                add(l.text, isAdded ? '+' : ' ', l.oldLine, l.newLine, l.newLine);
                nextNew = l.newLine + 1;
            }
        }
    }
    if (truncated) add(tr("… the rest of the changes are too long to show.").toUtf8(), 'h', 0, 0, 0);

    auto* e = static_cast<DiffEditor*>(editor_);
    e->digits = int(QByteArray::number(maxLine).size());
    e->setLanguage(LanguageRegistry::forPath(path));
    e->send(SCI_SETREADONLY, 0);
    e->setContent(text);
    e->send(SCI_SETREADONLY, 1);
    e->send(SCI_EMPTYUNDOBUFFER);
    const int width = std::max(e->digits, 2);
    for (int line = 0; line < kinds_.size(); ++line) {
        const QByteArray numbers = oldNumbers[line].rightJustified(width, ' ') + "  " + newNumbers[line].rightJustified(width, ' ');
        e->send(SCI_MARGINSETTEXT, line, reinterpret_cast<sptr_t>(numbers.constData()));
        e->send(SCI_MARGINSETSTYLE, line, STYLE_LINENUMBER);
        const char kind = kinds_[line];
        if (kind == '-') e->send(SCI_MARKERADD, line, EditorView::kCompareRemoved);
        else if (kind == '+') e->send(SCI_MARKERADD, line, EditorView::kCompareAdded);
        else if (kind == 'h') {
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
    stack_->setCurrentWidget(editor_);
    updateHeader();
}

int DiffView::fileLine(int viewLine) const {
    if (viewLine < 0 || viewLine >= fileLines_.size()) return 0;
    return fileLines_[viewLine];
}

QByteArray DiffView::text() const { return stack_->currentWidget() == editor_ ? editor_->content() : QByteArray(); }

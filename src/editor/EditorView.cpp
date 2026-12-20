// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "editor/EditorView.h"

#include <ILexer.h>
#include <ILoader.h>
#include <Lexilla.h>
#include <SciLexer.h>
#include <Scintilla.h>

#include <QApplication>
#include <QDataStream>
#include <QFontDatabase>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QTimer>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <set>
#include <vector>

#include "core/ColourCodes.h"
#include "core/Indentation.h"
#include "editor/EditorAccessible.h"
#include "editor/PixelFonts.h"
#include "editor/IndentFolder.h"
#include "editor/JsonLexer.h"

#include "core/SyntaxHighlighter.h"
#include "core/Theme.h"
#include <QPalette>
#include <QStyleOptionSlider>
#include <QScrollBar>
#include <QImage>
#include <QPainter>

namespace {

// DG-06: the change marks of the whole document, small, on the vertical scroll bar.
class ScrollMarks : public QWidget {
public:
    ScrollMarks(EditorView* editor, QScrollBar* bar) : QWidget(bar), editor_(editor), bar_(bar) {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        bar->installEventFilter(this);
        setGeometry(bar->rect());
    }
    void setColours(QColor added, QColor modified, QColor deleted) {
        added_ = added;
        modified_ = modified;
        deleted_ = deleted;
        update();
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (watched == bar_ && event->type() == QEvent::Resize) setGeometry(bar_->rect());
        return false;
    }
    void paintEvent(QPaintEvent*) override {
        if (!editor_->changeMarginVisible()) return;
        QStyleOptionSlider option;
        option.initFrom(bar_);
        option.orientation = Qt::Vertical;
        option.minimum = bar_->minimum();
        option.maximum = bar_->maximum();
        option.sliderPosition = bar_->sliderPosition();
        option.pageStep = bar_->pageStep();
        QRect track = bar_->style()->subControlRect(QStyle::CC_ScrollBar, &option, QStyle::SC_ScrollBarGroove, bar_);
        if (track.height() <= 0) track = rect();
        const double visual = std::max<double>(1, double(editor_->send(SCI_VISIBLEFROMDOCLINE, editor_->send(SCI_GETLINECOUNT))));
        const int width = std::max(3, track.width() / 3);
        QPainter painter(this);
        for (sptr_t line = editor_->send(SCI_MARKERNEXT, 0, EditorView::kChangeMask); line >= 0;
             line = editor_->send(SCI_MARKERNEXT, line + 1, EditorView::kChangeMask)) {
            const sptr_t bits = editor_->send(SCI_MARKERGET, line);
            const QColor colour = (bits & (1 << EditorView::kChangeDeleted))    ? deleted_
                                  : (bits & (1 << EditorView::kChangeModified)) ? modified_
                                                                                : added_;
            const int y = track.top() + int(double(editor_->send(SCI_VISIBLEFROMDOCLINE, line)) / visual * track.height());
            painter.fillRect(track.right() - width + 1, y, width, std::max(2, int(track.height() / visual)), colour);
        }
    }

private:
    EditorView* editor_;
    QScrollBar* bar_;
    QColor added_, modified_, deleted_;
};

constexpr int kFindIndicator = INDICATOR_CONTAINER;
constexpr int kBraceIndicator = INDICATOR_CONTAINER + 1;
constexpr int kColourIndicator = INDICATOR_CONTAINER + 2;      // E-09: a code's colour behind it
constexpr int kColourTextIndicator = INDICATOR_CONTAINER + 3;  // and black or white text on it
constexpr int kBracketIndicator = INDICATOR_CONTAINER + 4;     // E-31: a bracket's pair colour
constexpr int kFoldMargin = 2;
constexpr sptr_t kLongLine = sptr_t(64) << 10;  // minified code
constexpr int kAutomaticFold = SC_AUTOMATICFOLD_SHOW | SC_AUTOMATICFOLD_CLICK | SC_AUTOMATICFOLD_CHANGE;

// Scintilla colours are 0xBBGGRR.
constexpr sptr_t bgr(plumacode::Rgb rgb) {
    return ((rgb & 0xFF) << 16) | (rgb & 0xFF00) | ((rgb >> 16) & 0xFF);
}

bool systemIsDark(const QWidget* w) {
    const QPalette p = w->palette();
    return p.color(QPalette::Window).lightness() < p.color(QPalette::WindowText).lightness();
}

}  // namespace

EditorView::EditorView(QWidget* parent) : ScintillaEditBase(parent) {
    theme_ = plumacode::Theme::builtin(systemIsDark(this));
    // NF-07: screen readers see the text, the caret and the changes.
    EditorAccessible::install();
    EditorAccessible::watch(this);
    applyDefaults();
    applyStyles();
    connect(this, &ScintillaEditBase::linesAdded, this, [this](Scintilla::Position) {
        updateLineNumberMargin();
    });
    // E-03: Enter keeps the indentation (one level more after an opening bracket), and a
    // closing bracket typed on an empty line goes back to its opening line's indentation.
    connect(this, &ScintillaEditBase::charAdded, this, [this](int ch) {
        if (ch == '\n') autoIndentNewLines();
        else if (ch == '}' || ch == ']' || ch == ')') outdentClosingBracket();
    });
    // DG-06: the marks on the scroll bar follow the document's marks.
    scrollMarks_ = new ScrollMarks(this, verticalScrollBar());
    static_cast<ScrollMarks*>(scrollMarks_.data())->setColours(QColor::fromRgb(theme_.editor.diffAdded), QColor::fromRgb(theme_.editor.diffModified),
                                                       QColor::fromRgb(theme_.editor.diffDeleted));
    connect(this, &ScintillaEditBase::modified, this, [this](Scintilla::ModificationFlags type, auto...) {
        if (scrollMarks_ && (int(type) & (SC_MOD_CHANGEMARKER | SC_MOD_INSERTTEXT | SC_MOD_DELETETEXT))) scrollMarks_->update();
    });
    // E-06: the bracket next to the caret and its pair.
    connect(this, &ScintillaEditBase::updateUi, this, [this](Scintilla::Update updated) {
        if (int(updated) & (SC_UPDATE_SELECTION | SC_UPDATE_CONTENT)) highlightBraces();
        // SS-01: scrolled by something else (keys, the scroll bar, a search): whole lines again.
        if (smooth_ && (int(updated) & SC_UPDATE_V_SCROLL) && send(SCI_GETFIRSTVISIBLELINE) != smoothFirst_) endSmoothScroll(false);
        // The caret on the line hidden at the bottom: shown.
        // Only when it moves: the window getting the focus back says the selection changed too,
        // and that is no reason to leave where the wheel has gone.
        if (smooth_ && (int(updated) & SC_UPDATE_SELECTION) && send(SCI_GETCURRENTPOS) != smoothCaret_) {
            smoothCaret_ = send(SCI_GETCURRENTPOS);
            const sptr_t caretLine = send(SCI_VISIBLEFROMDOCLINE, send(SCI_LINEFROMPOSITION, send(SCI_GETCURRENTPOS)));
            const double shown = height() - (horizontalScrollBar()->isVisible() ? horizontalScrollBar()->height() : 0);
            if (caretLine < smoothFirst_ || (caretLine - smoothFirst_ + 1) * lineHeight() > shown + offset_) {
                endSmoothScroll(true);
                send(SCI_SCROLLCARET);
            }
        }
        if (int(updated) & (SC_UPDATE_CONTENT | SC_UPDATE_V_SCROLL)) showColourCodes();
        if (int(updated) & (SC_UPDATE_CONTENT | SC_UPDATE_V_SCROLL | SC_UPDATE_H_SCROLL)) colourBracketPairs();
    });
    // E-31: what the brackets before a change were stays; after it, read again.
    connect(this, &ScintillaEditBase::modified, this, [this](Scintilla::ModificationFlags type, Scintilla::Position position, auto...) {
        if (!(int(type) & (SC_MOD_INSERTTEXT | SC_MOD_DELETETEXT))) return;
        // JS-01: the JSON lexer colours that line and what follows again.
        if (lazyLexer_) {
            // In a long line (minified), what comes well before the change keeps its colours.
            const sptr_t lineStart = send(SCI_POSITIONFROMLINE, send(SCI_LINEFROMPOSITION, position));
            const jsonlexer::Change change{lineStart, position - lineStart > kLongLine ? position - 4096 : lineStart};
            send(SCI_PRIVATELEXERCALL, jsonlexer::kChanged, reinterpret_cast<sptr_t>(&change));
        }
        if (bracketStates_.size() > size_t(position / kBracketStep + 1)) bracketStates_.resize(size_t(position / kBracketStep + 1));
    });
}

void EditorView::paintEvent(QPaintEvent* event) {
    if (lazyLexer_) colourShown();
    ScintillaEditBase::paintEvent(event);
    if (lazyLexer_) foldInBackground();
}

void EditorView::mousePressEvent(QMouseEvent* event) {
    // A click on a fold arrow folds the whole block: its lines' levels first.
    if (lazyLexer_) {
        sptr_t margins = 0;
        for (sptr_t n = 0, count = send(SCI_GETMARGINS); n < count; ++n) margins += send(SCI_GETMARGINWIDTHN, n);
        if (event->position().x() < margins) foldPending();
    }
    ScintillaEditBase::mousePressEvent(event);
}

void EditorView::colourShown() {
    const auto [from, to] = shownText(1, 4096);
    const jsonlexer::Range shown{from, to};
    jsonlexer::Range previous{-1, -1};
    for (;;) {
        jsonlexer::Range gap = shown;
        send(SCI_PRIVATELEXERCALL, jsonlexer::kNextGap, reinterpret_cast<sptr_t>(&gap));
        if (gap.from >= gap.to || (gap.from == previous.from && gap.to == previous.to)) break;
        previous = gap;
        send(SCI_PRIVATELEXERCALL, jsonlexer::kExact, 1);
        send(SCI_COLOURISE, gap.from, gap.to);
        send(SCI_PRIVATELEXERCALL, jsonlexer::kExact, 0);
    }
}

std::pair<sptr_t, sptr_t> EditorView::shownText(sptr_t moreLines, sptr_t margin) const {
    const sptr_t firstShown = send(SCI_GETFIRSTVISIBLELINE);
    const sptr_t firstLine = std::max<sptr_t>(0, send(SCI_DOCLINEFROMVISIBLE, firstShown) - moreLines);
    const sptr_t lastLine = std::min<sptr_t>(send(SCI_DOCLINEFROMVISIBLE, firstShown + send(SCI_LINESONSCREEN)) + moreLines,
                                             send(SCI_GETLINECOUNT) - 1);
    sptr_t from = send(SCI_POSITIONFROMLINE, firstLine);
    sptr_t to = send(SCI_GETLINEENDPOSITION, lastLine);
    // A long line (minified code) only as far as the screen shows it, give or take: wrapped,
    // from the characters at the corners; otherwise from the columns scrolled to (asking for
    // the corners would lay the whole line out).
    if (to - from > kLongLine) {
        if (wordWrap()) {
            from = std::max<sptr_t>(from, send(SCI_POSITIONFROMPOINT, 0, 0) - margin);
            to = std::min<sptr_t>(to, send(SCI_POSITIONFROMPOINT, width(), height()) + margin);
        } else {
            const sptr_t column = std::max<sptr_t>(1, send(SCI_TEXTWIDTH, STYLE_DEFAULT, reinterpret_cast<sptr_t>("M")));
            const sptr_t first = send(SCI_GETXOFFSET) / column, shown = width() / column;
            from = std::min(send(SCI_GETLINEENDPOSITION, firstLine), from + std::max<sptr_t>(0, first - margin));
            to = std::min(to, send(SCI_POSITIONFROMLINE, lastLine) + first + shown + margin);
        }
    }
    return {from, std::max(from, to)};
}

void EditorView::foldInBackground() {
    if (!foldTimer_) {
        foldTimer_ = new QTimer(this);
        foldTimer_->setSingleShot(true);
        foldTimer_->setInterval(0);
        connect(foldTimer_, &QTimer::timeout, this, [this] {
            if (!lazyLexer_) return;
            const bool more = foldStep(jsonlexer::kIdle);
            if (bracketsPending_) colourBracketPairs();
            if (more || bracketsPending_) foldTimer_->start();
        });
    }
    if (!foldTimer_->isActive()) foldTimer_->start();
}

void EditorView::foldPending() {
    if (lazyLexer_) foldStep(jsonlexer::kFoldAll);
}

bool EditorView::foldStep(int operation) {
    // Scintilla unfolds a block whose first line stops being a fold point, so that no line stays
    // hidden; with none hidden that is not needed, and for each new fold point it reads the
    // lines after it (styling them first): most of the time, for lines folded the first time.
    const bool noneHidden = send(SCI_GETALLLINESVISIBLE) != 0;
    if (noneHidden) send(SCI_SETAUTOMATICFOLD, SC_AUTOMATICFOLD_SHOW | SC_AUTOMATICFOLD_CLICK);
    // QA-04: each level set is a modification (fold and marker) sent to the window as signals;
    // nothing here listens for them, and in a huge file they were a third of the folding's time.
    const sptr_t mask = send(SCI_GETMODEVENTMASK);
    send(SCI_SETMODEVENTMASK, mask & ~(SC_MOD_CHANGEFOLD | SC_MOD_CHANGEMARKER));
    const bool more = send(SCI_PRIVATELEXERCALL, operation) != 0;
    send(SCI_SETMODEVENTMASK, mask);
    if (noneHidden) send(SCI_SETAUTOMATICFOLD, kAutomaticFold);
    return more;
}

void EditorView::keyPressEvent(QKeyEvent* event) {
    // SS-01: typing and moving the caret work on whole lines (a shortcut does not count).
    const bool modifierOnly = event->key() == Qt::Key_Shift || event->key() == Qt::Key_Control || event->key() == Qt::Key_Meta ||
                              event->key() == Qt::Key_Alt || event->key() == Qt::Key_AltGr;
    if (smooth_ && !modifierOnly && !(event->modifiers() & (Qt::ControlModifier | Qt::MetaModifier))) endSmoothScroll(true);
    if (typeBracket(event)) {
        event->accept();
        return;
    }
    const QString text = event->text();
    const bool enter = (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) &&
                       !(event->modifiers() & (Qt::ControlModifier | Qt::MetaModifier | Qt::AltModifier));
    // MA-02: "=?" gives way to the result; "=" and Enter write it before the new line.
    if (text == QLatin1String("?") && writeMathResult()) {
        event->accept();
        return;
    }
    // Enter and closing brackets change the indentation as they are typed (charAdded); one
    // undo step takes back both.
    const bool indents = event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter ||
                         text == QLatin1String("}") || text == QLatin1String("]") || text == QLatin1String(")");
    if (!indents) {
        ScintillaEditBase::keyPressEvent(event);
        return;
    }
    send(SCI_BEGINUNDOACTION);
    if (enter) writeMathResult();
    ScintillaEditBase::keyPressEvent(event);
    send(SCI_ENDUNDOACTION);
}

bool EditorView::writeMathResult() {
    if (!math_ || send(SCI_GETREADONLY) || send(SCI_GETSELECTIONS) != 1 || !send(SCI_GETSELECTIONEMPTY)) return false;
    const sptr_t caret = send(SCI_GETCURRENTPOS);
    const sptr_t lineStart = send(SCI_POSITIONFROMLINE, send(SCI_LINEFROMPOSITION, caret));
    if (caret <= lineStart || caret - lineStart > 4096) return false;
    QByteArray buffer(qsizetype(caret - lineStart) + 1, '\0');
    Sci_TextRangeFull range{{lineStart, caret}, buffer.data()};
    send(SCI_GETTEXTRANGEFULL, 0, reinterpret_cast<sptr_t>(&range));
    QString line = QString::fromUtf8(buffer.constData(), qsizetype(caret - lineStart));
    // The "=" that asks, with blanks after it.
    qsizetype end = line.size();
    while (end > 0 && line[end - 1].isSpace()) --end;
    if (end == 0 || line[end - 1] != u'=') return false;
    const auto result = plumacode::math::evaluateBeforeEquals(QStringView(line).left(end - 1), mathDecimal_);
    if (!result) return false;
    const QByteArray written = plumacode::math::format(*result, plumacode::math::Output::Decimal, mathDecimal_).toUtf8();
    send(SCI_REPLACESEL, 0, reinterpret_cast<sptr_t>(written.constData()));
    return true;
}

// Settings that Scintilla stores in the document, not in the view: they are applied again
// when the view gets a new document (adoptDocument).
void EditorView::applyDocumentSettings() {
    send(SCI_SETCODEPAGE, SC_CP_UTF8);
    // The buffer always uses '\n'; the file's own line endings are applied when saving (F-03).
    send(SCI_SETEOLMODE, SC_EOL_LF);
}

void EditorView::applyDefaults() {
    applyDocumentSettings();
    send(SCI_SETTECHNOLOGY, SC_TECHNOLOGY_DEFAULT);
    send(SCI_SETBUFFEREDDRAW, 0);  // Qt already double-buffers.

    // Multi-cursor, Sublime style (E-02).
    send(SCI_SETMULTIPLESELECTION, 1);
    send(SCI_SETADDITIONALSELECTIONTYPING, 1);
    send(SCI_SETMULTIPASTE, SC_MULTIPASTE_EACH);
    send(SCI_SETMOUSESELECTIONRECTANGULARSWITCH, 1);
    send(SCI_SETRECTANGULARSELECTIONMODIFIER, SCMOD_ALT);
    send(SCI_SETVIRTUALSPACEOPTIONS, SCVS_RECTANGULARSELECTION);

    setIndentation(false, 4);
    send(SCI_SETTABINDENTS, 1);
    send(SCI_SETBACKSPACEUNINDENTS, 1);
    send(SCI_SETINDENTATIONGUIDES, SC_IV_LOOKBOTH);
    // Ctrl+/ is Toggle Comment (E-04), not Scintilla's "word part left".
    send(SCI_CLEARCMDKEY, '/' + (SCMOD_CTRL << 16));
    send(SCI_CLEARCMDKEY, '/' + ((SCMOD_CTRL | SCMOD_SHIFT) << 16));
    // Scintilla's own keys that Sublime uses for other commands: they must not act when the
    // user unbinds those commands (duplicate selection, cut/delete/copy/transpose line, case).
    for (const int key : {'D', 'L', 'T', 'U'}) {
        send(SCI_CLEARCMDKEY, key + (SCMOD_CTRL << 16));
        send(SCI_CLEARCMDKEY, key + ((SCMOD_CTRL | SCMOD_SHIFT) << 16));
    }
#ifdef Q_OS_MACOS
    // The macOS text keys, which Scintilla only has for its Cocoa version (Cmd is SCMOD_CTRL
    // here): Cmd+arrows to the line or document ends, Option+arrows by words, and deleting
    // with them.
    struct MacKey {
        int key;
        int modifiers;
        int command;
    };
    constexpr int cmd = SCMOD_CTRL, opt = SCMOD_ALT, shift = SCMOD_SHIFT;
    const MacKey keys[] = {
        {SCK_LEFT, cmd, SCI_VCHOME},           {SCK_LEFT, cmd | shift, SCI_VCHOMEEXTEND},
        {SCK_RIGHT, cmd, SCI_LINEEND},         {SCK_RIGHT, cmd | shift, SCI_LINEENDEXTEND},
        {SCK_UP, cmd, SCI_DOCUMENTSTART},      {SCK_UP, cmd | shift, SCI_DOCUMENTSTARTEXTEND},
        {SCK_DOWN, cmd, SCI_DOCUMENTEND},      {SCK_DOWN, cmd | shift, SCI_DOCUMENTENDEXTEND},
        {SCK_LEFT, opt, SCI_WORDLEFT},         {SCK_LEFT, opt | shift, SCI_WORDLEFTEXTEND},
        {SCK_RIGHT, opt, SCI_WORDRIGHTEND},    {SCK_RIGHT, opt | shift, SCI_WORDRIGHTENDEXTEND},
        {SCK_BACK, opt, SCI_DELWORDLEFT},      {SCK_BACK, cmd, SCI_DELLINELEFT},
        {SCK_DELETE, opt, SCI_DELWORDRIGHTEND}, {SCK_DELETE, cmd, SCI_DELLINERIGHT},
    };
    for (const MacKey& k : keys) send(SCI_ASSIGNCMDKEY, k.key + (k.modifiers << 16), k.command);
#endif
    send(SCI_SETSCROLLWIDTHTRACKING, 1);
    send(SCI_SETSCROLLWIDTH, 1);
    send(SCI_SETENDATLASTLINE, 0);  // C-06: "scrollBeyondLastLine" (setDisplay)
    send(SCI_SETCARETLINEVISIBLEALWAYS, 1);
    // E-08: the rest of a wrapped line keeps its indentation, and an arrow at the end of each
    // piece shows that the line goes on (there is no line break in the file).
    send(SCI_SETWRAPINDENTMODE, SC_WRAPINDENT_SAME);
    send(SCI_SETWRAPVISUALFLAGS, SC_WRAPVISUALFLAG_END);
    // E-30: when shown, a tab is a line across its width ("—"), as in VS Code.
    send(SCI_SETTABDRAWMODE, SCTD_STRIKEOUT);

    // Margins: 0 = line numbers, 1 = the change marks (DG-01), 2 = folding (E-07).
    send(SCI_SETMARGINTYPEN, 0, SC_MARGIN_NUMBER);
    send(SCI_SETMARGINTYPEN, 1, SC_MARGIN_SYMBOL);
    // The comparison tints (G-13) are line backgrounds, which Scintilla only paints for markers
    // that some margin's mask includes; this margin draws nothing for them.
    send(SCI_SETMARGINMASKN, 1, kChangeMask | (1 << kCompareRemoved) | (1 << kCompareAdded) | kConflictMask);
    send(SCI_SETMARGINWIDTHN, 1, 0);  // shown with setChangeMarginVisible()
    send(SCI_SETMARGINSENSITIVEN, 1, 1);  // DG-05: a click on a mark shows the change
    // A bar for added and modified lines; a triangle where lines were deleted.
    send(SCI_MARKERDEFINE, kChangeAdded, SC_MARK_FULLRECT);
    send(SCI_MARKERDEFINE, kChangeModified, SC_MARK_FULLRECT);
    send(SCI_MARKERDEFINE, kChangeDeleted, SC_MARK_ARROW);
    for (const int marker : {kCompareRemoved, kCompareAdded, kConflictOurs, kConflictTheirs, kConflictMarker}) {
        send(SCI_MARKERDEFINE, marker, SC_MARK_BACKGROUND);
        send(SCI_MARKERSETALPHA, marker, 70);
    }
    send(SCI_SETMARGINS, 4);
    send(SCI_SETMARGINTYPEN, kPullCommentMargin, SC_MARGIN_SYMBOL);
    send(SCI_SETMARGINMASKN, kPullCommentMargin, kPullCommentMask);
    send(SCI_SETMARGINWIDTHN, kPullCommentMargin, 0);  // shown with setPullCommentMarginVisible()
    send(SCI_SETMARGINSENSITIVEN, kPullCommentMargin, 1);  // GH-09: a click shows the comments
    send(SCI_SETMARGINLEFT, 0, 4);
    send(SCI_SETMARGINTYPEN, kFoldMargin, SC_MARGIN_SYMBOL);
    send(SCI_SETMARGINMASKN, kFoldMargin, SC_MASK_FOLDERS);
    send(SCI_SETMARGINSENSITIVEN, kFoldMargin, 1);
    send(SCI_SETMARGINWIDTHN, kFoldMargin, 0);  // shown for languages that fold
    // Arrows, as in Sublime: right for a folded block, down for an open one.
    for (const int marker : {SC_MARKNUM_FOLDER, SC_MARKNUM_FOLDEREND})
        send(SCI_MARKERDEFINE, marker, SC_MARK_ARROW);
    for (const int marker : {SC_MARKNUM_FOLDEROPEN, SC_MARKNUM_FOLDEROPENMID})
        send(SCI_MARKERDEFINE, marker, SC_MARK_ARROWDOWN);
    for (const int marker : {SC_MARKNUM_FOLDERSUB, SC_MARKNUM_FOLDERTAIL, SC_MARKNUM_FOLDERMIDTAIL})
        send(SCI_MARKERDEFINE, marker, SC_MARK_EMPTY);
    // Clicking an arrow folds, editing a folded line or moving the caret into it unfolds it.
    send(SCI_SETAUTOMATICFOLD, kAutomaticFold);
    send(SCI_SETFOLDFLAGS, SC_FOLDFLAG_LINEAFTER_CONTRACTED);
    send(SCI_BRACEHIGHLIGHTINDICATOR, 1, kBraceIndicator);
    // E-09: each range's own colour, given with its value (showColourCodes).
    send(SCI_INDICSETSTYLE, kColourIndicator, INDIC_FULLBOX);
    send(SCI_INDICSETALPHA, kColourIndicator, 255);
    send(SCI_INDICSETOUTLINEALPHA, kColourIndicator, 255);
    send(SCI_INDICSETUNDER, kColourIndicator, 1);
    send(SCI_INDICSETFLAGS, kColourIndicator, SC_INDICFLAG_VALUEFORE);
    send(SCI_INDICSETSTYLE, kColourTextIndicator, INDIC_TEXTFORE);
    send(SCI_INDICSETFLAGS, kColourTextIndicator, SC_INDICFLAG_VALUEFORE);
    send(SCI_INDICSETSTYLE, kBracketIndicator, INDIC_TEXTFORE);
    send(SCI_INDICSETFLAGS, kBracketIndicator, SC_INDICFLAG_VALUEFORE);
}

void EditorView::applyStyles() {
    // Colours from the theme chosen in the settings (U-03); by default, the built-in theme of
    // the system's light/dark setting.
    const plumacode::Theme& theme = theme_;
    const plumacode::Theme::Editor& e = theme.editor;
    const QByteArray family = fontFamily_.isEmpty()
                                  ? QFontDatabase::systemFont(QFontDatabase::FixedFont).family().toUtf8()
                                  : fontFamily_.toUtf8();
    pixelfonts::ensureLoaded(fontFamily_);  // the fonts that come with PlumaCode, when chosen

    send(SCI_STYLESETFONT, STYLE_DEFAULT, reinterpret_cast<sptr_t>(family.constData()));
    send(SCI_STYLESETSIZEFRACTIONAL, STYLE_DEFAULT, sptr_t(std::lround(baseFontSize() * SC_FONT_SIZE_MULTIPLIER)));
    send(SCI_STYLESETFORE, STYLE_DEFAULT, bgr(e.foreground));
    send(SCI_STYLESETBACK, STYLE_DEFAULT, bgr(e.background));
    // With a monospaced font, ASCII text is measured by arithmetic instead of shaping it with
    // the platform (Qt shapes each run with HarfBuzz): long lines lay out ~10x faster.
    send(SCI_STYLESETCHECKMONOSPACED, STYLE_DEFAULT, 1);
    send(SCI_STYLECLEARALL);

    send(SCI_STYLESETFORE, STYLE_LINENUMBER, bgr(e.lineNumber));
    send(SCI_STYLESETBACK, STYLE_LINENUMBER, bgr(e.lineNumberBackground));
    send(SCI_SETCARETFORE, bgr(e.caret));
    if (display_.renderLineHighlight) send(SCI_SETCARETLINEBACK, bgr(e.currentLine));
    else send(SCI_SETCARETLINEVISIBLE, 0);
    // C-06: the rulers, in the line numbers' colour.
    send(SCI_MULTIEDGECLEARALL);
    send(SCI_SETEDGEMODE, display_.rulers.isEmpty() ? EDGE_NONE : EDGE_MULTILINE);
    for (const int column : display_.rulers) send(SCI_MULTIEDGEADDLINE, column, bgr(e.lineNumber));
    send(SCI_SETSELBACK, 1, bgr(e.selection));
    // E-30: the dots of spaces and lines of tabs, faint; dots a little bigger with the font.
    send(SCI_SETELEMENTCOLOUR, SC_ELEMENT_WHITE_SPACE, bgr(e.whitespaceColor()) | (sptr_t(0xFF) << 24));
    send(SCI_SETWHITESPACESIZE, std::max(1, int(std::lround(baseFontSize() / 7))));
    // Find matches (B-01): the selection colour, lighter, with an outline.
    send(SCI_INDICSETSTYLE, kFindIndicator, INDIC_ROUNDBOX);
    send(SCI_INDICSETFORE, kFindIndicator, bgr(e.selection));
    send(SCI_INDICSETALPHA, kFindIndicator, 90);
    send(SCI_INDICSETOUTLINEALPHA, kFindIndicator, 255);
    send(SCI_INDICSETUNDER, kFindIndicator, 1);
    // The bracket pair (E-06): underlined in the caret colour.
    send(SCI_INDICSETSTYLE, kBraceIndicator, INDIC_COMPOSITIONTHICK);
    send(SCI_INDICSETFORE, kBraceIndicator, bgr(e.caret));
    // DG-01: the change marks.
    send(SCI_SETMARGINBACKN, 1, bgr(e.lineNumberBackground));
    send(SCI_MARKERSETBACK, kCompareRemoved, bgr(e.diffDeleted));
    send(SCI_MARKERSETBACK, kCompareAdded, bgr(e.diffAdded));
    send(SCI_MARKERSETBACK, kConflictOurs, bgr(e.diffAdded));
    send(SCI_MARKERSETBACK, kConflictTheirs, bgr(e.diffModified));
    send(SCI_MARKERSETBACK, kConflictMarker, bgr(e.lineNumber));
    // DG-05: the original lines of a change, in the deleted lines' colour on the margin's.
    send(SCI_STYLESETFORE, kPeekStyle, bgr(e.diffDeleted));
    if (scrollMarks_)
        static_cast<ScrollMarks*>(scrollMarks_.data())->setColours(QColor::fromRgb(e.diffAdded), QColor::fromRgb(e.diffModified),
                                                           QColor::fromRgb(e.diffDeleted));
    send(SCI_STYLESETBACK, kPeekStyle, bgr(e.lineNumberBackground));
    // GH-09: a pull request's comments, in the text's colour on the margin's.
    send(SCI_STYLESETFORE, kCommentStyle, bgr(e.foreground));
    send(SCI_STYLESETBACK, kCommentStyle, bgr(e.lineNumberBackground));
    for (const auto& [marker, colour] : {std::pair{kChangeAdded, e.diffAdded}, std::pair{kChangeModified, e.diffModified},
                                         std::pair{kChangeDeleted, e.diffDeleted}}) {
        send(SCI_MARKERSETFORE, marker, bgr(colour));
        send(SCI_MARKERSETBACK, marker, bgr(colour));
    }
    // The folding margin (E-07) blends with the line numbers.
    send(SCI_SETFOLDMARGINCOLOUR, 1, bgr(e.lineNumberBackground));
    send(SCI_SETFOLDMARGINHICOLOUR, 1, bgr(e.lineNumberBackground));
    for (int marker = SC_MARKNUM_FOLDEREND; marker <= SC_MARKNUM_FOLDEROPEN; ++marker) {
        send(SCI_MARKERSETFORE, marker, bgr(e.lineNumber));
        send(SCI_MARKERSETBACK, marker, bgr(e.lineNumber));
    }

    if (language_.lexer == nullptr) {
        updateLineNumberMargin();
        return;
    }

    // Lexilla styles 0-31 and 40-127 (32-39 are Scintilla's predefined styles), classified by
    // the shared token mapping (also used by the Markdown code blocks).
    for (int id = 0; id < 128; ++id) {
        if (id >= STYLE_DEFAULT && id <= STYLE_LASTPREDEFINED) continue;
        const plumacode::Token token = plumacode::tokenForStyle(language_.lexer, id);
        if (token == plumacode::Token::Default) continue;
        const plumacode::TextStyle& style = theme.style(token);
        if (style.hasColor) send(SCI_STYLESETFORE, id, bgr(style.color));
        if (style.bold) send(SCI_STYLESETBOLD, id, 1);
        if (style.italic) send(SCI_STYLESETITALIC, id, 1);
    }

    updateLineNumberMargin();
}

void EditorView::setAppearance(const plumacode::Theme& theme, const QString& fontFamily, double fontSize) {
    theme_ = theme;
    fontFamily_ = fontFamily;
    fontSize_ = fontSize;
    applyStyles();  // the text keeps its style numbers; only what they look like changes
    showColourCodes();  // codes with alpha blend with the new background
    colourBracketPairs();  // the theme's colours
}

void EditorView::setZoom(int points) {
    send(SCI_SETZOOM, points);
    // A pixel font is sized again for the new zoom: each step is a whole multiple of its cell.
    if (pixelfonts::cellHeight(fontFamily_) > 0) applyStyles();
    updateLineNumberMargin();
}

double EditorView::baseFontSize() const {
    const int cell = pixelfonts::cellHeight(fontFamily_);
    if (cell == 0) return fontSize_;
    // Scintilla adds the zoom, in points, to every style's size: the base size takes it out
    // again, so that size + zoom is the sharp size (U-04 zooms in multiples of the cell).
    const double dpi = logicalDpiY() > 0 ? logicalDpiY() : 96;
    const int zoom = int(send(SCI_GETZOOM));
    const int pixels = std::min(pixelfonts::crispPixelSize(fontFamily_, fontSize_, dpi, zoom),
                                kMaxPixelFontMultiple * cell);
    return pixels * 72.0 / dpi - zoom;
}

int EditorView::zoom() const {
    return int(send(SCI_GETZOOM));
}

void EditorView::setWhitespaceMode(int mode) {
    if (mode == whitespaceMode()) return;
    send(SCI_SETVIEWWS, mode);
}

int EditorView::whitespaceMode() const {
    return int(send(SCI_GETVIEWWS));
}

void EditorView::setDisplay(const plumacode::Settings::Display& display) {
    if (display == display_) return;
    display_ = display;
    send(SCI_SETINDENTATIONGUIDES, display.indentGuides ? SC_IV_LOOKBOTH : SC_IV_NONE);
    send(SCI_SETENDATLASTLINE, display.scrollBeyondLastLine ? 0 : 1);
    send(SCI_SETCARETSTYLE, display.cursorStyle == plumacode::Settings::Display::Cursor::Block ? CARETSTYLE_BLOCK : CARETSTYLE_LINE);
    send(SCI_SETCARETWIDTH, display.cursorWidth);
    send(SCI_SETCARETPERIOD, display.cursorBlinking ? std::max(1, QApplication::cursorFlashTime() / 2) : 0);
    applyStyles();  // the line highlight and the rulers have the theme's colours
    highlightBraces();
    showColourCodes();
}

void EditorView::setWordWrap(bool on) {
    if (on == wordWrap()) return;
    send(SCI_SETWRAPMODE, on ? SC_WRAP_WORD : SC_WRAP_NONE);
}

bool EditorView::wordWrap() const {
    return send(SCI_GETWRAPMODE) != SC_WRAP_NONE;
}

void EditorView::setLanguage(const Language& language) {
    language_ = language;
    lazyLexer_ = language_.lexer != nullptr && std::strcmp(language_.lexer, "json") == 0;
    if (language_.lexer != nullptr) {
        Scintilla::ILexer5* lexer = CreateLexer(language_.lexer);
        if (lazyLexer_) lexer = jsonlexer::create(lexer);
        send(SCI_SETILEXER, 0, reinterpret_cast<sptr_t>(lexer));
        send(SCI_SETKEYWORDS, 0, reinterpret_cast<sptr_t>(language_.keywords));
        // E-07: fold levels from the lexer (braces, tags, indentation for Python and YAML).
        for (const char* property : {"fold", "fold.comment", "fold.preprocessor", "fold.html"})
            send(SCI_SETPROPERTY, reinterpret_cast<uptr_t>(property), reinterpret_cast<sptr_t>("1"));
        send(SCI_SETPROPERTY, reinterpret_cast<uptr_t>("fold.compact"), reinterpret_cast<sptr_t>("0"));
    } else {
        // E-07: no lexer, so no structure; the indentation folds.
        send(SCI_SETILEXER, 0, reinterpret_cast<sptr_t>(createIndentFolder()));
    }
    applyStyles();
    // Restyle lazily, only what is shown: SCI_COLOURISE(0, -1) would lex the whole document
    // on the GUI thread (~300 ms for 20 MB of C++).
    send(SCI_STARTSTYLING, 0);
}

void EditorView::setContent(const QByteArray& utf8) {
    send(SCI_CLEARALL);
    send(SCI_APPENDTEXT, static_cast<uptr_t>(utf8.size()),
         reinterpret_cast<sptr_t>(utf8.constData()));
    send(SCI_EMPTYUNDOBUFFER);
    send(SCI_SETSAVEPOINT);
    send(SCI_GOTOPOS, 0);
    updateLineNumberMargin();
}

Scintilla::ILoader* EditorView::createLoader(qsizetype expectedBytes) {
    const auto lines = send(SCI_GETLINECOUNT);
    // JS-04: past 2 GB, positions do not fit in Scintilla's default 32 bits (a file of 1 GB
    // may grow there, or be UTF-16 that grows as UTF-8).
    const sptr_t options = expectedBytes >= (qsizetype(1) << 30) ? SC_DOCUMENTOPTION_TEXT_LARGE : SC_DOCUMENTOPTION_DEFAULT;
    auto* loader = reinterpret_cast<Scintilla::ILoader*>(send(SCI_CREATELOADER, uptr_t(expectedBytes), options));
    if (lines > 1) {
        // SCI_CREATELOADER also resets this view's line visibility (Scintilla 5.6.9: Editor.cxx,
        // Message::CreateLoader), after which only the first line is displayed. Giving the view
        // its own document again rebuilds it; the caret and scroll position are restored.
        const auto caret = send(SCI_GETCURRENTPOS);
        const auto anchor = send(SCI_GETANCHOR);
        const auto firstLine = send(SCI_GETFIRSTVISIBLELINE);
        const auto xOffset = send(SCI_GETXOFFSET);
        const sptr_t document = send(SCI_GETDOCPOINTER);
        send(SCI_ADDREFDOCUMENT, 0, document);
        send(SCI_SETDOCPOINTER, 0, document);
        send(SCI_RELEASEDOCUMENT, 0, document);
        send(SCI_SETSEL, anchor, caret);
        send(SCI_SETFIRSTVISIBLELINE, firstLine);
        send(SCI_SETXOFFSET, xOffset);
    }
    return loader;
}

void EditorView::adoptSharedDocument(void* document) {
    send(SCI_SETDOCPOINTER, 0, reinterpret_cast<sptr_t>(document));
    send(SCI_RELEASEDOCUMENT, 0, reinterpret_cast<sptr_t>(document));  // the view holds it now
    applyDocumentSettings();
    updateLineNumberMargin();
}

void EditorView::adoptDocument(void* document) {
    const bool tabs = usesTabs();
    const int width = indentWidth();
    send(SCI_SETDOCPOINTER, 0, reinterpret_cast<sptr_t>(document));
    send(SCI_RELEASEDOCUMENT, 0, reinterpret_cast<sptr_t>(document));  // the view holds it now
    applyDocumentSettings();
    setIndentation(tabs, width);
    setLanguage(language_);  // the lexer belongs to the document
    send(SCI_SETUNDOCOLLECTION, 1);  // loaders turn it off
    send(SCI_EMPTYUNDOBUFFER);
    send(SCI_SETSAVEPOINT);
    send(SCI_GOTOPOS, 0);
    updateLineNumberMargin();
}

QByteArray EditorView::content() const {
    const auto length = static_cast<qsizetype>(send(SCI_GETLENGTH));
    // SCI_GETCHARACTERPOINTER returns a pointer into Scintilla's buffer (made contiguous).
    const auto* data = reinterpret_cast<const char*>(send(SCI_GETCHARACTERPOINTER));
    return QByteArray(data, length);
}

QByteArrayView EditorView::text() const {
    const auto length = static_cast<qsizetype>(send(SCI_GETLENGTH));
    return QByteArrayView(reinterpret_cast<const char*>(send(SCI_GETCHARACTERPOINTER)), length);
}

bool EditorView::isModified() const {
    return send(SCI_GETMODIFY) != 0;
}

void EditorView::markSaved() {
    send(SCI_SETSAVEPOINT);
}

namespace {

constexpr quint32 kUndoMagic = 0x50435548;  // "PCUH"
constexpr quint32 kUndoVersion = 1;

}  // namespace

std::optional<QByteArray> EditorView::undoHistory(qint64 limit, bool savePoint) const {
    const int actions = int(send(SCI_GETUNDOACTIONS));
    if (actions <= 0) return std::nullopt;
    QByteArray out;
    QDataStream stream(&out, QIODevice::WriteOnly);
    stream.setVersion(QDataStream::Qt_6_0);
    const qint32 save = savePoint ? qint32(send(SCI_GETUNDOSAVEPOINT)) : -1;
    const qint32 detach = qint32(send(SCI_GETUNDODETACH));
    stream << kUndoMagic << kUndoVersion << qint32(actions) << save << (savePoint || detach >= 0 ? detach : qint32(send(SCI_GETUNDOSAVEPOINT)))
           << qint32(send(SCI_GETUNDOCURRENT));
    QByteArray text;
    // In order from the first: Scintilla reads its stack forwards (other orders are O(n²)).
    for (int i = 0; i < actions; ++i) {
        const auto length = send(SCI_GETUNDOACTIONTEXT, uptr_t(i), 0);
        if (out.size() + length > limit) return std::nullopt;
        text.resize(length);
        if (length > 0) send(SCI_GETUNDOACTIONTEXT, uptr_t(i), reinterpret_cast<sptr_t>(text.data()));
        stream << qint32(send(SCI_GETUNDOACTIONTYPE, uptr_t(i))) << qint64(send(SCI_GETUNDOACTIONPOSITION, uptr_t(i)))
               << qint64(length);
        stream.writeRawData(text.constData(), int(length));
    }
    return out;
}

bool EditorView::restoreUndoHistory(const QByteArray& history, bool savePoint) {
    send(SCI_EMPTYUNDOBUFFER);
    QDataStream stream(history);
    stream.setVersion(QDataStream::Qt_6_0);
    quint32 magic = 0, version = 0;
    qint32 actions = 0, save = -1, detach = -1, current = 0;
    stream >> magic >> version >> actions >> save >> detach >> current;
    if (stream.status() != QDataStream::Ok || magic != kUndoMagic || version != kUndoVersion || actions <= 0) return false;
    QByteArray text;
    for (qint32 i = 0; i < actions; ++i) {
        qint32 type = 0;
        qint64 position = 0, length = 0;
        stream >> type >> position >> length;
        if (stream.status() != QDataStream::Ok || length < 0 || length > history.size()) {
            send(SCI_EMPTYUNDOBUFFER);
            return false;
        }
        text.resize(length);
        if (stream.readRawData(text.data(), int(length)) != length) {
            send(SCI_EMPTYUNDOBUFFER);
            return false;
        }
        send(SCI_PUSHUNDOACTIONTYPE, uptr_t(type), sptr_t(position));
        send(SCI_CHANGELASTUNDOACTIONTEXT, uptr_t(length), reinterpret_cast<sptr_t>(text.constData()));
    }
    send(SCI_SETUNDOSAVEPOINT, uptr_t(savePoint ? save : -1));
    send(SCI_SETUNDODETACH, uptr_t(savePoint || detach >= 0 ? detach : save));
    send(SCI_SETUNDOTENTATIVE, uptr_t(-1));  // as Scintilla advises: the tentative change committed
    send(SCI_SETSTATUS, SC_STATUS_OK);
    send(SCI_SETUNDOCURRENT, uptr_t(current));  // last: it checks the history against the text
    if (send(SCI_GETSTATUS) != SC_STATUS_OK) {
        send(SCI_SETSTATUS, SC_STATUS_OK);
        send(SCI_EMPTYUNDOBUFFER);
        return false;
    }
    return true;
}

bool EditorView::usesTabs() const {
    return send(SCI_GETUSETABS) != 0;
}

int EditorView::indentWidth() const {
    const auto indent = static_cast<int>(send(SCI_GETINDENT));
    return indent > 0 ? indent : static_cast<int>(send(SCI_GETTABWIDTH));
}

void EditorView::setIndentation(bool tabs, int width) {
    send(SCI_SETUSETABS, tabs ? 1 : 0);
    send(SCI_SETTABWIDTH, width);
    send(SCI_SETINDENT, width);
}

int EditorView::caretLine() const {
    return static_cast<int>(send(SCI_LINEFROMPOSITION, send(SCI_GETCURRENTPOS))) + 1;
}

int EditorView::caretColumn() const {
    return static_cast<int>(send(SCI_GETCOLUMN, send(SCI_GETCURRENTPOS))) + 1;
}

qsizetype EditorView::selectedCharacters() const {
    qsizetype count = 0;
    const auto selections = send(SCI_GETSELECTIONS);
    for (sptr_t i = 0; i < selections; ++i)
        count += send(SCI_COUNTCHARACTERS, send(SCI_GETSELECTIONNSTART, i), send(SCI_GETSELECTIONNEND, i));
    return count;
}

QStringList EditorView::selectedTextPieces(qsizetype limit) const {
    const auto selections = send(SCI_GETSELECTIONS);
    qsizetype total = 0;
    for (sptr_t i = 0; i < selections; ++i) total += send(SCI_GETSELECTIONNEND, i) - send(SCI_GETSELECTIONNSTART, i);
    if (total == 0 || total > limit) return {};
    QStringList pieces;
    for (sptr_t i = 0; i < selections; ++i) {
        const sptr_t from = send(SCI_GETSELECTIONNSTART, i), to = send(SCI_GETSELECTIONNEND, i);
        if (to <= from) continue;
        QByteArray buffer(qsizetype(to - from) + 1, '\0');
        Sci_TextRangeFull range{{from, to}, buffer.data()};
        send(SCI_GETTEXTRANGEFULL, 0, reinterpret_cast<sptr_t>(&range));
        pieces += QString::fromUtf8(buffer.constData(), qsizetype(to - from)).split(u'\n');
    }
    return pieces;
}

void EditorView::updateLineNumberMargin() {
    const auto lines = static_cast<long long>(send(SCI_GETLINECOUNT));
    QByteArray sample = "_" + QByteArray::number(qMax(lines, 99LL));
    const auto width = send(SCI_TEXTWIDTH, STYLE_LINENUMBER,
                            reinterpret_cast<sptr_t>(sample.constData()));
    send(SCI_SETMARGINWIDTHN, 0, display_.lineNumbers ? width + 8 : 0);
    // The folding margin: as wide as a line is high (every document folds, E-07).
    send(SCI_SETMARGINWIDTHN, kFoldMargin, display_.folding ? send(SCI_TEXTHEIGHT, 0) : 0);
    // The change marks: a narrow bar, a fifth of a line's height (DG-01).
    send(SCI_SETMARGINWIDTHN, 1, changeMargin_ ? std::max<sptr_t>(4, send(SCI_TEXTHEIGHT, 0) / 5) : 0);
    if (pullCommentMargin_) definePullCommentMarkers();
    send(SCI_SETMARGINWIDTHN, kPullCommentMargin, pullCommentMargin_ ? send(SCI_TEXTHEIGHT, 0) + 2 : 0);
}

void EditorView::setPullCommentMarginVisible(bool visible) {
    if (visible == pullCommentMargin_) return;
    pullCommentMargin_ = visible;
    updateLineNumberMargin();
}

void EditorView::definePullCommentMarkers() {
    // A speech bubble as high as a line, drawn at the screen's scale: in the changes' blue when
    // the conversation is open, in the line numbers' grey when it is resolved.
    const qreal ratio = std::max<qreal>(1, devicePixelRatioF());
    const int side = int(std::lround(qreal(send(SCI_TEXTHEIGHT, 0)) * 0.8 * ratio)) | 1;
    for (const auto& [marker, rgb] : {std::pair{kPullComment, theme_.editor.diffModified}, std::pair{kPullCommentResolved, theme_.editor.lineNumber}}) {
        QImage image(side, side, QImage::Format_RGBA8888);
        image.fill(Qt::transparent);
        QPainter p(&image);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor::fromRgb(rgb));
        const qreal m = side * 0.08;
        const QRectF body(m, m, side - 2 * m, side * 0.68);
        p.drawRoundedRect(body, side * 0.18, side * 0.18);
        const QPointF tail[] = {{body.left() + side * 0.22, body.bottom() - 1}, {body.left() + side * 0.5, body.bottom() - 1},
                                {body.left() + side * 0.2, side - m}};
        p.drawPolygon(tail, 3);
        p.end();
        // Scintilla wants RGBA, not premultiplied.
        image = image.convertToFormat(QImage::Format_RGBA8888);
        send(SCI_RGBAIMAGESETWIDTH, side);
        send(SCI_RGBAIMAGESETHEIGHT, side);
        send(SCI_RGBAIMAGESETSCALE, int(std::lround(ratio * 100)));
        send(SCI_MARKERDEFINERGBAIMAGE, marker, reinterpret_cast<sptr_t>(image.constBits()));
    }
}

plumacode::Token EditorView::tokenAt(sptr_t position) const {
    if (language_.lexer == nullptr) return plumacode::Token::Default;
    const int style = int(const_cast<EditorView*>(this)->send(SCI_GETSTYLEINDEXAT, position));
    return plumacode::tokenForStyle(language_.lexer, style);
}

void EditorView::setChangeMarginVisible(bool visible) {
    if (visible == changeMargin_) return;
    changeMargin_ = visible;
    updateLineNumberMargin();
    if (scrollMarks_) scrollMarks_->update();
}

bool EditorView::detectIndentation() {
    // The first 1000 lines, read in place (the file may be large).
    const auto lines = send(SCI_GETLINECOUNT);
    const auto end = lines > 1000 ? send(SCI_POSITIONFROMLINE, 1000) : send(SCI_GETLENGTH);
    const auto* data = reinterpret_cast<const char*>(send(SCI_GETRANGEPOINTER, 0, end));
    const std::optional<plumacode::Indentation> found = plumacode::detectIndentation(QByteArrayView(data, end));
    if (!found) return false;
    setIndentation(found->tabs, found->width > 0 ? found->width : indentWidth());
    return true;
}

QByteArray EditorView::indentUnit() const {
    return usesTabs() ? QByteArray("\t") : QByteArray(indentWidth(), ' ');
}

namespace {

struct Edit {
    sptr_t position;
    sptr_t inserted = 0;  // bytes inserted at `position`
    sptr_t removed = 0;   // or bytes removed from it
    bool moveEqual = false;  // a non-empty selection's end at `position` moves with the insertion
};

// Where `p` ends up after `edits` (positions in the original text).
sptr_t mapPosition(sptr_t p, const std::vector<Edit>& edits, bool emptySelection) {
    sptr_t delta = 0;
    for (const Edit& e : edits) {
        if (e.inserted > 0) {
            if (p > e.position || (p == e.position && (emptySelection || e.moveEqual))) delta += e.inserted;
        } else if (p >= e.position + e.removed) {
            delta -= e.removed;
        } else if (p > e.position) {
            delta -= p - e.position;
        }
    }
    return p + delta;
}

}  // namespace

bool EditorView::toggleComment() {
    if (!language_.lineComment && !language_.blockCommentStart) return false;
    if (send(SCI_GETREADONLY)) return false;

    struct Selection {
        sptr_t anchor;
        sptr_t caret;
    };
    QList<Selection> selections;
    const auto count = send(SCI_GETSELECTIONS);
    for (sptr_t i = 0; i < count; ++i)
        selections.append({send(SCI_GETSELECTIONNANCHOR, i), send(SCI_GETSELECTIONNCARET, i)});
    const auto mainSelection = send(SCI_GETMAINSELECTION);

    auto lineText = [this](sptr_t from, sptr_t length) {
        return QByteArrayView(reinterpret_cast<const char*>(send(SCI_GETRANGEPOINTER, from, length)), length);
    };

    std::vector<Edit> edits;
    if (language_.lineComment) {
        // The lines of every selection; a selection that ends at the start of a line leaves
        // that line out, as when whole lines are selected.
        std::set<sptr_t> lines;
        for (const Selection& sel : selections) {
            const sptr_t start = std::min(sel.anchor, sel.caret);
            const sptr_t end = std::max(sel.anchor, sel.caret);
            const sptr_t first = send(SCI_LINEFROMPOSITION, start);
            sptr_t last = send(SCI_LINEFROMPOSITION, end);
            if (last > first && end == send(SCI_POSITIONFROMLINE, last)) --last;
            for (sptr_t line = first; line <= last; ++line) lines.insert(line);
        }
        const QByteArray marker(language_.lineComment);
        const QByteArray insert = marker + ' ';
        bool allCommented = true;
        bool anyText = false;
        sptr_t minIndent = -1;
        for (const sptr_t line : lines) {
            const sptr_t indentPos = send(SCI_GETLINEINDENTPOSITION, line);
            const sptr_t lineEnd = send(SCI_GETLINEENDPOSITION, line);
            if (indentPos == lineEnd) continue;  // blank lines are left alone
            anyText = true;
            if (!lineText(indentPos, lineEnd - indentPos).startsWith(marker)) allCommented = false;
            const sptr_t indent = send(SCI_GETLINEINDENTATION, line);
            minIndent = minIndent < 0 ? indent : std::min(minIndent, indent);
        }
        if (anyText && allCommented) {
            for (const sptr_t line : lines) {
                const sptr_t indentPos = send(SCI_GETLINEINDENTPOSITION, line);
                const sptr_t lineEnd = send(SCI_GETLINEENDPOSITION, line);
                if (indentPos == lineEnd) continue;
                const QByteArrayView after = lineText(indentPos, lineEnd - indentPos);
                const sptr_t length = marker.size() + (after.size() > marker.size() && after[marker.size()] == ' ' ? 1 : 0);
                edits.push_back({indentPos, 0, length});
            }
        } else {
            // "// " at the smallest indentation, so that the markers line up; a blank line is
            // commented only when nothing else is.
            for (const sptr_t line : lines) {
                const sptr_t indentPos = send(SCI_GETLINEINDENTPOSITION, line);
                const bool blank = indentPos == send(SCI_GETLINEENDPOSITION, line);
                if (blank && anyText) continue;
                const sptr_t at = blank ? indentPos : send(SCI_FINDCOLUMN, line, minIndent);
                edits.push_back({at, insert.size(), 0});
            }
        }
        send(SCI_BEGINUNDOACTION);
        for (auto it = edits.rbegin(); it != edits.rend(); ++it) {
            if (it->inserted) send(SCI_INSERTTEXT, it->position, reinterpret_cast<sptr_t>(insert.constData()));
            else send(SCI_DELETERANGE, it->position, it->removed);
        }
        send(SCI_ENDUNDOACTION);
    } else {
        // Block comments: each selection, or the text of the caret's line.
        const QByteArray open = QByteArray(language_.blockCommentStart) + ' ';
        const QByteArray close = ' ' + QByteArray(language_.blockCommentEnd);
        const QByteArray openMarker(language_.blockCommentStart);
        const QByteArray closeMarker(language_.blockCommentEnd);
        struct Wrap {
            sptr_t start;
            sptr_t end;
        };
        std::vector<Wrap> ranges;
        for (const Selection& sel : selections) {
            sptr_t start = std::min(sel.anchor, sel.caret);
            sptr_t end = std::max(sel.anchor, sel.caret);
            if (start == end) {
                const sptr_t line = send(SCI_LINEFROMPOSITION, start);
                start = send(SCI_GETLINEINDENTPOSITION, line);
                end = send(SCI_GETLINEENDPOSITION, line);
                if (start == end) continue;
            }
            ranges.push_back({start, end});
        }
        std::sort(ranges.begin(), ranges.end(), [](const Wrap& a, const Wrap& b) { return a.start < b.start; });
        for (const Wrap& r : ranges) {
            // Already a comment (ignoring surrounding whitespace): unwrap it.
            const QByteArrayView text = lineText(r.start, r.end - r.start);
            qsizetype lead = 0;
            while (lead < text.size() && (text[lead] == ' ' || text[lead] == '\t' || text[lead] == '\n')) ++lead;
            qsizetype trail = text.size();
            while (trail > lead && (text[trail - 1] == ' ' || text[trail - 1] == '\t' || text[trail - 1] == '\n')) --trail;
            const QByteArrayView inner = text.sliced(lead, trail - lead);
            if (inner.size() >= openMarker.size() + closeMarker.size() && inner.startsWith(openMarker) &&
                inner.endsWith(closeMarker)) {
                sptr_t openLength = openMarker.size();
                if (inner.size() > openLength && inner[openLength] == ' ') ++openLength;
                sptr_t closeLength = closeMarker.size();
                const qsizetype beforeClose = inner.size() - closeMarker.size() - 1;
                if (beforeClose >= openLength && inner[beforeClose] == ' ') ++closeLength;
                edits.push_back({r.start + lead, 0, openLength});
                edits.push_back({r.start + trail - closeLength, 0, closeLength});
            } else {
                edits.push_back({r.start, open.size(), 0, false});
                edits.push_back({r.end, close.size(), 0, true});
            }
        }
        send(SCI_BEGINUNDOACTION);
        for (auto it = edits.rbegin(); it != edits.rend(); ++it) {
            if (it->inserted) {
                const QByteArray& text = it->moveEqual ? close : open;
                send(SCI_INSERTTEXT, it->position, reinterpret_cast<sptr_t>(text.constData()));
            } else {
                send(SCI_DELETERANGE, it->position, it->removed);
            }
        }
        send(SCI_ENDUNDOACTION);
    }

    // The selections follow the text they were on.
    for (qsizetype i = 0; i < selections.size(); ++i) {
        const bool empty = selections[i].anchor == selections[i].caret;
        const sptr_t anchor = mapPosition(selections[i].anchor, edits, empty);
        const sptr_t caret = mapPosition(selections[i].caret, edits, empty);
        if (i == 0) send(SCI_SETSELECTION, caret, anchor);
        else send(SCI_ADDSELECTION, caret, anchor);
    }
    send(SCI_SETMAINSELECTION, mainSelection);
    return true;
}

void EditorView::autoIndentNewLines() {
    // Each caret that is at the start of a line (after Enter), from the last one up, so that
    // earlier positions stay valid.
    const auto count = send(SCI_GETSELECTIONS);
    std::vector<std::pair<sptr_t, sptr_t>> carets;  // position, selection
    for (sptr_t i = 0; i < count; ++i) {
        const sptr_t caret = send(SCI_GETSELECTIONNCARET, i);
        if (caret == send(SCI_GETSELECTIONNANCHOR, i)) carets.emplace_back(caret, i);
    }
    std::sort(carets.begin(), carets.end(), std::greater<>());
    const QByteArray unit = indentUnit();
    for (const auto& [caret, selection] : carets) {
        const sptr_t line = send(SCI_LINEFROMPOSITION, caret);
        if (line == 0 || caret != send(SCI_POSITIONFROMLINE, line)) continue;
        const sptr_t prevStart = send(SCI_POSITIONFROMLINE, line - 1);
        const sptr_t prevLength = caret - 1 - prevStart;
        const QByteArrayView previous(reinterpret_cast<const char*>(send(SCI_GETRANGEPOINTER, prevStart, prevLength)), prevLength);
        qsizetype indentLength = 0;
        while (indentLength < previous.size() && (previous[indentLength] == ' ' || previous[indentLength] == '\t'))
            ++indentLength;
        const QByteArray indent = previous.first(indentLength).toByteArray();
        qsizetype last = previous.size();
        while (last > 0 && (previous[last - 1] == ' ' || previous[last - 1] == '\t')) --last;
        const char opener = last > 0 ? previous[last - 1] : '\0';
        const bool python = language_.lexer && qstrcmp(language_.lexer, "python") == 0;
        const bool comment = python && previous.sliced(indentLength).startsWith('#');
        const bool opens = opener == '{' || opener == '[' || opener == '(' || (python && opener == ':' && !comment);
        const char next = static_cast<char>(send(SCI_GETCHARAT, caret));
        const bool closes = (opener == '{' && next == '}') || (opener == '[' && next == ']') || (opener == '(' && next == ')');

        QByteArray insert = indent;
        if (opens) insert += unit;
        sptr_t target = caret + insert.size();
        if (closes) insert += '\n' + indent;  // "{|}" + Enter: the closing bracket gets its own line
        if (insert.isEmpty()) continue;
        // Not SCI_INSERTTEXT: it leaves a single caret.
        send(SCI_SETTARGETRANGE, caret, caret);
        send(SCI_REPLACETARGET, insert.size(), reinterpret_cast<sptr_t>(insert.constData()));
        send(SCI_SETSELECTIONNCARET, selection, target);
        send(SCI_SETSELECTIONNANCHOR, selection, target);
    }
}

void EditorView::outdentClosingBracket() {
    const auto count = send(SCI_GETSELECTIONS);
    for (sptr_t i = 0; i < count; ++i) {
        const sptr_t caret = send(SCI_GETSELECTIONNCARET, i);
        if (caret != send(SCI_GETSELECTIONNANCHOR, i) || caret == 0) continue;
        const sptr_t line = send(SCI_LINEFROMPOSITION, caret);
        // Only a bracket typed after the indentation alone.
        if (send(SCI_GETLINEINDENTPOSITION, line) != caret - 1) continue;
        const sptr_t match = send(SCI_BRACEMATCH, caret - 1, 0);
        if (match < 0) continue;
        const sptr_t indent = send(SCI_GETLINEINDENTATION, send(SCI_LINEFROMPOSITION, match));
        if (indent < send(SCI_GETLINEINDENTATION, line)) send(SCI_SETLINEINDENTATION, line, indent);
    }
}

void EditorView::goToLine(qsizetype line, qsizetype column) {
    const sptr_t index = std::clamp<sptr_t>(line - 1, 0, send(SCI_GETLINECOUNT) - 1);
    const sptr_t position = send(SCI_FINDCOLUMN, index, std::max<sptr_t>(column - 1, 0));
    send(SCI_ENSUREVISIBLE, index);
    send(SCI_SETEMPTYSELECTION, position);
    const sptr_t visible = send(SCI_VISIBLEFROMDOCLINE, index);
    send(SCI_SETFIRSTVISIBLELINE, std::max<sptr_t>(0, visible - send(SCI_LINESONSCREEN) / 2));
    send(SCI_SCROLLCARET);
}

qsizetype EditorView::lineCount() const {
    return send(SCI_GETLINECOUNT);
}

void EditorView::setFindHighlights(plumacode::TextRange visible, const QList<plumacode::TextRange>& matches) {
    send(SCI_SETINDICATORCURRENT, kFindIndicator);
    send(SCI_INDICATORCLEARRANGE, 0, send(SCI_GETLENGTH));
    for (const plumacode::TextRange& m : matches)
        if (m.end > m.start && m.end > visible.start && m.start < visible.end)
            send(SCI_INDICATORFILLRANGE, m.start, m.end - m.start);
}

void EditorView::showColourCodes() {
    // The lines on screen (and a few more), at most 256 KB of them: what is not on screen gets
    // its colours when it is.
    const sptr_t length = send(SCI_GETLENGTH);
    if (!display_.colorDecorators) {  // C-06: off, none anywhere
        for (const int indicator : {kColourIndicator, kColourTextIndicator}) {
            send(SCI_SETINDICATORCURRENT, indicator);
            send(SCI_INDICATORCLEARRANGE, 0, length);
        }
        return;
    }
    const sptr_t firstShown = send(SCI_GETFIRSTVISIBLELINE);
    const sptr_t firstLine = std::max<sptr_t>(0, send(SCI_DOCLINEFROMVISIBLE, firstShown) - 2);
    const sptr_t lastLine = send(SCI_DOCLINEFROMVISIBLE, firstShown + send(SCI_LINESONSCREEN)) + 2;
    const sptr_t from = send(SCI_POSITIONFROMLINE, firstLine);
    sptr_t to = send(SCI_GETLINEENDPOSITION, std::min<sptr_t>(lastLine, send(SCI_GETLINECOUNT) - 1));
    to = std::clamp<sptr_t>(to, from, std::min(length, from + (sptr_t(256) << 10)));
    for (const int indicator : {kColourIndicator, kColourTextIndicator}) {
        send(SCI_SETINDICATORCURRENT, indicator);
        send(SCI_INDICATORCLEARRANGE, from, to - from);
    }
    if (to <= from) return;
    QByteArray buffer(qsizetype(to - from) + 1, '\0');
    Sci_TextRangeFull range{{from, to}, buffer.data()};
    send(SCI_GETTEXTRANGEFULL, 0, reinterpret_cast<sptr_t>(&range));
    // Codes are ASCII: as Latin-1, the characters are the bytes, and their indexes positions.
    const QString text = QString::fromLatin1(buffer.constData(), qsizetype(to - from));
    for (const plumacode::colours::ColourCode& code : plumacode::colours::find(text)) {
        const sptr_t at = from + sptr_t(code.start);
        const plumacode::Rgb shown = plumacode::colours::over(code, theme_.editor.background);  // with its alpha
        send(SCI_SETINDICATORCURRENT, kColourIndicator);
        send(SCI_SETINDICATORVALUE, SC_INDICVALUEBIT | bgr(shown));
        send(SCI_INDICATORFILLRANGE, at, sptr_t(code.length));
        send(SCI_SETINDICATORCURRENT, kColourTextIndicator);
        send(SCI_SETINDICATORVALUE, SC_INDICVALUEBIT | bgr(plumacode::colours::textOn(shown)));
        send(SCI_INDICATORFILLRANGE, at, sptr_t(code.length));
    }
}

void EditorView::setBracketPairColours(bool on) {
    if (on == bracketColours_) return;
    bracketColours_ = on;
    if (!on) {
        send(SCI_SETINDICATORCURRENT, kBracketIndicator);
        send(SCI_INDICATORCLEARRANGE, 0, send(SCI_GETLENGTH));
    }
    colourBracketPairs();
}

void EditorView::colourBracketPairs() {
    // The lines on screen, a few more around them.
    const sptr_t length = send(SCI_GETLENGTH);
    const auto [from, to] = shownText(2, 1024);
    send(SCI_SETINDICATORCURRENT, kBracketIndicator);
    send(SCI_INDICATORCLEARRANGE, from, to - from);
    // Only code has brackets that pair (not plain text), and up to a size that reads quickly.
    constexpr sptr_t kMaxBytes = sptr_t(64) << 20;
    if (!bracketColours_ || language_.lexer == nullptr || to <= from || (length > kMaxBytes && !lazyLexer_)) return;

    const plumacode::Theme::Editor& e = theme_.editor;
    const std::vector<plumacode::Rgb> colours = e.bracketColors(theme_.dark);
    std::vector<std::pair<sptr_t, plumacode::Rgb>> paint;
    std::string open;
    // Each bracket in turn: an opening one at its depth, a closing one at its pair's (closing
    // those left open inside the pair), in red without a pair.
    auto pair = [&](sptr_t at, char c) {
        if (c == '(' || c == '[' || c == '{') {
            if (at >= from) paint.emplace_back(at, colours[open.size() % colours.size()]);
            open.push_back(c);
            return;
        }
        const size_t match = open.find_last_of(c == ')' ? '(' : c == ']' ? '[' : '{');
        if (match == std::string::npos) {
            if (at >= from) paint.emplace_back(at, e.unmatchedBracketColor());
            return;
        }
        open.resize(match);
        if (at >= from) paint.emplace_back(at, colours[open.size() % colours.size()]);
    };

    if (lazyLexer_) {
        // JS-01: the JSON lexer's scan knows them, without the styles (only those shown are
        // coloured); until it has got there, later.
        jsonlexer::Brackets brackets{from, to};
        send(SCI_PRIVATELEXERCALL, jsonlexer::kBrackets, reinterpret_cast<sptr_t>(&brackets));
        bracketsPending_ = !brackets.known;
        if (!brackets.known) return;
        open = std::move(brackets.open);
        for (const auto& [at, c] : brackets.found) pair(at, c);
    } else {
        // Another document (a file loaded, a view of another): read again from its start.
        if (const sptr_t document = send(SCI_GETDOCPOINTER); document != bracketDocument_) {
            bracketDocument_ = document;
            bracketStates_.clear();
        }
        if (bracketStates_.empty()) bracketStates_.emplace_back();
        send(SCI_COLOURISE, send(SCI_GETENDSTYLED), to);  // strings and comments known up to here

        // From the last state known before what is on screen, the text with its styles at once.
        const size_t state = std::min(bracketStates_.size() - 1, size_t(from / kBracketStep));
        open = bracketStates_[state];
        const sptr_t start = sptr_t(state) * kBracketStep;
        std::string styled(size_t(to - start) * 2 + 2, '\0');
        Sci_TextRangeFull range{{start, to}, styled.data()};
        send(SCI_GETSTYLEDTEXTFULL, 0, reinterpret_cast<sptr_t>(&range));

        // Whether a style is a string's or a comment's, once for each style met.
        std::array<signed char, 256> skipped;
        skipped.fill(-1);
        for (sptr_t i = 0, n = to - start; i < n; ++i) {
            const sptr_t at = start + i;
            if (at % kBracketStep == 0 && size_t(at / kBracketStep) == bracketStates_.size()) bracketStates_.push_back(open);
            const char c = styled[size_t(i) * 2];
            if (c != '(' && c != '[' && c != '{' && c != ')' && c != ']' && c != '}') continue;
            const int style = int(static_cast<unsigned char>(styled[size_t(i) * 2 + 1]));
            if (skipped[size_t(style)] < 0) {
                const plumacode::Token token = plumacode::tokenForStyle(language_.lexer, style);
                skipped[size_t(style)] = token == plumacode::Token::Comment || token == plumacode::Token::String;
            }
            if (!skipped[size_t(style)]) pair(at, c);
        }
    }
    send(SCI_SETINDICATORCURRENT, kBracketIndicator);
    for (const auto& [at, colour] : paint) {
        send(SCI_SETINDICATORVALUE, SC_INDICVALUEBIT | bgr(colour));
        send(SCI_INDICATORFILLRANGE, at, 1);
    }
}

void EditorView::clearFindHighlights() {
    send(SCI_SETINDICATORCURRENT, kFindIndicator);
    send(SCI_INDICATORCLEARRANGE, 0, send(SCI_GETLENGTH));
}

bool EditorView::isReadOnly() const {
    return send(SCI_GETREADONLY) != 0;
}

plumacode::TextRange EditorView::selection() const {
    return {send(SCI_GETSELECTIONSTART), send(SCI_GETSELECTIONEND)};
}

int EditorView::selectionCount() const {
    return int(send(SCI_GETSELECTIONS));
}

void EditorView::select(plumacode::TextRange range) {
    send(SCI_SETSEL, range.start, range.end);
}

bool EditorView::selectAll(const QList<plumacode::TextRange>& ranges) {
    if (ranges.isEmpty()) return true;
    send(SCI_SETSELECTION, ranges.first().end, ranges.first().start);
    for (qsizetype i = 1; i < ranges.size(); ++i) send(SCI_ADDSELECTION, ranges[i].end, ranges[i].start);
    send(SCI_SETMAINSELECTION, 0);
    send(SCI_SCROLLCARET);
    return true;
}

qsizetype EditorView::positionAfter(qsizetype position) {
    return send(SCI_POSITIONAFTER, position);
}

void EditorView::replace(const QList<std::pair<plumacode::TextRange, QByteArray>>& edits) {
    // From the end, so that the positions still to replace do not move.
    send(SCI_BEGINUNDOACTION);
    for (auto it = edits.crbegin(); it != edits.crend(); ++it) {
        send(SCI_SETTARGETRANGE, it->first.start, it->first.end);
        send(SCI_REPLACETARGET, it->second.size(), reinterpret_cast<sptr_t>(it->second.constData()));
    }
    send(SCI_ENDUNDOACTION);
}

TextTarget::ViewState EditorView::viewState() const {
    return {send(SCI_GETANCHOR), send(SCI_GETCURRENTPOS), send(SCI_GETFIRSTVISIBLELINE)};
}

void EditorView::restoreViewState(const ViewState& state) {
    send(SCI_SETSEL, state.anchor, state.caret);
    send(SCI_SETFIRSTVISIBLELINE, state.scroll);
}

QList<QMetaObject::Connection> EditorView::watch(QObject* receiver, const Callbacks& callbacks) {
    QList<QMetaObject::Connection> list;
    list << connect(this, &ScintillaEditBase::notifyChange, receiver, [callbacks] {
        if (callbacks.contentChanged) callbacks.contentChanged();
    });
    list << connect(this, &ScintillaEditBase::updateUi, receiver, [callbacks](Scintilla::Update updated) {
        if ((int(updated) & (SC_UPDATE_V_SCROLL | SC_UPDATE_H_SCROLL)) && callbacks.scrolled) callbacks.scrolled();
        if ((int(updated) & SC_UPDATE_SELECTION) && callbacks.selectionChanged) callbacks.selectionChanged();
    });
    return list;
}

plumacode::TextRange EditorView::visibleRange() {
    const sptr_t first = send(SCI_DOCLINEFROMVISIBLE, send(SCI_GETFIRSTVISIBLELINE));
    const sptr_t last = send(SCI_DOCLINEFROMVISIBLE, send(SCI_GETFIRSTVISIBLELINE) + send(SCI_LINESONSCREEN) + 1);
    return {send(SCI_POSITIONFROMLINE, first), send(SCI_GETLINEENDPOSITION, last)};
}

// ---- SS-01, SS-02: smooth scrolling ----

double EditorView::lineHeight() const {
    double h = double(send(SCI_TEXTHEIGHT, 0));
    // Scintilla's pixel-aligned scaling counts in device pixels.
    const double scale = viewport()->property("ScintillaScale").toDouble();
    if (scale > 0) h /= scale;
    return std::max(1.0, h);
}

void EditorView::wheelEvent(QWheelEvent* event) {
    const QPoint pixels = event->pixelDelta();
    const QPoint angle = event->angleDelta();
    const bool zoom = event->modifiers() & Qt::ControlModifier;
    const bool horizontal = std::abs(angle.x()) > std::abs(angle.y()) || (event->modifiers() & Qt::ShiftModifier);
    if (!display_.smoothScrolling || zoom || horizontal || angle.y() == 0) {
        ScintillaEditBase::wheelEvent(event);
        return;
    }
    event->accept();
    if (!pixels.isNull()) {
        // A trackpad (and macOS's mouse): the pixels as they come, momentum included.
        wheelPending_ = 0;
        if (pixels.x() != 0) horizontalScrollBar()->setValue(horizontalScrollBar()->value() - pixels.x());
        scrollByPixels(-pixels.y());
        return;
    }
    // A wheel's notches: QApplication::wheelScrollLines() lines each, in a few frames.
    wheelPending_ += -angle.y() / 120.0 * QApplication::wheelScrollLines() * lineHeight();
    if (!wheelTimer_) {
        wheelTimer_ = new QTimer(this);
        wheelTimer_->setInterval(16);
        connect(wheelTimer_, &QTimer::timeout, this, [this] {
            double step = wheelPending_ * 0.3;
            if (std::abs(wheelPending_) < 1.5) step = wheelPending_;
            else if (std::abs(step) < 1) step = step < 0 ? -1 : 1;
            wheelPending_ -= step;
            scrollByPixels(step);
            if (wheelPending_ == 0) wheelTimer_->stop();
        });
    }
    if (!wheelTimer_->isActive()) wheelTimer_->start();
}

void EditorView::scrollByPixels(double pixels) {
    const double line = lineHeight();
    if (!smooth_) {
        smooth_ = true;
        offset_ = 0;
        smoothFirst_ = send(SCI_GETFIRSTVISIBLELINE);
        smoothCaret_ = send(SCI_GETCURRENTPOS);
    }
    // In thousandths of a pixel: no leftovers of a line that never quite add up to it.
    double at = std::max(0.0, std::round((double(smoothFirst_) * line + offset_ + pixels) * 1000) / 1000);
    // What those thousandths leave over a few frames of a wheel's glide: on the line.
    if (const double whole = std::round(at / line) * line; std::abs(at - whole) < 0.01) at = whole;
    const sptr_t want = sptr_t(std::floor(at / line));
    double offset = at - double(want) * line;
    send(SCI_SETFIRSTVISIBLELINE, want);
    const sptr_t first = send(SCI_GETFIRSTVISIBLELINE);
    // Scintilla stops at the end: the viewport, a line taller, can show one more line.
    if (first < want) offset = line;
    smoothFirst_ = first;
    offset_ = offset;
    applyScrollOffset();
    // On a whole line, with nothing more to come from a wheel: whole lines again.
    if (offset_ == 0 && wheelPending_ == 0) endSmoothScroll(false);
}

double EditorView::scrollPosition() const {
    const sptr_t first = smooth_ ? smoothFirst_ : send(SCI_GETFIRSTVISIBLELINE);
    return double(first) * lineHeight() + (smooth_ ? offset_ : 0);
}

void EditorView::setScrollPosition(double pixels) {
    const double line = lineHeight();
    const double lines = pixels / line;
    if (!smooth_ && std::abs(lines - std::round(lines)) < 0.001) {
        send(SCI_SETFIRSTVISIBLELINE, sptr_t(std::lround(lines)));
        return;
    }
    if (std::abs(pixels - scrollPosition()) >= 0.001) scrollByPixels(pixels - scrollPosition());
}

void EditorView::applyScrollOffset() {
    const int line = int(std::lround(lineHeight()));
    const int top = smooth_ ? int(std::lround(std::min(offset_, double(line)))) : 0;
    setViewportMargins(0, -top, 0, smooth_ ? -(line - top) : 0);
    emit smoothScrolled();
    if (smooth_) {
        // The scroll bars over the taller viewport.
        for (QWidget* w : findChildren<QWidget*>(Qt::FindDirectChildrenOnly))
            if (w->objectName().startsWith(QLatin1String("qt_scrollarea_"))) w->raise();
    }
}

void EditorView::endSmoothScroll(bool snap) {
    if (!smooth_) return;
    const double line = lineHeight();
    const bool next = snap && offset_ >= line / 2;
    smooth_ = false;
    offset_ = 0;
    wheelPending_ = 0;
    if (wheelTimer_) wheelTimer_->stop();
    applyScrollOffset();
    if (next) send(SCI_SETFIRSTVISIBLELINE, smoothFirst_ + 1);
}

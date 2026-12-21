// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <optional>

#include <ScintillaEditBase.h>

#include <QByteArray>
#include <QPointer>
#include <QByteArrayView>
#include <QList>
#include <QString>

#include <utility>
#include <string>
#include <vector>

#include "core/MathExpression.h"
#include "core/TextSearch.h"
#include "core/Settings.h"
#include "core/Theme.h"
#include "editor/TextTarget.h"

#include "core/LanguageRegistry.h"

// Code editor widget: Scintilla configured with PlumaCode defaults.
class QTimer;

namespace Scintilla {
class ILoader;
}

class EditorView : public ScintillaEditBase, public TextTarget {
    Q_OBJECT

public:
    explicit EditorView(QWidget* parent = nullptr);

    // Replaces the buffer content (UTF-8) and resets undo history and save point.
    void setContent(const QByteArray& utf8);

    // Loading without blocking (F-04): createLoader() returns a Scintilla loader whose
    // AddData() may be called from any thread; adoptDocument() then shows the loaded document
    // (from ILoader::ConvertToDocument()) in place of the current one, on the GUI thread, with
    // empty undo history and the editor's settings. A loader that is not adopted must be
    // released with ILoader::Release().
    Scintilla::ILoader* createLoader(qsizetype expectedBytes);
    void adoptDocument(void* document);
    // DG-01: the change marks, in margin 1 (between the line numbers and the folding arrows).
    // The marks belong to the document, so every view of it shows them; the margin to each view.
    static constexpr int kChangeAdded = 20;
    static constexpr int kChangeModified = 21;
    static constexpr int kChangeDeleted = 22;
    static constexpr int kChangeMask = (1 << kChangeAdded) | (1 << kChangeModified) | (1 << kChangeDeleted);
    // G-13: the lines a comparison found only in one side, with a tinted background.
    static constexpr int kCompareRemoved = 18;
    static constexpr int kCompareAdded = 19;
    // GT-40: the two sides of a conflict, and its marker lines, on tinted backgrounds.
    static constexpr int kConflictOurs = 14;
    static constexpr int kConflictTheirs = 15;
    static constexpr int kConflictMarker = 16;
    static constexpr int kConflictMask = (1 << kConflictOurs) | (1 << kConflictTheirs) | (1 << kConflictMarker);
    // GH-09: a comment of the branch's pull request on the line (open or resolved), in margin 3,
    // after the folding arrows, shown with setPullCommentMarginVisible().
    static constexpr int kPullCommentMargin = 3;
    static constexpr int kPullComment = 23;
    static constexpr int kPullCommentResolved = 24;
    static constexpr int kPullCommentMask = (1 << kPullComment) | (1 << kPullCommentResolved);
    void setPullCommentMarginVisible(bool visible);
    bool pullCommentMarginVisible() const { return pullCommentMargin_; }
    // DG-05: the style of the original lines shown under a change.
    static constexpr int kPeekStyle = 254;
    // GH-09: the style of a pull request's comments shown under their line.
    static constexpr int kCommentStyle = 253;
    void setChangeMarginVisible(bool visible);
    // T-05: the kind of text at `position` (comment, keyword…), as the theme colours it.
    plumacode::Token tokenAt(sptr_t position) const;
    bool changeMarginVisible() const { return changeMargin_; }
    // G-03: shows `document`, another view's, which the caller has referenced
    // (SCI_ADDREFDOCUMENT): this view keeps the reference. Its text, undo history and save
    // point stay as they are.
    void adoptSharedDocument(void* document);
    // Returns the buffer content as UTF-8 without copying it twice.
    QByteArray content() const;
    // The buffer itself, valid until the next change (Scintilla makes it contiguous).
    QByteArrayView text() const;

    // Colours and font (U-03, U-04). `fontFamily` empty: the system's fixed-width font.
    void setAppearance(const plumacode::Theme& theme, const QString& fontFamily, double fontSize);
    // Zoom in points added to the font size (Cmd/Ctrl + and −).
    void setZoom(int points);
    int zoom() const;
    QString fontFamily() const { return fontFamily_; }
    // E-08: long lines wrap at the edge of the view, at a word if it can; the text does not change.
    void setWordWrap(bool on);
    // E-30: SCWS_INVISIBLE, SCWS_VISIBLEALWAYS or SCWS_VISIBLEONLYININDENT.
    void setWhitespaceMode(int mode);
    int whitespaceMode() const;
    // E-31: brackets coloured by pair, as VS Code's bracket pair colorization.
    void setBracketPairColours(bool on);
    bool bracketPairColours() const { return bracketColours_; }
    // C-06: the settings of how the editor looks (line numbers, guides, rulers, caret…).
    void setDisplay(const plumacode::Settings::Display& display);
    const plumacode::Settings::Display& display() const { return display_; }
    bool wordWrap() const;

    void setLanguage(const Language& language);
    const Language& language() const { return language_; }

    bool isModified() const;
    void markSaved();

    // UH-01: the undo history, to be kept with the session and given back to the same text
    // (Scintilla's undo save and restore). nullopt when there is none or it would take more
    // than `limit` bytes.
    // Without `savePoint` it leaves out where the text was saved (it was not the file's).
    std::optional<QByteArray> undoHistory(qint64 limit, bool savePoint = true) const;
    // Gives back a history from undoHistory() to the text it was taken with, replacing the
    // current one. Without `savePoint` the saved state is not in it (the file changed since).
    // False if it does not fit the text: the history is then empty.
    bool restoreUndoHistory(const QByteArray& history, bool savePoint);

    // Indentation (U-02; detection comes with E-03).
    bool usesTabs() const;
    int indentWidth() const;
    void setIndentation(bool tabs, int width);
    // E-03: takes the indentation from the document's first lines; false if they do not tell.
    bool detectIndentation();

    // E-04: comments or uncomments the lines of every selection with the language's line
    // comment, or wraps each selection (or line) in its block comment. False if the language
    // has no comments.
    bool toggleComment();

    // Sublime-style commands (phase 3). Each one works on every selection and is one undo step.
    // E-02, multiple selections: the next occurrence of the main selection (an empty caret
    // first selects its word, and then only whole words match), skipping the current one, all
    // of them; one selection per line of each selection; a caret on the line above or below.
    void addNextOccurrence();
    void skipOccurrence();
    void selectAllOccurrences();
    void splitSelectionIntoLines();
    void addCaret(int direction);  // -1: above the first caret, +1: below the last one
    // Selects the whole lines of each selection; again, one line more.
    void expandSelectionToLine();
    // E-05, lines: an empty selection works on its line, a selection on its text (duplicate)
    // or on the lines it touches.
    void duplicateLines();
    void deleteLines();
    void moveLines(int direction);  // -1: up, +1: down
    void joinLines();
    void insertLine(bool above);  // a new indented line below (or above) each caret
    void indentLines();
    void outdentLines();
    // Clipboard, as in Sublime: with nothing selected, copy and cut take the caret's whole
    // line, and pasting such a copy inserts it as a line above the caret, on every system.
    void copy();
    void cut();
    void paste();
    // E-06: typing an opening bracket or quote also types its closing one (or wraps the
    // selection), typing the closing one steps over it, and Backspace deletes an empty pair.
    void setAutoCloseBrackets(bool on) { autoClose_ = on; }
    // MA-02: "?" typed after "=", or Enter after "=", writes the result of the expression before
    // it (Notepad3's "=?").
    void setMath(bool on, plumacode::math::Decimal decimal) { math_ = on; mathDecimal_ = decimal; }
    bool autoCloseBrackets() const { return autoClose_; }
    // Moves the caret to the bracket that matches the one next to it.
    bool goToMatchingBracket();
    // E-07, folding (by the language's structure: braces, tags, or indentation for Python and
    // YAML). fold() and unfold() act on the block around the caret.
    void fold();
    void unfold();
    void foldAll();
    void unfoldAll();

    // TextTarget (find and go to line, B-01 and B-02). goToLine() scrolls the line into the middle.
    QWidget* widget() override { return this; }
    QByteArrayView text() override { return std::as_const(*this).text(); }
    bool isReadOnly() const override;
    plumacode::TextRange selection() const override;
    int selectionCount() const override;
    void select(plumacode::TextRange range) override;
    bool selectAll(const QList<plumacode::TextRange>& ranges) override;
    qsizetype positionAfter(qsizetype position) override;
    void replace(const QList<std::pair<plumacode::TextRange, QByteArray>>& edits) override;
    void setFindHighlights(plumacode::TextRange visible, const QList<plumacode::TextRange>& matches) override;
    void clearFindHighlights() override;
    plumacode::TextRange visibleRange() override;
    qsizetype lineCount() const override;
    void goToLine(qsizetype line, qsizetype column = 1) override;
    ViewState viewState() const override;
    void restoreViewState(const ViewState& state) override;
    QList<QMetaObject::Connection> watch(QObject* receiver, const Callbacks& callbacks) override;

    // 1-based line and column of the main caret (tabs expanded), and selected characters.
    int caretLine() const;
    int caretColumn() const;
    // One level of indentation as the document has it: a tab or so many spaces.
    QByteArray indentUnit() const;
    qsizetype selectedCharacters() const;
    // MA-01: the text of each selection, line by line, for the status bar's result; nothing when
    // the selections hold more than `limit` bytes.
    QStringList selectedTextPieces(qsizetype limit) const;

protected:
    void keyPressEvent(QKeyEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    // E-06: true if the key was an auto-closed bracket or quote, already handled.
    bool typeBracket(QKeyEvent* event);
    void highlightBraces();
    // E-09: the colour codes (#RGB, #RRGGBB, with alpha too) of the lines on screen, each on its colour.
    void showColourCodes();
    // E-31: (), [] and {} of the lines on screen coloured by their depth, so that a bracket
    // and its pair share a colour; those without a pair in red. Brackets in strings and
    // comments do not count.
    void colourBracketPairs();
    // The widths of the margins, when the font or the number of lines changes. GT-07: the
    // diff view puts its own line numbers there.
    virtual void updateLineNumberMargin();

public:
    // SS-01: scrolled by pixels, not only whole lines: the pixels of the first line above the
    // top (0 when not scrolling smoothly). Tests.
    double scrollOffset() const { return smooth_ ? offset_ : 0; }
    // SS-01, SS-02: scrolls down by `pixels` (up when negative), smoothly.
    void scrollByPixels(double pixels);
    // Where it is scrolled to, in pixels from the top (G-13: the other side of a comparison
    // follows it exactly).
    double scrollPosition() const;
    void setScrollPosition(double pixels);

signals:
    // Scrolled by pixels within a line (Scintilla's updateUi says when a line goes by).
    void smoothScrolled();

private:
    // SS-01: Scintilla scrolls by whole lines. The rest of a line is done by moving the
    // viewport up, one line taller than the editor (the scroll area clips it): what is under
    // the mouse, the margins and the widgets on the text stay where they are.
    double lineHeight() const;
    void applyScrollOffset();
    // Back to whole lines (the first line at the top); `snap`: to the nearer of the two.
    void endSmoothScroll(bool snap);
    bool smooth_ = false;
    double offset_ = 0;        // pixels of the first line above the top, 0 to a line
    sptr_t smoothFirst_ = 0;   // the first line, as this scrolling left it
    sptr_t smoothCaret_ = -1;  // where the caret was then: only its moving brings it into view
    double wheelPending_ = 0;  // SS-02: what a mouse wheel's notches have still to scroll
    QTimer* wheelTimer_ = nullptr;

    bool changeMargin_ = false;
    bool pullCommentMargin_ = false;
    void definePullCommentMarkers();
    QPointer<QWidget> scrollMarks_;  // DG-06 (a child of the scroll bar, which may go first)
    void applyDefaults();
    void applyDocumentSettings();
    void applyStyles();
    void autoIndentNewLines();
    void outdentClosingBracket();

    // JS-01: the lines about to be shown that the JSON lexer has not coloured yet; the fold
    // levels it has not set yet, a few at a time in the background, or all of them before
    // folding.
    void colourShown();
    // The text on screen, with `moreLines` lines around it; of a long line, only as far as
    // it is shown, `margin` characters around it.
    std::pair<sptr_t, sptr_t> shownText(sptr_t moreLines, sptr_t margin) const;
    void foldInBackground();
    void foldPending();
    bool foldStep(int operation);
    QTimer* foldTimer_ = nullptr;
    bool bracketsPending_ = false;  // the JSON lexer's scan had not got to the lines shown

    Language language_ = LanguageRegistry::plainText();
    bool lazyLexer_ = false;  // JS-01: the document's lexer colours what is shown (JSON)
    plumacode::Theme theme_;
    // The font size given to Scintilla: the setting, or for a pixel font its sharp size near it
    // (see PixelFonts.h), less the zoom that Scintilla adds.
    double baseFontSize() const;
    static constexpr int kMaxPixelFontMultiple = 8;

    QString fontFamily_;
    double fontSize_ = 13;
    bool autoClose_ = true;
    bool math_ = true;
    plumacode::math::Decimal mathDecimal_ = plumacode::math::Decimal::Point;
    bool writeMathResult();
    // E-31: the brackets open at every kBracketStep-th position (the first: none), as far as
    // the document has been read; cut back where it changes.
    bool bracketColours_ = true;
    static constexpr sptr_t kBracketStep = sptr_t(64) << 10;
    std::vector<std::string> bracketStates_;
    sptr_t bracketDocument_ = 0;
    plumacode::Settings::Display display_;
    // addNextOccurrence(): the selections it left, and whether they match whole words only.
    std::vector<std::pair<sptr_t, sptr_t>> occurrenceSelections_;
    bool occurrenceWholeWord_ = false;
};

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// GT-07: a file's changes as Tower shows them: a unified diff with the old and the new line
// numbers in the margin, each hunk under a header, removed and added lines on their colours, the
// words that changed within a line marked, and the file's language coloured. A read-only code
// editor (D-GT3), so selecting, copying and finding work as in any document. Binary files say
// so; images are shown before and after.
// GT-11, GT-12: what is staged and what is not, each under its title when a file has both;
// each hunk's header has buttons to stage, unstage or discard it, and with lines selected
// those act only on the lines (as Tower's "Stage Lines"). The same in the context menu.
// GT-35: "Two Columns" shows the old version at the left and the new at the right, lines
// aligned (blank where the other side has none), scrolling together.

#pragma once

#include <functional>

#include <QList>
#include <QWidget>

#include "core/GitParse.h"
#include "core/Theme.h"

class EditorView;
class QCheckBox;
class QLabel;
class QMenu;
class QStackedWidget;
class QToolButton;

class DiffView : public QWidget {
    Q_OBJECT

public:
    enum class Action { Stage, Unstage, Discard };
    // What the buttons may do with the file shown.
    struct Actions {
        bool stage = false;    // stage and unstage hunks and lines
        bool discard = false;  // discard them from the working copy
    };

    explicit DiffView(QWidget* parent = nullptr);

    void setAppearance(const plumacode::Theme& theme, const QString& fontFamily, double fontSize);

    // `diff` of the file `path` (from the repository's root); `truncated`: only its start.
    void showDiff(const QString& path, const QList<plumacode::gitparse::FileDiff>& diff, bool truncated);
    // GT-11: what of the file `path` is staged and what is not, with buttons for `actions`.
    void showChanges(const QString& path, const QList<plumacode::gitparse::FileDiff>& staged,
                     const QList<plumacode::gitparse::FileDiff>& unstaged, bool truncated, Actions actions);
    void showImages(const QString& path, const QImage& before, const QImage& after);
    // A note instead of a diff: nothing chosen, a binary file, an error.
    void showMessage(const QString& path, const QString& message);
    void clear();

    // Options the window reads the diff again with.
    int context() const { return context_; }
    bool ignoreWhitespace() const;
    void setOptions(int context, bool ignoreWhitespace);

    EditorView* editor() const { return editor_; }
    // GT-35: two columns or one.
    void setSideBySide(bool on);
    bool sideBySide() const;
    EditorView* leftEditor() const { return left_; }
    EditorView* rightEditor() const { return right_; }
    // What each line of the two columns is (tests): 'h' header, ' ' context, '-' removed (left),
    // '+' added (right), '.' blank to align.
    QByteArray leftKinds() const { return leftKinds_; }
    QByteArray rightKinds() const { return rightKinds_; }
    QString path() const { return path_; }
    // The line of the file (1-based, in its new version) a line of the view (0-based) is, or
    // is nearest to (a removed line: the line after it; a header: its hunk's first line).
    int fileLine(int viewLine) const;
    // The view's text, as shown (tests).
    QByteArray text() const;
    // What each line of the view is (tests): 'h' header, ' ' context, '+' added, '-' removed,
    // 'S' the title of the staged or not staged part.
    QByteArray kinds() const { return kinds_; }
    // GT-11: what `action` would do at the line `viewLine` (0-based): the selection's changed
    // lines if it has some in that hunk, otherwise the whole hunk. Emits actionRequested().
    void act(Action action, int viewLine);
    // The buttons of the hunks on screen (tests).
    QList<QToolButton*> hunkButtons() const;

    // GH-07: what a line of the view is: its kind (see kinds()) and its numbers in the old and
    // the new version (0: not in that one).
    struct LineInfo {
        char kind = 0;
        int oldLine = 0;
        int newLine = 0;
    };
    LineInfo lineInfo(int viewLine) const;
    // The first and the last line of the view selected (the caret's line when nothing is).
    std::pair<int, int> selectedLines() const;
    // The line of the view that shows line `line` of the new version (`newVersion`) or of the
    // old one; -1 if none does.
    int viewLineOf(bool newVersion, int line) const;
    // GH-07: notes in boxes under lines of the view (a pull request's comments on them); they go
    // when another diff is shown.
    void setNotes(const QList<std::pair<int, QString>>& notes);
    // GH-07: what the window adds to the context menu at a line of the view.
    std::function<void(QMenu* menu, int viewLine)> menuHook;

signals:
    void optionsChanged();
    // Open the file in the editor, at `line` (1-based, 0: its start).
    void openRequested(const QString& path, int line);
    // GT-11, GT-12: `parts` of `diff` (one of the staged or not staged diffs shown) to stage,
    // unstage or discard.
    void actionRequested(DiffView::Action action, const plumacode::gitparse::FileDiff& diff,
                         const QList<plumacode::gitparse::PatchPart>& parts);

private:
    void updateHeader();
    // GT-35: the two columns from sections_.
    void renderSides();
    void placeButtons();
    void contextMenu(const QPoint& pos);
    // Where a line of the view comes from.
    struct Where {
        int section = -1;  // 0 staged, 1 not staged; -1 a title or a note
        int file = -1;     // in that section's diffs
        int hunk = -1;
        int line = -1;     // in the hunk's lines; -1 its header
    };
    // The parts `action` takes at `viewLine` (see act()); `lines`: the selection was used.
    QList<plumacode::gitparse::PatchPart> partsAt(int viewLine, bool* lines) const;

    QLabel* title_ = nullptr;
    QToolButton* less_ = nullptr;
    QToolButton* more_ = nullptr;
    QCheckBox* whitespace_ = nullptr;
    QToolButton* open_ = nullptr;
    QToolButton* split_ = nullptr;
    QWidget* sides_ = nullptr;
    EditorView* left_ = nullptr;
    EditorView* right_ = nullptr;
    QByteArray leftKinds_;
    QByteArray rightKinds_;
    QList<int> sideLines_;  // per row of the two columns: the line of the file (new version)
    bool truncated_ = false;
    bool syncing_ = false;
    QStackedWidget* stack_ = nullptr;
    EditorView* editor_ = nullptr;
    QLabel* message_ = nullptr;
    QWidget* images_ = nullptr;
    QWidget* imagesPage_ = nullptr;
    QLabel* before_ = nullptr;
    QLabel* after_ = nullptr;
    QString path_;
    int context_ = 3;
    QByteArray kinds_;
    QList<int> fileLines_;  // per line of the view, see fileLine()
    QList<int> oldLines_;   // per line of the view: its number in the old version, or 0
    QList<int> newLines_;   // and in the new one
    QList<Where> where_;    // per line of the view
    QList<plumacode::gitparse::FileDiff> sections_[2];
    Actions actions_;
    QList<QWidget*> buttonBars_;  // reused as the view scrolls
    QString buttonStyle_;         // in the editor's colours, not the system's
    plumacode::Theme theme_;
};

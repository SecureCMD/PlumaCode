// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// JS-05: a text view for files too large for the code editor (more than the memory, or lines
// of hundreds of MB). The file is not loaded: its bytes are read as they are shown (ByteBuffer,
// the hex editor's), and only the rows on screen are laid out, so it opens at once and typing
// takes the same time anywhere, whatever the size or the length of the line.
//
// Lines always wrap at the width of the view. The vertical scroll bar goes by bytes. Rows are
// laid out from the start of their line or, inside a line longer than kAnchor, from the last
// multiple of kAnchor: a row always starts at a multiple of kAnchor that has no line end in the
// kAnchor bytes before it, so the rows are the same wherever the layout starts.
//
// Colours come from the language's lexer, from the start of each line shown (or that multiple
// of kAnchor; in JSON, inside a string there if the line count says so). The line numbers come
// from the line count, done on another thread; until it is done, only those already known.

#pragma once

#include <QAbstractScrollArea>
#include <QByteArray>
#include <QPointer>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

#include "core/ByteBuffer.h"
#include "core/LanguageRegistry.h"
#include "core/LineIndex.h"
#include "core/Theme.h"

class QLineEdit;
class QToolButton;

class LargeTextView : public QAbstractScrollArea {
    Q_OBJECT

public:
    static constexpr qint64 kAnchor = plumacode::LineIndex::kAnchor;

    explicit LargeTextView(QWidget* parent = nullptr);
    ~LargeTextView() override;

    // Opens `path`, read as it is shown, and starts counting its lines.
    bool open(const QString& path, QString* error = nullptr);
    // Text held in memory (the result of minifying, say), to be saved as `path` (may be empty).
    void openBytes(const QByteArray& bytes, const QString& path);
    // Undo with nothing left to undo here: what was before this view (the code editor's text).
    void setUndoBefore(std::function<void()> undoBefore) { undoBefore_ = std::move(undoBefore); }
    bool canUndo() const;
    // Lets go of the file: empty.
    void close();
    // Writes the text to `path` a block at a time (ByteBuffer::saveTo): the undo history
    // starts again when it is the file opened.
    bool save(const QString& path, QString* error = nullptr, const std::function<bool(qint64)>& progress = {});
    QString path() const { return path_; }
    plumacode::ByteBuffer& buffer() { return *buffer_; }
    const plumacode::LineIndex& lineIndex() const { return *lines_; }

    void setLanguage(const Language& language);
    const Language& language() const { return language_; }
    void setAppearance(const plumacode::Theme& theme, const QString& fontFamily, double fontSize, int zoom);
    void setTabWidth(int columns);
    void setIndentUnit(const QByteArray& unit) { indent_ = unit; }
    void setReadOnly(bool readOnly);
    bool isReadOnly() const { return readOnly_; }
    bool isModified() const { return buffer_->isModified(); }
    void markSaved();
    // "\n", or "\r\n" if the first line of the file ends so.
    QByteArray lineEnding() const { return lineEnding_; }

    // The caret and the other end of the selection, as byte positions.
    qint64 caret() const { return caret_; }
    qint64 anchor() const { return anchor_; }
    void setSelection(qint64 anchor, qint64 caret);
    QByteArray selectedText() const;
    // The first byte of the top row.
    qint64 top() const { return top_; }
    // Shows the row with `position` at the top.
    void scrollTo(qint64 position);

    void undo();
    void redo();
    void cut();
    void copy();
    void paste();
    void selectAll();
    // Replaces the selection, as typed text when `typing` (one undo step with what follows).
    void insertText(QByteArrayView utf8, bool typing = false);

    // The next (or previous) `text` from the selection, round the end; selects it.
    bool find(const QByteArray& text, bool forward = true, bool ignoreCase = true);
    void showFindBar();
    // Find Next / Previous: what the bar has, or the bar.
    void findAgain(bool forward);
    // The same bar, asking for a line number.
    void showGoToBar();
    // 1-based; false while the lines have not been counted that far, or past the last.
    bool goToLine(qint64 line);
    // 1-based, when known.
    std::optional<qint64> caretLine() const;
    std::optional<qint64> caretColumn() const;
    std::optional<qint64> lineCount() const;

    // The rows on screen, for tests: first byte, last byte shown, start of the next row.
    struct Row {
        qint64 start = 0;
        qint64 end = 0;
        qint64 next = 0;
        bool startsLine = false;
        bool anchored = false;  // starts at a multiple of kAnchor inside a long line
    };
    std::vector<Row> rowsShown();
    int columns() const { return columns_; }

signals:
    void modificationChanged();
    void contentChanged();
    void caretMoved();
    void linesCounted();

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void inputMethodEvent(QInputMethodEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    void timerEvent(QTimerEvent* event) override;
    bool focusNextPrevChild(bool) override { return false; }  // Tab is typed

public:
    // SS-03: by pixels with a trackpad (as the editor, SS-01).
    void setSmoothScrolling(bool on);
    double scrollOffset() const { return offset_; }  // tests
    void scrollByPixels(double pixels);

private:
    void applyScrollOffset();
    void endSmoothScroll();
    bool smoothScrolling_ = true;
    double offset_ = 0;  // pixels of the top row above the top

    // Where a layout can start: a line start, or a multiple of kAnchor inside a long line.
    struct Origin {
        qint64 position = 0;
        bool lineStart = true;
    };
    Origin originFor(qint64 position) const;
    // The rows from `origin` until one starts at or after `until`, and `more` rows after.
    std::vector<Row> layout(Origin origin, qint64 until, int more) const;
    Row rowContaining(qint64 position) const;
    std::optional<Row> rowAbove(const Row& row) const;
    std::optional<Row> rowBelow(const Row& row) const;
    // The position in `row` nearest column `column`.
    qint64 positionAtColumn(const Row& row, double column) const;
    double columnOf(const Row& row, qint64 position) const;
    qint64 positionAt(QPoint point);

    qint64 nextCharacter(qint64 position) const;
    qint64 previousCharacter(qint64 position) const;
    qint64 wordEdge(qint64 position, bool forward) const;
    void moveCaret(qint64 position, bool extend, bool keepColumn = false);
    void ensureCaretVisible();
    void replace(qint64 from, qint64 to, QByteArrayView with, int merge = 0);
    void afterChange(qint64 caret);
    void updateScrollBar();
    void scrolledByBar(int value);
    int visibleRows() const;
    int gutterWidth() const;
    void restartBlink();
    void startCount();
    // JSON: whether `position`, inside a long line, is in a string (as far as the line count
    // knows; false if not).
    bool inJsonString(qint64 position) const;

    std::unique_ptr<plumacode::ByteBuffer> buffer_;
    std::unique_ptr<plumacode::LineIndex> lines_;
    QString path_;
    QByteArray memory_;  // the original, when not read from a file
    std::function<void()> undoBefore_;
    Language language_ = LanguageRegistry::plainText();
    bool json_ = false;
    plumacode::Theme theme_;
    QFont font_;
    double charWidth_ = 8;
    int lineHeight_ = 16;
    int ascent_ = 12;
    int tabWidth_ = 4;
    QByteArray indent_ = "\t";
    QByteArray lineEnding_ = "\n";
    bool readOnly_ = false;

    qint64 top_ = 0;
    qint64 caret_ = 0;
    qint64 anchor_ = 0;
    double stickyColumn_ = -1;  // up and down keep the column the caret came from
    int columns_ = 80;          // the width rows wrap at
    qint64 scrollScale_ = 1;    // bytes per step of the scroll bar
    bool settingBar_ = false;
    bool caretShown_ = true;
    int blinkTimer_ = 0;
    int countTimer_ = 0;
    bool selecting_ = false;
    std::optional<qint64> knownLines_;

    QWidget* findBar_ = nullptr;
    QLineEdit* findField_ = nullptr;
    QToolButton* findCase_ = nullptr;
    bool goingTo_ = false;  // the bar asks for a line
    void openBar(bool goTo);
};

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// HX-01..HX-08: the hex editor's view, as hexedit and the hex editors after it. Each row shows
// where it starts in the file, its bytes in hexadecimal, and the same bytes as text (a dot for
// those that are not printable). The caret is on a byte, in one of the two columns: in the hex
// one, digits change it a half at a time; in the text one, typed characters replace bytes.
// Insert (or the Overwrite command) switches between writing over the bytes and inserting.
// Bytes typed or pasted since the file was opened are drawn in another colour.

#pragma once

#include <QAbstractScrollArea>
#include <QByteArray>
#include <QPointer>
#include <QTimer>

#include "core/ByteBuffer.h"
#include "core/HexTools.h"
#include "core/Theme.h"

class HexView : public QAbstractScrollArea {
    Q_OBJECT

public:
    enum class Pane { Hex, Text };
    // HX-18: how the bytes are shown.
    using Display = plumacode::hextools::Display;

    explicit HexView(QWidget* parent = nullptr);

    // The bytes shown; the caret goes to the start.
    void setBuffer(plumacode::ByteBuffer buffer);
    plumacode::ByteBuffer& buffer() { return buffer_; }
    const plumacode::ByteBuffer& buffer() const { return buffer_; }

    void setAppearance(const plumacode::Theme& theme, const QString& fontFamily, double fontSize, int zoom);
    // HX-01: bytes per row; 0 fits as many as the width allows, in eights.
    void setBytesPerRow(int bytes);
    int bytesPerRow() const { return perRow_; }
    void setDisplay(const Display& display);
    const Display& display() const { return display_; }

    void setReadOnly(bool readOnly);
    bool isReadOnly() const { return readOnly_; }
    // HX-05: writing over the bytes (true) or inserting them.
    bool overwriteMode() const { return overwrite_; }
    void setOverwriteMode(bool overwrite);

    qint64 caret() const { return caret_; }
    Pane pane() const { return pane_; }
    void setPane(Pane pane);
    // The selected bytes, [start, end); empty when nothing is selected.
    std::pair<qint64, qint64> selection() const;
    bool hasSelection() const { return anchor_ >= 0; }
    // Puts the caret on `offset` (selecting from `anchor`, when not -1) and scrolls to it.
    void setCaret(qint64 offset, qint64 anchor = -1);
    void select(qint64 start, qint64 end);

    // Edit commands (HX-06), as the Edit menu gives them.
    void undo();
    void redo();
    void cut();
    void copy();
    void paste();
    void selectAll();
    void deleteSelection();
    // HX-07: selects the next (or previous) match after the caret, wrapping around. False when
    // there is none.
    bool find(const QByteArray& pattern, bool forward, bool ignoreCase, const QByteArray& mask = {});
    // HX-19: the `length` bytes at each of `positions` become `bytes`, as one undo step.
    bool replaceAll(const std::vector<qint64>& positions, qint64 length, const QByteArray& bytes);
    // HX-11, HX-14: `remove` bytes at `start` become `bytes`, as one undo step, and are
    // selected (unless `select` is false: the caret stays). False when read-only.
    bool replaceRange(qint64 start, qint64 remove, const QByteArray& bytes, bool select = true);

    // The text for the clipboard: hex digits from the hex column ("4D 5A 90"), the bytes from
    // the text one. And what a pasted text gives: hex digits from the hex column when it is
    // only that, else its UTF-8 bytes.
    static QString hexText(QByteArrayView bytes);
    static std::optional<QByteArray> parseHex(const QString& text);

    // HX-12: compared with another view (nullptr: no longer, in both): the bytes that differ
    // from the other's at the same offset are tinted, and the two scroll together.
    void setPartner(HexView* other);
    HexView* partner() const { return partner_; }
    // The first offset at or after `from` (forward), or the last before it, where the two
    // differ (or only one has a byte); nullopt when there is none.
    std::optional<qint64> difference(qint64 from, bool forward) const;
    // Selects the next (or previous) run of different bytes after (before) the one at the
    // caret; false when there is none.
    bool goToDifference(bool forward);
    // How many bytes differ (those only one side has count too); nullopt when cancelled.
    qint64 differenceCount() const;

    // HX-25: the two aligned, so that bytes inserted or deleted do not make the rest differ: runs
    // equal, changed, only here or only there, tinted so; the two scroll together through them
    // and Next/Previous Change goes from run to run. alignWithPartner() reads both (they must be
    // all here, and no larger than alignLimit()) and gives the alignment to both; false when it
    // cannot (cancelled, too large): then they compare offset by offset.
    using Alignment = std::vector<plumacode::hextools::DiffRun>;
    bool alignWithPartner(const std::function<bool(qint64)>& progress = {});
    const Alignment* alignment() const { return alignment_.get(); }
    // Where `offset` here is in the partner, by the alignment (or the same offset).
    qint64 mapToPartner(qint64 offset) const;
    struct DiffSummary {
        qint64 changed = 0;
        qint64 deleted = 0;   // here only (when this is the first)
        qint64 inserted = 0;  // there only
    };
    DiffSummary diffSummary() const;
    static qint64 alignLimit();
    static void setAlignLimit(qint64 bytes);  // tests

    // HX-17: bookmarks, tinted in their colour; the note shows in a tooltip.
    const QList<plumacode::hextools::Bookmark>& bookmarks() const { return bookmarks_; }
    void setBookmarks(const QList<plumacode::hextools::Bookmark>& bookmarks);
    void addBookmark(const plumacode::hextools::Bookmark& bookmark);
    void removeBookmark(qsizetype index);
    void setBookmarkNote(qsizetype index, const QString& note);
    // The bookmark after (before) the caret, selected; false when there is none.
    bool goToBookmark(bool forward);

    // HX-16: ranges tinted lightly in a colour, under the bookmarks: the parts of a file's
    // structure. By start.
    struct Region {
        qint64 start = 0;
        qint64 length = 0;
        quint32 rgb = 0;
    };
    void setRegions(QList<Region> regions);
    const QList<Region>& regions() const { return regions_; }

    // HX-21: a file on a server, read as it is shown: `fetchAll(then)` reads the rest and calls
    // `then` once it is all here (the document gives it). Until then the view does not edit;
    // what has not come yet shows as "··".
    using FetchAll = std::function<void(std::function<void()> then)>;
    void setFetchAll(FetchAll fetchAll) { fetchAll_ = std::move(fetchAll); }
    // Calls `then` now if all the bytes are here, else once they are (reading the rest).
    void whenComplete(std::function<void()> then);
    // The document's calls: blocks came (repaint), or all of it.
    void bytesArrived();
    bool completeWith(QByteArray whole);

    // HX-22: what a screen reader hears where the caret is: the offset, the byte and its
    // character, or the selection. Said a moment after the caret stops, while it has the focus.
    QString describeCaret() const;

    // HX-34: a character table for the text column (and typing, copying and finding text there)
    // in place of the display's encoding; nullptr: none. `path` is where it was read from.
    void setCharTable(std::shared_ptr<const plumacode::hextools::CharTable> table, const QString& path = {});
    const plumacode::hextools::CharTable* charTable() const { return table_.get(); }
    QString charTablePath() const { return tablePath_; }
    // Text as the text column's bytes (nullopt: a character it has none for), and back.
    std::optional<QByteArray> encodeText(const QString& text) const;
    QString decodeText(QByteArrayView bytes) const;

    // HX-26: where the file's first byte is in memory (a firmware's load address); the offsets'
    // column, the lists and Go to use addresses. 0: none.
    void setBaseAddress(quint64 base);
    quint64 baseAddress() const { return base_; }
    // The `width`-byte unsigned value at `offset`; nullopt when there are not that many bytes.
    std::optional<quint64> pointerAt(qint64 offset, int width, bool bigEndian) const;
    // Puts the caret on `offset` remembering where it was, for back() and forward().
    void jumpTo(qint64 offset);
    bool back();
    bool forward();
    bool canGoBack() const { return !backStack_.isEmpty(); }
    bool canGoForward() const { return !forwardStack_.isEmpty(); }

    // The offset as the offsets' column writes it (HX-18: in hex or decimal; HX-26: plus the
    // base address).
    QString offsetText(qint64 offset) const;
    // Where a byte is drawn (tests, What Is This?).
    QRect byteRect(qint64 offset, Pane pane) const;
    QSize sizeHint() const override;

signals:
    void caretMoved();
    void contentChanged();
    void modifiedChanged();
    void overwriteModeChanged();
    void bookmarksChanged();
    // The base address or the display changed: offsets are written otherwise.
    void offsetsChanged();
    // setBuffer(): other bytes altogether.
    void bufferReset();
    // HX-21: more of a file on a server came; all of it.
    void bytesReceived();
    void bufferCompleted();

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void inputMethodEvent(QInputMethodEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    bool focusNextPrevChild(bool next) override;
    bool viewportEvent(QEvent* event) override;
    void scrollContentsBy(int dx, int dy) override;
    void wheelEvent(QWheelEvent* event) override;

public:
    // SS-03: a trackpad scrolls by pixels (as the editor and the large file view do); off, by rows.
    void setSmoothScrolling(bool on);
    // Pixels of the first row scrolled out of view, at the top.
    double scrollOffset() const { return offset_; }
    void scrollByPixels(double pixels);

private:
    void applyScrollOffset();
    void endSmoothScroll();
    bool smoothScrolling_ = true;
    double offset_ = 0;
    bool settingSmooth_ = false;

    struct Layout {
        int digits = 8;  // of the offsets
        int charWidth = 1;
        int lineHeight = 1;
        int ascent = 0;
        int offsetX = 0;
        int hexX = 0;
        int textX = 0;
        int width = 0;
    };
    void relayout();
    int perRow() const;
    qint64 rows() const;
    qint64 firstRow() const;
    int visibleRows() const;
    int hexColumnX(int column) const;
    // Characters from the hex column's start to the byte at `column`, and the column's width.
    int hexColumnChars(int column) const;
    int hexWidthChars(int bytes) const;
    int digitsPerByte() const { return display_.binary ? 8 : 2; }
    // What the text column shows at `offset` (HX-18).
    plumacode::hextools::TextCell textCell(qint64 offset) const;
    // The byte under `point`, and in which pane; nullopt outside them.
    std::optional<std::pair<qint64, Pane>> hitTest(QPoint point) const;
    void moveCaret(qint64 offset, bool extend);
    void ensureVisible();
    void edited(qint64 caret);
    void typeHexDigit(int digit);
    void typeBytes(const QByteArray& bytes);
    void typeText(const QString& text);
    bool editable() const;
    bool readyToEdit();
    void updateScrollBar();

    void setAlignment(std::shared_ptr<const Alignment> alignment, bool first);
    // The run with `offset` here (or the first after it); runs_.size() past the end.
    size_t runAt(qint64 offset) const;
    qint64 runStart(const plumacode::hextools::DiffRun& r) const { return first_ ? r.aStart : r.bStart; }
    qint64 runLength(const plumacode::hextools::DiffRun& r) const { return first_ ? r.aLength : r.bLength; }
    void followPartnerScroll(int value);
    void realign();

    // From `from` in either direction, the first offset whose bytes differ (`different`) or are
    // equal in the two views.
    std::optional<qint64> scan(qint64 from, bool forward, bool different) const;

    plumacode::ByteBuffer buffer_;
    QPointer<HexView> partner_;
    QTimer announce_;
    FetchAll fetchAll_;
    QList<plumacode::hextools::Bookmark> bookmarks_;  // by start
    QList<Region> regions_;                           // by start
    QList<QMetaObject::Connection> partnerConnections_;
    std::shared_ptr<const Alignment> alignment_;
    bool first_ = true;     // the first (left) of the two aligned
    int lastRun_ = -1;      // Next/Previous Change: the run gone to, while the caret stays there
    qint64 lastRunCaret_ = -1;
    bool syncing_ = false;
    QTimer realign_;
    QMetaObject::Connection alignConnection_;
    Layout layout_;
    QFont font_;
    plumacode::Theme theme_;
    int requestedPerRow_ = 16;
    Display display_;
    int perRow_ = 16;
    quint64 base_ = 0;
    std::shared_ptr<const plumacode::hextools::CharTable> table_;
    QString tablePath_;
    QList<qint64> backStack_;
    QList<qint64> forwardStack_;
    qint64 caret_ = 0;
    qint64 anchor_ = -1;
    int nibble_ = 0;  // the digit of the byte the caret is on: 1, the low half (in binary, 0..7 the bit from the top)
    Pane pane_ = Pane::Hex;
    bool overwrite_ = true;
    bool readOnly_ = false;
    bool wasModified_ = false;
    bool dragging_ = false;
};

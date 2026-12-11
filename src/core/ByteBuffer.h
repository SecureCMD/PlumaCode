// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// HX-03: the bytes of a document in the hex editor, with its edits and their undo history.
//
// A piece table: the bytes are pieces of the original (the file as it was opened) and of an
// append-only buffer with what was typed or pasted. Editing never copies the original, so a
// file of gigabytes opens at once and an edit takes the same time anywhere in it. Large files
// are not read whole: their blocks are read when shown, and a few are kept (no memory mapping,
// which a program truncating the file would turn into a crash).
//
// Undo keeps the list of pieces as it was before each step; typing in a row merges into one
// step.

#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QString>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace plumacode {

class ByteBuffer {
public:
    ByteBuffer();
    explicit ByteBuffer(QByteArray bytes);
    ~ByteBuffer();
    ByteBuffer(ByteBuffer&&) noexcept;
    ByteBuffer& operator=(ByteBuffer&&) noexcept;

    // The file at `path`; files over `readWholeLimit` bytes are read as they are shown.
    static std::optional<ByteBuffer> fromFile(const QString& path, QString* error = nullptr, qint64 readWholeLimit = 64 << 20);
    // The original is read from its file only as shown: reads it all now (and lets go of the
    // file), as before overwriting that file. False if it cannot be read.
    bool detachFromFile(QString* error = nullptr);
    bool isFileBacked() const;

    // HX-21: a file on a server, read a block at a time as it is shown. `fetch(offset, length,
    // deliver)` is asked once for each block that is needed (and again if it was let go of);
    // `deliver` takes its bytes when they come, from any later moment. Until then the block's
    // bytes read as zeros and isAvailable() is false for them. `first` are the bytes from 0
    // already there.
    using Deliver = std::function<void(QByteArray bytes)>;
    using Fetch = std::function<void(qint64 offset, qint64 length, Deliver deliver)>;
    static ByteBuffer fromServer(qint64 size, QByteArray first, Fetch fetch);
    static constexpr qint64 kServerBlock = 64 * 1024;
    // Whether the bytes of [position, position + length) are here (typed ones always are).
    bool isAvailable(qint64 position, qint64 length = 1) const;
    // Whether all the original is here (always, but for a file on a server not read whole).
    bool isComplete() const;
    // The whole original, read at last: it is kept and nothing more is fetched. False when it is
    // not as long as the file was.
    bool completeWith(QByteArray whole);

    qint64 size() const { return size_; }
    bool isEmpty() const { return size_ == 0; }
    uchar at(qint64 position) const;
    // `length` bytes from `position` (fewer at the end).
    QByteArray read(qint64 position, qint64 length) const;
    QByteArray bytes() const { return read(0, size_); }
    // Whether the byte at `position` was typed or pasted since the bytes were opened or last
    // saved (HX-36).
    bool isEdited(qint64 position) const;

    // HX-33: the bytes as they were opened, before any edit, and the current bytes as runs of
    // them (`added` false: from the original at `start`) or of bytes typed since (`added`).
    qint64 originalSize() const;
    // The file the original is read from (absolute), or empty when it is in memory.
    QString originalPath() const;
    QByteArray readOriginal(qint64 position, qint64 length) const;
    struct Span {
        bool added = false;
        qint64 start = 0;
        qint64 length = 0;
    };
    std::vector<Span> spans() const;

    // One step of the history: at `position`, `removed` bytes became `inserted` bytes.
    struct Step {
        qint64 position = 0;
        qint64 removed = 0;
        qint64 inserted = 0;
    };
    // Replaces `remove` bytes at `position` with `insert`. Steps with the same nonzero
    // `merge` key, each starting where the last ended, are undone together (typing).
    void replace(qint64 position, qint64 remove, QByteArrayView insert, int merge = 0);
    void insert(qint64 position, QByteArrayView bytes, int merge = 0) { replace(position, 0, bytes, merge); }
    void remove(qint64 position, qint64 length) { replace(position, length, {}); }
    // Writes over the bytes at `position`, growing the buffer past its end.
    void overwrite(qint64 position, QByteArrayView bytes, int merge = 0);
    // HX-19: the `length` bytes at each of `positions` (ascending, not overlapping) become
    // `with`, as one undo step.
    void replaceAll(const std::vector<qint64>& positions, qint64 length, QByteArrayView with);
    // Ends the step being typed: the next edit starts a new one.
    void closeStep() { mergeKey_ = 0; }

    bool canUndo() const { return !undo_.empty(); }
    bool canRedo() const { return !redo_.empty(); }
    // The step undone or redone, as it is now (undo: `inserted` is what came back).
    std::optional<Step> undo();
    std::optional<Step> redo();

    // JS-05: writes the bytes to `path` a block at a time, without holding them all. When the
    // original is read from that file, it lets go of it before replacing it (Windows cannot
    // replace an open file) and reads the new one from then on: the undo history starts again
    // (its steps pointed into the old file). `progress(bytes written)` returning false cancels,
    // leaving the file as it was. On failure the buffer is as it was too.
    bool saveTo(const QString& path, QString* error = nullptr, const std::function<bool(qint64)>& progress = {});

    // Changes since markSaved() (or since it was made).
    bool isModified() const { return depth_ != savedDepth_; }
    void markSaved();
    // Grows on every change; views compare it to know whether to repaint.
    quint64 version() const { return version_; }

    // HX-07: the first match of `pattern` at or after `from` (forward), or the last one that
    // starts before `from` (backward). `ignoreCase` folds ASCII letters only. HX-19: with a
    // `mask` (as long as the pattern), only the bits set in it are compared ("4D ?? 90").
    std::optional<qint64> find(QByteArrayView pattern, qint64 from, bool forward = true, bool ignoreCase = false,
                               QByteArrayView mask = {}) const;

private:
    struct Source;
    struct Piece {
        bool added = false;  // from added_, else from the original
        qint64 start = 0;
        qint64 length = 0;
    };
    struct Entry {
        // QA-03: only the bytes the step took out (undo) or put in (redo), not every piece:
        // a copy of them all per step made the history grow with edits times pieces.
        std::vector<Piece> pieces;
        Step step;
    };

    void setPieces(std::vector<Piece> pieces);
    // The pieces with `remove` bytes at `position` replaced by `insert`, without history.
    std::vector<Piece> spliced(const std::vector<Piece>& pieces, qint64 position, qint64 remove, QByteArrayView insert);
    void pushStep(const Step& step, std::vector<Piece> removed);
    // The pieces of the `length` bytes at `position`.
    std::vector<Piece> slice(qint64 position, qint64 length) const;
    // The pieces with the `remove` bytes at `position` replaced by `with`.
    std::vector<Piece> splicedWith(qint64 position, qint64 remove, const std::vector<Piece>& with) const;
    // The piece with `position` and where it starts.
    std::pair<qsizetype, qint64> locate(qint64 position) const;
    void copyFrom(const Piece& piece, qint64 offset, qint64 length, char* out) const;

    std::shared_ptr<Source> original_;
    QByteArray added_;
    std::vector<Piece> pieces_;
    std::vector<qint64> ends_;  // where each piece ends, for locate()
    qint64 size_ = 0;
    std::vector<Entry> undo_;
    std::vector<Entry> redo_;
    int mergeKey_ = 0;
    // Each state of the bytes has a number; the saved one is kept to tell isModified().
    qint64 depth_ = 0;
    qint64 savedDepth_ = 0;
    qsizetype savedAdded_ = 0;  // added_'s size at markSaved(): what was typed before is saved
    qint64 nextDepth_ = 0;
    std::vector<qint64> undoDepths_;  // the state each undo_ entry goes back to
    std::vector<qint64> redoDepths_;
    quint64 version_ = 0;
};

}  // namespace plumacode

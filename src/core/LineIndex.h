// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// JS-05: the lines of a ByteBuffer too large to read whole. The line ends ('\n') of its
// original file are counted on another thread, a block at a time, from a file of its own (the
// buffer is not safe across threads); with those of the bytes typed since, they give the line of
// a position and the position of a line, as far as the count has got.
//
// For JSON the same pass notes whether each kAnchor-th position of the original is inside a
// string, so that a long line can be coloured from there.

#pragma once

#include <QByteArray>
#include <QString>

#include "core/ByteBuffer.h"

#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <thread>
#include <vector>

namespace plumacode {

class ByteBuffer;

class LineIndex {
public:
    static constexpr qint64 kBlock = qint64(1) << 20;
    static constexpr qint64 kAnchor = qint64(64) << 10;

    // `buffer` outlives the index.
    explicit LineIndex(const ByteBuffer& buffer);
    ~LineIndex();
    LineIndex(const LineIndex&) = delete;
    LineIndex& operator=(const LineIndex&) = delete;

    // Starts counting the line ends of the buffer's original, read from `path` (`size` bytes).
    void count(const QString& path, qint64 size, bool json);
    // The same for an original held in memory (`bytes`, shared with the buffer: never changed).
    void count(const QByteArray& bytes, bool json);
    bool isComplete() const;
    double progress() const;  // 0..1

    // The 0-based line of `position`; nullopt while the count has not got there.
    std::optional<qint64> lineOf(qint64 position) const;
    // Where 0-based `line` starts; nullopt past the last line or while the count has not got
    // there.
    std::optional<qint64> startOf(qint64 line) const;
    // JSON: whether `position` of the original, a multiple of kAnchor, is inside a string;
    // nullopt if not known (yet).
    std::optional<bool> inString(qint64 originalPosition) const;

private:
    struct Shared;
    // Starts the thread: `read(block, data)` fills `data` with that block, its length or <= 0.
    void start(qint64 size, bool json, std::function<qint64(qint64 block, char* data)> read);
    std::optional<qint64> originalNewlines(qint64 from, qint64 to) const;
    bool blocksCounted(qint64 upTo) const;
    // QA-04: the buffer's runs and the line ends in each, kept while the buffer does not change
    // (a repaint asks lineOf() and startOf() several times; each read up to 2 MB per run).
    const std::vector<ByteBuffer::Span>& spans() const;
    std::optional<qint64> spanNewlines(size_t span, qint64 position) const;

    const ByteBuffer& buffer_;
    std::shared_ptr<Shared> shared_;
    std::thread thread_;
    mutable std::vector<qint64> prefix_;  // the line ends before each counted block
    mutable quint64 spansVersion_ = ~quint64(0);
    mutable std::vector<ByteBuffer::Span> spans_;
    mutable std::vector<qint64> spanLines_;  // -1: not known yet
};

}  // namespace plumacode

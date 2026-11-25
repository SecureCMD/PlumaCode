// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "core/ByteBuffer.h"

#include <QFile>

#include <algorithm>
#include <cstring>
#include <list>

namespace plumacode {

namespace {

constexpr qint64 kBlock = 64 * 1024;  // what is read of a large file at a time
constexpr int kBlocksKept = 64;       // 4 MiB
constexpr qint64 kSearchChunk = 1 << 20;

char fold(char c) {
    return c >= 'A' && c <= 'Z' ? char(c + 32) : c;
}

}  // namespace

// The original bytes: in memory, or read from the file a block at a time.
struct ByteBuffer::Source {
    QByteArray bytes;
    std::unique_ptr<QFile> file;
    qint64 size = 0;
    // The blocks read last, most recent first.
    mutable std::list<std::pair<qint64, QByteArray>> blocks;

    const QByteArray& block(qint64 index) const {
        for (auto it = blocks.begin(); it != blocks.end(); ++it) {
            if (it->first != index) continue;
            blocks.splice(blocks.begin(), blocks, it);
            return blocks.front().second;
        }
        QByteArray data;
        if (file && file->seek(index * kBlock)) data = file->read(kBlock);
        // A file shortened by another program meanwhile reads as zeros: it is reloaded when
        // its change is noticed (F-05).
        const qint64 expected = std::min(kBlock, size - index * kBlock);
        if (data.size() < expected) data.append(expected - data.size(), '\0');
        blocks.emplace_front(index, std::move(data));
        if (blocks.size() > kBlocksKept) blocks.pop_back();
        return blocks.front().second;
    }

    void copy(qint64 offset, qint64 length, char* out) const {
        if (!file) {
            std::memcpy(out, bytes.constData() + offset, size_t(length));
            return;
        }
        while (length > 0) {
            const QByteArray& b = block(offset / kBlock);
            const qint64 within = offset % kBlock;
            const qint64 n = std::min(length, qint64(b.size()) - within);
            std::memcpy(out, b.constData() + within, size_t(n));
            out += n;
            offset += n;
            length -= n;
        }
    }
};

ByteBuffer::ByteBuffer() : ByteBuffer(QByteArray()) {}

ByteBuffer::ByteBuffer(QByteArray bytes) : original_(std::make_shared<Source>()) {
    original_->size = bytes.size();
    original_->bytes = std::move(bytes);
    std::vector<Piece> pieces;
    if (original_->size > 0) pieces.push_back({false, 0, original_->size});
    setPieces(std::move(pieces));
}

ByteBuffer::~ByteBuffer() = default;
ByteBuffer::ByteBuffer(ByteBuffer&&) noexcept = default;
ByteBuffer& ByteBuffer::operator=(ByteBuffer&&) noexcept = default;

std::optional<ByteBuffer> ByteBuffer::fromFile(const QString& path, QString* error, qint64 readWholeLimit) {
    auto file = std::make_unique<QFile>(path);
    if (!file->open(QIODevice::ReadOnly)) {
        if (error) *error = file->errorString();
        return std::nullopt;
    }
    if (file->size() <= readWholeLimit) {
        QByteArray bytes = file->readAll();
        if (file->error() != QFileDevice::NoError) {
            if (error) *error = file->errorString();
            return std::nullopt;
        }
        return ByteBuffer(std::move(bytes));
    }
    ByteBuffer buffer;
    buffer.original_->size = file->size();
    buffer.original_->file = std::move(file);
    buffer.setPieces({{false, 0, buffer.original_->size}});
    return buffer;
}

bool ByteBuffer::isFileBacked() const {
    return original_->file != nullptr;
}

bool ByteBuffer::detachFromFile(QString* error) {
    Source& s = *original_;
    if (!s.file) return true;
    if (!s.file->seek(0)) {
        if (error) *error = s.file->errorString();
        return false;
    }
    QByteArray all = s.file->readAll();
    if (all.size() != s.size) {
        if (error) *error = s.file->error() != QFileDevice::NoError ? s.file->errorString() : QStringLiteral("The file changed.");
        return false;
    }
    s.bytes = std::move(all);
    s.file.reset();
    s.blocks.clear();
    return true;
}

void ByteBuffer::setPieces(std::vector<Piece> pieces) {
    pieces_ = std::move(pieces);
    ends_.resize(pieces_.size());
    qint64 end = 0;
    for (size_t i = 0; i < pieces_.size(); ++i) {
        end += pieces_[i].length;
        ends_[i] = end;
    }
    size_ = end;
    ++version_;
}

std::pair<qsizetype, qint64> ByteBuffer::locate(qint64 position) const {
    const auto it = std::upper_bound(ends_.begin(), ends_.end(), position);
    const qsizetype index = it - ends_.begin();
    return {index, index == 0 ? 0 : ends_[size_t(index - 1)]};
}

void ByteBuffer::copyFrom(const Piece& piece, qint64 offset, qint64 length, char* out) const {
    if (piece.added) std::memcpy(out, added_.constData() + piece.start + offset, size_t(length));
    else original_->copy(piece.start + offset, length, out);
}

uchar ByteBuffer::at(qint64 position) const {
    if (position < 0 || position >= size_) return 0;
    const auto [index, start] = locate(position);
    char c = 0;
    copyFrom(pieces_[size_t(index)], position - start, 1, &c);
    return uchar(c);
}

QByteArray ByteBuffer::read(qint64 position, qint64 length) const {
    position = std::clamp<qint64>(position, 0, size_);
    length = std::clamp<qint64>(length, 0, size_ - position);
    QByteArray out(qsizetype(length), Qt::Uninitialized);
    char* p = out.data();
    auto [index, start] = locate(position);
    qint64 offset = position - start;
    while (length > 0 && size_t(index) < pieces_.size()) {
        const Piece& piece = pieces_[size_t(index)];
        const qint64 n = std::min(length, piece.length - offset);
        copyFrom(piece, offset, n, p);
        p += n;
        length -= n;
        offset = 0;
        ++index;
    }
    return out;
}

bool ByteBuffer::isEdited(qint64 position) const {
    if (position < 0 || position >= size_) return false;
    return pieces_[size_t(locate(position).first)].added;
}

void ByteBuffer::replace(qint64 position, qint64 remove, QByteArrayView insert, int merge) {
    position = std::clamp<qint64>(position, 0, size_);
    remove = std::clamp<qint64>(remove, 0, size_ - position);
    if (remove == 0 && insert.isEmpty()) return;

    // Typing on: the same undo step, if it goes on where the last edit ended, or changes again
    // what it wrote (the second digit of a byte).
    bool merged = false;
    if (merge != 0 && merge == mergeKey_ && !undo_.empty() && redo_.empty()) {
        Step& last = undo_.back().step;
        const qint64 end = last.position + last.inserted;
        if (position == end) {
            last.removed += remove;
            last.inserted += insert.size();
            merged = true;
        } else if (position >= last.position && position + remove <= end) {
            last.inserted += insert.size() - remove;
            merged = true;
        }
    }
    if (!merged) {
        undo_.push_back({pieces_, {position, remove, qint64(insert.size())}});
        undoDepths_.push_back(depth_);
    }
    redo_.clear();
    redoDepths_.clear();
    mergeKey_ = merge;
    depth_ = ++nextDepth_;

    // The pieces before `position`, the new bytes, and those after the removed ones.
    std::vector<Piece> pieces;
    pieces.reserve(pieces_.size() + 2);
    qint64 at = 0;
    for (const Piece& piece : pieces_) {
        const qint64 end = at + piece.length;
        if (end <= position) {
            pieces.push_back(piece);
        } else if (at < position) {
            pieces.push_back({piece.added, piece.start, position - at});
        }
        at = end;
    }
    if (!insert.isEmpty()) {
        const qint64 start = added_.size();
        added_.append(insert.data(), insert.size());
        // Right after the last added bytes: the same piece grows (typing keeps pieces few).
        if (!pieces.empty() && pieces.back().added && pieces.back().start + pieces.back().length == start)
            pieces.back().length += insert.size();
        else
            pieces.push_back({true, start, qint64(insert.size())});
    }
    const qint64 resume = position + remove;
    at = 0;
    for (const Piece& piece : pieces_) {
        const qint64 end = at + piece.length;
        if (end > resume) {
            const qint64 skip = std::max<qint64>(0, resume - at);
            pieces.push_back({piece.added, piece.start + skip, piece.length - skip});
        }
        at = end;
    }
    setPieces(std::move(pieces));
}

void ByteBuffer::overwrite(qint64 position, QByteArrayView bytes, int merge) {
    replace(position, std::min<qint64>(bytes.size(), size_ - position), bytes, merge);
}

std::optional<ByteBuffer::Step> ByteBuffer::undo() {
    if (undo_.empty()) return std::nullopt;
    Entry entry = std::move(undo_.back());
    undo_.pop_back();
    redo_.push_back({pieces_, entry.step});
    redoDepths_.push_back(depth_);
    depth_ = undoDepths_.back();
    undoDepths_.pop_back();
    mergeKey_ = 0;
    setPieces(std::move(entry.pieces));
    const Step& s = redo_.back().step;
    return Step{s.position, s.inserted, s.removed};
}

std::optional<ByteBuffer::Step> ByteBuffer::redo() {
    if (redo_.empty()) return std::nullopt;
    Entry entry = std::move(redo_.back());
    redo_.pop_back();
    undo_.push_back({pieces_, entry.step});
    undoDepths_.push_back(depth_);
    depth_ = redoDepths_.back();
    redoDepths_.pop_back();
    mergeKey_ = 0;
    setPieces(std::move(entry.pieces));
    return entry.step;
}

void ByteBuffer::markSaved() {
    savedDepth_ = depth_;
    mergeKey_ = 0;  // typing after saving is a new step, so undoing it comes back to the saved bytes
}

std::optional<qint64> ByteBuffer::find(QByteArrayView pattern, qint64 from, bool forward, bool ignoreCase) const {
    const qint64 n = pattern.size();
    if (n == 0 || n > size_) return std::nullopt;
    QByteArray needle = pattern.toByteArray();
    if (ignoreCase) std::transform(needle.begin(), needle.end(), needle.begin(), fold);
    auto search = [&](QByteArray chunk, bool last) -> qsizetype {
        if (ignoreCase) std::transform(chunk.begin(), chunk.end(), chunk.begin(), fold);
        return last ? chunk.lastIndexOf(needle) : chunk.indexOf(needle);
    };
    if (forward) {
        // Chunks that overlap by the pattern's length less one, so no match is cut in two.
        for (qint64 start = std::max<qint64>(0, from); start + n <= size_; start += kSearchChunk) {
            const qsizetype i = search(read(start, kSearchChunk + n - 1), false);
            if (i >= 0) return start + i;
        }
        return std::nullopt;
    }
    // Matches that start before `from`.
    qint64 end = std::min(from - 1 + n, size_);  // the chunk ends here (exclusive)
    while (end - n >= 0) {
        const qint64 start = std::max<qint64>(0, end - kSearchChunk - n + 1);
        const qsizetype i = search(read(start, end - start), true);
        if (i >= 0) return start + i;
        if (start == 0) break;
        end = start + n - 1;
    }
    return std::nullopt;
}

}  // namespace plumacode

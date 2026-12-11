// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "core/ByteBuffer.h"

#include <QFile>
#include <QFileInfo>
#include <QSaveFile>

#include <algorithm>
#include <cstring>
#include <list>

namespace plumacode {

namespace {

constexpr qint64 kBlock = 64 * 1024;  // what is read of a large file at a time
constexpr int kBlocksKept = 64;       // 4 MiB
constexpr qint64 kSearchChunk = 1 << 20;
constexpr int kServerBlocksKept = 256;  // 16 MiB of a file on a server

char fold(char c) {
    return c >= 'A' && c <= 'Z' ? char(c + 32) : c;
}

}  // namespace

// The original bytes: in memory, or read from the file a block at a time.
struct ByteBuffer::Source : std::enable_shared_from_this<ByteBuffer::Source> {
    QByteArray bytes;
    std::unique_ptr<QFile> file;
    qint64 size = 0;
    // The blocks read last, most recent first.
    mutable std::list<std::pair<qint64, QByteArray>> blocks;
    // HX-21: on a server: how to ask for a block, and those asked for and not yet come.
    Fetch fetch;
    mutable std::vector<qint64> requested;

    bool remote() const { return bool(fetch); }

    const QByteArray* cached(qint64 index) const {
        for (auto it = blocks.begin(); it != blocks.end(); ++it) {
            if (it->first != index) continue;
            blocks.splice(blocks.begin(), blocks, it);
            return &blocks.front().second;
        }
        return nullptr;
    }

    void keep(qint64 index, QByteArray data, int kept) const {
        const qint64 expected = std::min(kBlock, size - index * kBlock);
        if (data.size() < expected) data.append(expected - data.size(), '\0');
        data.truncate(expected);
        blocks.emplace_front(index, std::move(data));
        if (blocks.size() > size_t(kept)) blocks.pop_back();
    }

    // HX-21: asked for once; until it comes, zeros.
    const QByteArray& serverBlock(qint64 index) const {
        if (const QByteArray* b = cached(index)) return *b;
        if (std::find(requested.begin(), requested.end(), index) == requested.end()) {
            requested.push_back(index);
            std::weak_ptr<const Source> self = weak_from_this();
            fetch(index * kBlock, std::min(kBlock, size - index * kBlock), [self, index](QByteArray data) {
                if (auto s = std::const_pointer_cast<Source>(self.lock())) s->arrived(index, std::move(data));
            });
        }
        static const QByteArray zeros(kBlock, '\0');
        return zeros;
    }

    void arrived(qint64 index, QByteArray data) {
        requested.erase(std::remove(requested.begin(), requested.end(), index), requested.end());
        if (!remote()) return;  // completed meanwhile
        for (auto it = blocks.begin(); it != blocks.end(); ++it)
            if (it->first == index) {
                blocks.erase(it);
                break;
            }
        keep(index, std::move(data), kServerBlocksKept);
    }

    bool available(qint64 offset, qint64 length) const {
        if (!remote() || length <= 0) return true;
        for (qint64 i = offset / kBlock; i <= (offset + length - 1) / kBlock; ++i) {
            bool found = false;
            for (const auto& [index, data] : blocks) found = found || index == i;
            if (!found) return false;
        }
        return true;
    }

    const QByteArray& block(qint64 index) const {
        if (remote()) return serverBlock(index);
        if (const QByteArray* b = cached(index)) return *b;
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
        if (!file && !remote()) {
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

ByteBuffer ByteBuffer::fromServer(qint64 size, QByteArray first, Fetch fetch) {
    ByteBuffer buffer;
    Source& s = *buffer.original_;
    s.size = std::max<qint64>(0, size);
    s.fetch = std::move(fetch);
    // The first blocks, already read.
    for (qint64 i = 0; i * kBlock < std::min<qint64>(first.size(), s.size); ++i)
        if (std::min((i + 1) * kBlock, s.size) <= first.size()) s.keep(i, first.mid(i * kBlock, kBlock), kServerBlocksKept);
    buffer.setPieces(s.size > 0 ? std::vector<Piece>{{false, 0, s.size}} : std::vector<Piece>{});
    return buffer;
}

bool ByteBuffer::isComplete() const {
    return !original_->remote();
}

bool ByteBuffer::isAvailable(qint64 position, qint64 length) const {
    if (!original_->remote()) return true;
    position = std::clamp<qint64>(position, 0, size_);
    length = std::clamp<qint64>(length, 0, size_ - position);
    if (length == 0) return true;
    auto [index, start] = locate(position);
    qint64 offset = position - start;
    while (length > 0 && size_t(index) < pieces_.size()) {
        const Piece& piece = pieces_[size_t(index)];
        const qint64 n = std::min(length, piece.length - offset);
        if (!piece.added && !original_->available(piece.start + offset, n)) return false;
        length -= n;
        offset = 0;
        ++index;
    }
    return true;
}

bool ByteBuffer::completeWith(QByteArray whole) {
    Source& s = *original_;
    if (!s.remote()) return true;
    if (whole.size() != s.size) return false;
    s.bytes = std::move(whole);
    s.fetch = {};
    s.blocks.clear();
    return true;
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

qint64 ByteBuffer::originalSize() const {
    return original_ ? original_->size : 0;
}

QString ByteBuffer::originalPath() const {
    return original_ && original_->file ? QFileInfo(original_->file->fileName()).absoluteFilePath() : QString();
}

QByteArray ByteBuffer::readOriginal(qint64 position, qint64 length) const {
    const qint64 size = originalSize();
    position = std::clamp<qint64>(position, 0, size);
    length = std::clamp<qint64>(length, 0, size - position);
    QByteArray out(length, Qt::Uninitialized);
    if (length > 0) original_->copy(position, length, out.data());
    return out;
}

std::vector<ByteBuffer::Span> ByteBuffer::spans() const {
    std::vector<Span> out;
    out.reserve(pieces_.size());
    for (const Piece& p : pieces_) out.push_back({p.added, p.start, p.length});
    return out;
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
    const auto [index, start] = locate(position);
    const Piece& piece = pieces_[size_t(index)];
    // HX-36: bytes typed before the last save are in the file now.
    return piece.added && piece.start + (position - start) >= savedAdded_;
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
            if (remove > 0) {
                std::vector<Piece>& taken = undo_.back().pieces;
                for (const Piece& piece : slice(position, remove)) {
                    if (!taken.empty() && taken.back().added == piece.added &&
                        taken.back().start + taken.back().length == piece.start)
                        taken.back().length += piece.length;
                    else
                        taken.push_back(piece);
                }
            }
            last.removed += remove;
            last.inserted += insert.size();
            merged = true;
        } else if (position >= last.position && position + remove <= end) {
            last.inserted += insert.size() - remove;
            merged = true;
        }
    }
    if (!merged) pushStep({position, remove, qint64(insert.size())}, slice(position, remove));
    redo_.clear();
    redoDepths_.clear();
    mergeKey_ = merge;
    depth_ = ++nextDepth_;
    setPieces(spliced(pieces_, position, remove, insert));
}

void ByteBuffer::pushStep(const Step& step, std::vector<Piece> removed) {
    undo_.push_back({std::move(removed), step});
    undoDepths_.push_back(depth_);
}

std::vector<ByteBuffer::Piece> ByteBuffer::slice(qint64 position, qint64 length) const {
    std::vector<Piece> out;
    if (length <= 0 || position >= size_) return out;
    auto [index, start] = locate(position);
    qint64 offset = position - start;
    while (length > 0 && size_t(index) < pieces_.size()) {
        const Piece& piece = pieces_[size_t(index)];
        const qint64 n = std::min(length, piece.length - offset);
        out.push_back({piece.added, piece.start + offset, n});
        length -= n;
        offset = 0;
        ++index;
    }
    return out;
}

std::vector<ByteBuffer::Piece> ByteBuffer::splicedWith(qint64 position, qint64 remove,
                                                       const std::vector<Piece>& with) const {
    std::vector<Piece> pieces;
    pieces.reserve(pieces_.size() + with.size() + 2);
    auto add = [&pieces](const Piece& piece) {  // joins runs that go on where the last one ends
        if (piece.length <= 0) return;
        if (!pieces.empty() && pieces.back().added == piece.added &&
            pieces.back().start + pieces.back().length == piece.start)
            pieces.back().length += piece.length;
        else
            pieces.push_back(piece);
    };
    const qint64 resume = position + remove;
    qint64 at = 0;
    size_t i = 0;
    for (; i < pieces_.size() && at < position; ++i) {
        const Piece& piece = pieces_[i];
        const qint64 end = at + piece.length;
        if (end <= position) {
            add(piece);
            at = end;
        } else {
            add({piece.added, piece.start, position - at});
            break;
        }
    }
    for (const Piece& piece : with) add(piece);
    at = 0;
    for (const Piece& piece : pieces_) {
        const qint64 end = at + piece.length;
        if (end > resume) {
            const qint64 skip = std::max<qint64>(0, resume - at);
            add({piece.added, piece.start + skip, piece.length - skip});
        }
        at = end;
    }
    return pieces;
}

void ByteBuffer::replaceAll(const std::vector<qint64>& positions, qint64 length, QByteArrayView with) {
    if (positions.empty() || (length == 0 && with.isEmpty())) return;
    const qint64 first = positions.front();
    const qint64 last = positions.back();
    if (first < 0 || last + length > size_) return;
    // One step over the whole range they cover.
    const qint64 removed = last + length - first;
    pushStep({first, removed, removed + qint64(positions.size()) * (with.size() - length)}, slice(first, removed));
    redo_.clear();
    redoDepths_.clear();
    mergeKey_ = 0;
    depth_ = ++nextDepth_;
    // In one pass over the pieces (a splice for each would be quadratic with many matches);
    // the new bytes are added once and every match points to them.
    const Piece inserted{true, qint64(added_.size()), qint64(with.size())};
    added_.append(with.data(), with.size());
    std::vector<Piece> pieces;
    pieces.reserve(pieces_.size() + 2 * positions.size() + 1);
    size_t index = 0;
    qint64 pieceStart = 0;
    qint64 cursor = 0;
    auto copyTo = [&](qint64 to) {  // the original pieces' bytes from `cursor` to `to`
        while (cursor < to && index < pieces_.size()) {
            const Piece& piece = pieces_[index];
            const qint64 pieceEnd = pieceStart + piece.length;
            if (pieceEnd <= cursor) {
                pieceStart = pieceEnd;
                ++index;
                continue;
            }
            const qint64 n = std::min(pieceEnd, to) - cursor;
            pieces.push_back({piece.added, piece.start + (cursor - pieceStart), n});
            cursor += n;
        }
    };
    for (const qint64 position : positions) {
        copyTo(position);
        if (inserted.length > 0) pieces.push_back(inserted);
        cursor = position + length;
    }
    copyTo(size_);
    setPieces(std::move(pieces));
}

std::vector<ByteBuffer::Piece> ByteBuffer::spliced(const std::vector<Piece>& old, qint64 position, qint64 remove,
                                                   QByteArrayView insert) {
    // The pieces before `position`, the new bytes, and those after the removed ones.
    std::vector<Piece> pieces;
    pieces.reserve(old.size() + 2);
    qint64 at = 0;
    for (const Piece& piece : old) {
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
    for (const Piece& piece : old) {
        const qint64 end = at + piece.length;
        if (end > resume) {
            const qint64 skip = std::max<qint64>(0, resume - at);
            pieces.push_back({piece.added, piece.start + skip, piece.length - skip});
        }
        at = end;
    }
    return pieces;
}

void ByteBuffer::overwrite(qint64 position, QByteArrayView bytes, int merge) {
    replace(position, std::min<qint64>(bytes.size(), size_ - position), bytes, merge);
}

std::optional<ByteBuffer::Step> ByteBuffer::undo() {
    if (undo_.empty()) return std::nullopt;
    Entry entry = std::move(undo_.back());
    undo_.pop_back();
    const Step s = entry.step;
    redo_.push_back({slice(s.position, s.inserted), s});
    redoDepths_.push_back(depth_);
    depth_ = undoDepths_.back();
    undoDepths_.pop_back();
    mergeKey_ = 0;
    setPieces(splicedWith(s.position, s.inserted, entry.pieces));
    return Step{s.position, s.inserted, s.removed};
}

std::optional<ByteBuffer::Step> ByteBuffer::redo() {
    if (redo_.empty()) return std::nullopt;
    Entry entry = std::move(redo_.back());
    redo_.pop_back();
    const Step s = entry.step;
    undo_.push_back({slice(s.position, s.removed), s});
    undoDepths_.push_back(depth_);
    depth_ = redoDepths_.back();
    redoDepths_.pop_back();
    mergeKey_ = 0;
    setPieces(splicedWith(s.position, s.removed, entry.pieces));
    return s;
}

bool ByteBuffer::saveTo(const QString& path, QString* error, const std::function<bool(qint64)>& progress) {
    auto fail = [error](const QString& why) {
        if (error) *error = why;
        return false;
    };
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly)) return fail(out.errorString());
    constexpr qint64 kPiece = qint64(4) << 20;
    for (qint64 at = 0; at < size_; at += kPiece) {
        const QByteArray piece = read(at, std::min(kPiece, size_ - at));
        if (original_->file && original_->file->error() != QFileDevice::NoError) return fail(original_->file->errorString());
        if (out.write(piece) != piece.size()) return fail(out.errorString());
        if (progress && !progress(at + piece.size())) {
            out.cancelWriting();
            return fail({});
        }
    }
    QFile* source = original_->file.get();
    const QString sourcePath = source ? QFileInfo(source->fileName()).canonicalFilePath() : QString();
    const bool replacingSource = !sourcePath.isEmpty() && sourcePath == QFileInfo(path).canonicalFilePath();
    if (replacingSource) source->close();
    if (!out.commit()) {
        const QString why = out.errorString();
        if (replacingSource && !source->open(QIODevice::ReadOnly)) return fail(why + u' ' + source->errorString());
        return fail(why);
    }
    if (!replacingSource) {
        markSaved();
        return true;
    }
    // The file now has these bytes: read from it, with no history.
    std::optional<ByteBuffer> fresh = fromFile(path, error, 0);
    if (!fresh) return false;  // saved, but not readable again: the caller reopens it
    const quint64 version = version_;
    *this = std::move(*fresh);
    version_ = version + 1;  // views compare it: it only grows
    return true;
}

void ByteBuffer::markSaved() {
    savedDepth_ = depth_;
    savedAdded_ = added_.size();
    mergeKey_ = 0;  // typing after saving is a new step, so undoing it comes back to the saved bytes
}

std::optional<qint64> ByteBuffer::find(QByteArrayView pattern, qint64 from, bool forward, bool ignoreCase,
                                       QByteArrayView mask) const {
    const qint64 n = pattern.size();
    if (n == 0 || n > size_) return std::nullopt;
    if (!mask.isEmpty() && mask.size() != n) return std::nullopt;
    QByteArray needle = pattern.toByteArray();
    if (ignoreCase) std::transform(needle.begin(), needle.end(), needle.begin(), fold);
    // HX-19: with wildcards, compared byte by byte under the mask, jumping to where the first
    // whole byte of the pattern is.
    const bool masked = !mask.isEmpty() && std::any_of(mask.begin(), mask.end(), [](char m) { return uchar(m) != 0xFF; });
    if (masked)
        for (qsizetype i = 0; i < n; ++i) needle[i] = char(uchar(needle[i]) & uchar(mask[i]));
    qsizetype anchor = -1;
    if (masked)
        for (qsizetype i = 0; i < n && anchor < 0; ++i)
            if (uchar(mask[i]) == 0xFF) anchor = i;
    auto matchesAt = [&](const QByteArray& chunk, qsizetype at) {
        for (qsizetype k = 0; k < n; ++k)
            if ((uchar(chunk[at + k]) & uchar(mask[k])) != uchar(needle[k])) return false;
        return true;
    };
    auto search = [&](QByteArray chunk, bool last) -> qsizetype {
        if (ignoreCase) std::transform(chunk.begin(), chunk.end(), chunk.begin(), fold);
        if (!masked) return last ? chunk.lastIndexOf(needle) : chunk.indexOf(needle);
        const qsizetype limit = chunk.size() - n;
        if (last) {
            for (qsizetype at = limit; at >= 0; --at) {
                if (anchor >= 0) {
                    const qsizetype hit = chunk.lastIndexOf(needle[anchor], at + anchor);
                    if (hit < anchor) return -1;
                    at = hit - anchor;
                }
                if (matchesAt(chunk, at)) return at;
            }
            return -1;
        }
        for (qsizetype at = 0; at <= limit; ++at) {
            if (anchor >= 0) {
                const qsizetype hit = chunk.indexOf(needle[anchor], at + anchor);
                if (hit < 0 || hit - anchor > limit) return -1;
                at = hit - anchor;
            }
            if (matchesAt(chunk, at)) return at;
        }
        return -1;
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

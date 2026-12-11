// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "core/LineIndex.h"

#include <QFile>

#include <cstring>

#include <algorithm>
#include <cstdint>

#include "core/ByteBuffer.h"

namespace plumacode {

namespace {

qint64 newlines(QByteArrayView data) {
    return std::count(data.begin(), data.end(), '\n');
}

// Where the `k`-th line end (1-based) of `data` is; -1 if it has fewer.
qint64 kthNewline(QByteArrayView data, qint64 k) {
    for (qint64 i = 0; i < data.size(); ++i)
        if (data[i] == '\n' && --k == 0) return i;
    return -1;
}

}  // namespace

// What the counting thread writes and the GUI thread reads: each block is written before
// `counted` says it is there.
struct LineIndex::Shared {
    std::vector<std::uint32_t> counts;  // the line ends of each block
    std::vector<std::uint8_t> strings;  // JSON: each anchor inside a string
    qint64 blocks = 0;
    std::atomic<qint64> counted{0};
    std::atomic<bool> stop{false};
};

LineIndex::LineIndex(const ByteBuffer& buffer) : buffer_(buffer), shared_(std::make_shared<Shared>()) {}

LineIndex::~LineIndex() {
    shared_->stop = true;
    if (thread_.joinable()) thread_.join();
}

void LineIndex::count(const QString& path, qint64 size, bool json) {
    start(size, json, [path, size, file = std::shared_ptr<QFile>()](qint64 block, char* data) mutable -> qint64 {
        if (!file) {
            file = std::make_shared<QFile>(path);
            if (!file->open(QIODevice::ReadOnly)) return -1;
        }
        return file->read(data, std::min(kBlock, size - block * kBlock));
    });
}

void LineIndex::count(const QByteArray& bytes, bool json) {
    start(bytes.size(), json, [bytes](qint64 block, char* data) -> qint64 {
        const qint64 from = block * kBlock, n = std::min<qint64>(kBlock, bytes.size() - from);
        std::memcpy(data, bytes.constData() + from, size_t(n));
        return n;
    });
}

void LineIndex::start(qint64 size, bool json, std::function<qint64(qint64, char*)> read) {
    shared_->stop = true;
    if (thread_.joinable()) thread_.join();
    shared_ = std::make_shared<Shared>();
    prefix_.assign(1, 0);
    Shared& s = *shared_;
    s.blocks = (size + kBlock - 1) / kBlock;
    s.counts.assign(size_t(s.blocks), 0);
    if (json) s.strings.assign(size_t((size + kAnchor - 1) / kAnchor), 0);
    thread_ = std::thread([shared = shared_, json, read = std::move(read)] {
        std::vector<char> data(static_cast<size_t>(kBlock));
        bool string = false, escaped = false;
        for (qint64 block = 0; block < shared->blocks && !shared->stop; ++block) {
            const qint64 n = read(block, data.data());
            if (n <= 0) return;
            const char* p = data.data();
            std::uint32_t lines = 0;
            if (!json) {
                lines = std::uint32_t(std::count(p, p + n, '\n'));
            } else {
                const qint64 base = block * kBlock;
                for (qint64 i = 0; i < n; ++i) {
                    if ((base + i) % kAnchor == 0) shared->strings[size_t((base + i) / kAnchor)] = string;
                    const char c = p[i];
                    if (c == '\n') {
                        ++lines;
                        string = escaped = false;
                    } else if (string) {
                        if (escaped) escaped = false;
                        else if (c == '\\') escaped = true;
                        else if (c == '"') string = false;
                    } else if (c == '"') {
                        string = true;
                    }
                }
            }
            shared->counts[size_t(block)] = lines;
            shared->counted.store(block + 1, std::memory_order_release);
        }
    });
}

bool LineIndex::isComplete() const {
    return shared_->counted.load(std::memory_order_acquire) >= shared_->blocks;
}

double LineIndex::progress() const {
    return shared_->blocks ? double(shared_->counted.load(std::memory_order_acquire)) / double(shared_->blocks) : 1.0;
}

bool LineIndex::blocksCounted(qint64 upTo) const {
    const qint64 counted = shared_->counted.load(std::memory_order_acquire);
    if (prefix_.empty()) prefix_.assign(1, 0);
    while (qint64(prefix_.size()) <= counted) prefix_.push_back(prefix_.back() + shared_->counts[prefix_.size() - 1]);
    return counted >= upTo;
}

std::optional<qint64> LineIndex::originalNewlines(qint64 from, qint64 to) const {
    if (from >= to) return 0;
    auto read = [this](qint64 a, qint64 b) { return a < b ? newlines(buffer_.readOriginal(a, b - a)) : 0; };
    const qint64 firstFull = (from + kBlock - 1) / kBlock, lastFull = to / kBlock;  // whole blocks inside
    if (firstFull >= lastFull) return read(from, to);
    if (!blocksCounted(lastFull)) return std::nullopt;
    return read(from, firstFull * kBlock) + (prefix_[size_t(lastFull)] - prefix_[size_t(firstFull)]) + read(lastFull * kBlock, to);
}

const std::vector<ByteBuffer::Span>& LineIndex::spans() const {
    if (spansVersion_ != buffer_.version()) {
        spans_ = buffer_.spans();
        spanLines_.assign(spans_.size(), -1);
        spansVersion_ = buffer_.version();
    }
    return spans_;
}

std::optional<qint64> LineIndex::spanNewlines(size_t i, qint64 position) const {
    qint64& known = spanLines_[i];
    if (known >= 0) return known;
    const ByteBuffer::Span& span = spans_[i];
    if (span.added) {
        known = newlines(buffer_.read(position, span.length));
        return known;
    }
    const std::optional<qint64> n = originalNewlines(span.start, span.start + span.length);
    if (n) known = *n;
    return n;
}

std::optional<qint64> LineIndex::lineOf(qint64 position) const {
    qint64 lines = 0, pos = 0;
    const std::vector<ByteBuffer::Span>& all = spans();
    for (size_t i = 0; i < all.size(); ++i) {
        const ByteBuffer::Span& span = all[i];
        const qint64 take = std::min(span.length, position - pos);
        if (take <= 0) break;
        std::optional<qint64> n;
        if (take == span.length)
            n = spanNewlines(i, pos);
        else if (span.added)
            n = newlines(buffer_.read(pos, take));
        else
            n = originalNewlines(span.start, span.start + take);
        if (!n) return std::nullopt;
        lines += *n;
        pos += take;
    }
    return lines;
}

std::optional<qint64> LineIndex::startOf(qint64 line) const {
    if (line <= 0) return 0;
    qint64 seen = 0, pos = 0;
    const std::vector<ByteBuffer::Span>& all = spans();
    for (size_t i = 0; i < all.size(); ++i) {
        const ByteBuffer::Span& span = all[i];
        const std::optional<qint64> n = spanNewlines(i, pos);
        if (!n) return std::nullopt;
        if (seen + *n < line) {
            seen += *n;
            pos += span.length;
            continue;
        }
        if (span.added) {
            const QByteArray text = buffer_.read(pos, span.length);
            return pos + kthNewline(text, line - seen) + 1;
        }
        // In this run of the original: the head of its first block, whole blocks, its tail.
        qint64 k = line - seen;
        const qint64 end = span.start + span.length;
        qint64 at = span.start;
        auto inRead = [&](qint64 a, qint64 b) -> std::optional<qint64> {
            const QByteArray data = buffer_.readOriginal(a, b - a);
            const qint64 i = kthNewline(data, k);
            if (i >= 0) return pos + (a - span.start) + i + 1;
            k -= newlines(data);
            return std::nullopt;
        };
        const qint64 headEnd = std::min(end, (at + kBlock - 1) / kBlock * kBlock);
        if (at < headEnd) {
            if (auto found = inRead(at, headEnd)) return found;
            at = headEnd;
        }
        if (blocksCounted(end / kBlock)) {
            for (qint64 block = at / kBlock; block < end / kBlock; ++block) {
                const qint64 inBlock = prefix_[size_t(block) + 1] - prefix_[size_t(block)];
                if (inBlock >= k) break;
                k -= inBlock;
                at = (block + 1) * kBlock;
            }
        }
        while (at < end) {
            const qint64 b = std::min(end, at + kBlock);
            if (auto found = inRead(at, b)) return found;
            at = b;
        }
        return std::nullopt;  // not reached: the count said it was here
    }
    return std::nullopt;
}

std::optional<bool> LineIndex::inString(qint64 originalPosition) const {
    const Shared& s = *shared_;
    if (s.strings.empty() || originalPosition % kAnchor != 0) return std::nullopt;
    const qint64 anchor = originalPosition / kAnchor;
    if (anchor >= qint64(s.strings.size()) || originalPosition / kBlock >= s.counted.load(std::memory_order_acquire))
        return std::nullopt;
    return s.strings[size_t(anchor)] != 0;
}

}  // namespace plumacode

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "core/FuzzyMatcher.h"

#include <limits>
#include <vector>

namespace plumacode {

namespace {

constexpr int kMatch = 16;         // every matched character
constexpr int kWordStart = 24;     // at the start of the text or of a word
constexpr int kCamel = 18;         // at an uppercase letter after a lowercase one ("toggleComment")
constexpr int kConsecutive = 20;   // right after the previous matched character
constexpr int kGap = 1;            // per character skipped between two matches
constexpr int kLeading = 1;        // per character before the first match (up to kMaxLeading)
constexpr int kMaxLeading = 12;
constexpr int kExactCase = 1;      // the character has the query's case
constexpr int kNone = std::numeric_limits<int>::min() / 2;

// Case folding, with a quick path for ASCII (paths and command names almost always are).
inline QChar fold(QChar c) {
    const char16_t u = c.unicode();
    if (u < 128) return QChar(u >= 'A' && u <= 'Z' ? char16_t(u + 32) : u);
    return c.toCaseFolded();
}

bool isSeparator(QChar c) {
    return c.isSpace() || c.isPunct() || c.isSymbol();
}

int startBonus(QStringView text, int i) {
    if (i == 0) return kWordStart;
    const QChar previous = text[i - 1];
    if (isSeparator(previous)) return kWordStart;
    if (text[i].isUpper() && previous.isLower()) return kCamel;
    if (text[i].isDigit() && !previous.isDigit()) return kCamel;
    return 0;
}

}  // namespace

std::optional<FuzzyMatch> fuzzyMatch(QStringView query, QStringView text) {
    thread_local QString pattern;  // the query without spaces
    thread_local QString folded;   // pattern, folded
    pattern.clear();
    folded.clear();
    for (const QChar c : query) {
        if (c.isSpace()) continue;
        pattern += c;
        folded += fold(c);
    }
    const int m = int(pattern.size());
    const int n = int(text.size());
    if (m == 0) return FuzzyMatch{};
    if (m > n) return std::nullopt;

    // Quick rejection: the characters in order, at all.
    {
        int j = 0;
        for (int i = 0; i < n && j < m; ++i)
            if (fold(text[i]) == folded[j]) ++j;
        if (j < m) return std::nullopt;
    }
    thread_local std::vector<QChar> foldedText;
    foldedText.resize(size_t(n));
    for (int i = 0; i < n; ++i) foldedText[size_t(i)] = fold(text[i]);

    // best[k][i]: the best score of matching pattern[0..k] with pattern[k] at text[i]. The
    // buffers are reused: Goto Anything scores tens of thousands of paths per key press.
    thread_local std::vector<int> best;
    thread_local std::vector<int> from;
    best.assign(size_t(m) * n, kNone);
    from.assign(size_t(m) * n, -1);
    auto at = [n](int k, int i) { return size_t(k) * n + i; };
    for (int k = 0; k < m; ++k) {
        const QChar want = folded[k];
        // The best previous match ending before i, with its gap penalty, as i moves right.
        int bestPrevious = kNone;
        int bestPreviousAt = -1;
        for (int i = k; i < n; ++i) {
            if (k > 0 && i - 1 >= k - 1) {
                // A previous match at i - 1 becomes available (gap penalty grows for older ones).
                const int candidate = best[at(k - 1, i - 1)];
                if (bestPrevious != kNone) bestPrevious -= kGap;
                if (candidate != kNone && candidate >= bestPrevious) {
                    bestPrevious = candidate;
                    bestPreviousAt = i - 1;
                }
            }
            if (foldedText[size_t(i)] != want) continue;
            int score = kMatch + startBonus(text, i) + (text[i] == pattern[k] ? kExactCase : 0);
            if (k == 0) {
                score -= std::min(i, kMaxLeading) * kLeading;
                best[at(k, i)] = score;
                continue;
            }
            // Consecutive with a match at i - 1, or after a gap.
            const int adjacent = best[at(k - 1, i - 1)];
            int total = kNone;
            int previous = -1;
            if (adjacent != kNone) {
                total = adjacent + score + kConsecutive;
                previous = i - 1;
            }
            if (bestPrevious != kNone && bestPreviousAt != i - 1 && bestPrevious + score > total) {
                total = bestPrevious + score;
                previous = bestPreviousAt;
            }
            if (previous < 0) continue;
            best[at(k, i)] = total;
            from[at(k, i)] = previous;
        }
    }

    int end = -1;
    int score = kNone;
    for (int i = m - 1; i < n; ++i) {
        if (best[at(m - 1, i)] > score) {
            score = best[at(m - 1, i)];
            end = i;
        }
    }
    if (end < 0) return std::nullopt;
    FuzzyMatch match;
    match.score = score;
    match.positions.resize(m);
    for (int k = m - 1, i = end; k >= 0; --k) {
        match.positions[k] = i;
        i = from[at(k, i)];
    }
    return match;
}

}  // namespace plumacode

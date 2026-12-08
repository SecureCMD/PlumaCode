// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "editor/JsonLexer.h"

#include <SciLexer.h>
#include <Scintilla.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <map>
#include <string>
#include <vector>

namespace jsonlexer {
namespace {

// A request larger than this (the view jumped far ahead) is coloured only at its end; what
// comes before is coloured when it is shown.
constexpr Sci_Position kWindow = 256 * 1024;
// The scan keeps its state about every this many bytes, to start from there.
constexpr Sci_Position kMarkStep = 1 << 20;
constexpr Sci_Position kChunk = 64 * 1024;
// A line longer than this (minified code) is coloured from inside it, near what is shown.
constexpr Sci_Position kLongLine = 64 * 1024;
// In the background, at each step: this many bytes read ahead, or folded (a few ms).
constexpr Sci_Position kScanStep = 16 << 20;
constexpr Sci_Position kFoldStep = 256 << 10;

enum class State : unsigned char { Default, String, LineComment, BlockComment };

// The scan's state just before `pos`: the depth of the brackets (as Lexilla's folder counts
// it), the brackets open (as the view pairs them: a closing one closes those left open inside
// its pair), and whether it is in a string or a comment.
struct Mark {
    Sci_Position pos = 0;
    int depth = 0;
    State state = State::Default;
    std::string open;
};

// Ranges of positions, merged.
class Ranges {
public:
    void add(Sci_Position from, Sci_Position to) {
        if (from >= to) return;
        auto it = map_.upper_bound(from);
        if (it != map_.begin()) {
            const auto previous = std::prev(it);
            if (previous->second >= from) {
                from = previous->first;
                to = std::max(to, previous->second);
                it = map_.erase(previous);
            }
        }
        while (it != map_.end() && it->first <= to) {
            to = std::max(to, it->second);
            it = map_.erase(it);
        }
        map_.emplace(from, to);
    }
    // Forgets everything from `pos` on.
    void truncate(Sci_Position pos) {
        map_.erase(map_.lower_bound(pos), map_.end());
        if (map_.empty()) return;
        const auto last = std::prev(map_.end());
        last->second = std::min(last->second, pos);
        if (last->first >= last->second) map_.erase(last);
    }
    // The first part of [from, to) not in these (empty: none).
    Range firstGap(Sci_Position from, Sci_Position to) const {
        const auto next = map_.upper_bound(from);
        if (next != map_.begin()) from = std::max(from, std::prev(next)->second);
        if (from >= to) return {to, to};
        return {from, (next != map_.end() && next->first < to) ? next->first : to};
    }
    // Where the range that starts at 0 ends (0: there is none).
    Sci_Position prefix() const {
        return (!map_.empty() && map_.begin()->first == 0) ? map_.begin()->second : 0;
    }

private:
    std::map<Sci_Position, Sci_Position> map_;
};

int foldLevel(int depth) {
    return std::clamp(SC_FOLDLEVELBASE + depth, 0, int(SC_FOLDLEVELNUMBERMASK));
}

class JsonLexer final : public Scintilla::ILexer5 {
public:
    explicit JsonLexer(Scintilla::ILexer5* inner) : inner_(inner) {}
    ~JsonLexer() { inner_->Release(); }

    int SCI_METHOD Version() const override { return Scintilla::lvRelease5; }
    void SCI_METHOD Release() override { delete this; }
    const char* SCI_METHOD PropertyNames() override { return inner_->PropertyNames(); }
    int SCI_METHOD PropertyType(const char* name) override { return inner_->PropertyType(name); }
    const char* SCI_METHOD DescribeProperty(const char* name) override { return inner_->DescribeProperty(name); }
    Sci_Position SCI_METHOD PropertySet(const char* key, const char* value) override {
        const bool on = value && std::strcmp(value, "0") != 0 && *value;
        if (std::strcmp(key, "fold") == 0) {
            fold_ = on;
            folded_ = {};
        } else if (std::strcmp(key, "lexer.json.allow.comments") == 0 && on != comments_) {
            comments_ = on;
            marks_.resize(1);
            coloured_ = {};
            folded_ = {};
        }
        return inner_->PropertySet(key, value);
    }
    const char* SCI_METHOD DescribeWordListSets() override { return inner_->DescribeWordListSets(); }
    Sci_Position SCI_METHOD WordListSet(int n, const char* words) override {
        coloured_ = {};
        return inner_->WordListSet(n, words);
    }

    void SCI_METHOD Lex(Sci_PositionU startPos, Sci_Position length, int, Scintilla::IDocument* doc) override {
        doc_ = doc;
        if (length <= 0) return;
        const Sci_Position end = Sci_Position(startPos) + length;
        Sci_Position from = Sci_Position(startPos);
        // Far ahead: only the end, the rest when it is shown.
        if (!exact_ && end - from > kWindow) from = end - kWindow;
        const Sci_Position lineStart = doc->LineStart(doc->LineFromPosition(from));
        int initStyle = SCE_JSON_DEFAULT;
        if (from - lineStart <= kLongLine) {
            // A line starts outside strings; in a comment only if the scan says so.
            from = lineStart;
            if (comments_ && from > 0 && nearMarks(from) && at(doc, from).state == State::BlockComment)
                initStyle = SCE_JSON_BLOCKCOMMENT;
        } else {
            // Inside a long line (minified): from a bracket outside strings a little before,
            // where Lexilla's lexer is in its default state too.
            const Sci_Position restart = bracketAfter(doc, from - kLongLine, from);
            from = restart >= 0 ? restart : lineStart;
        }
        inner_->Lex(Sci_PositionU(from), end - from, initStyle, doc);
        coloured_.add(from, end);
    }

    void SCI_METHOD Fold(Sci_PositionU startPos, Sci_Position length, int, Scintilla::IDocument* doc) override {
        doc_ = doc;
        if (!fold_ || length <= 0) return;
        const Sci_Position end = Sci_Position(startPos) + length;
        // What is near enough now (the lines being shown, a few lines typed), the rest later.
        Sci_Position budget = kWindow;
        Sci_Position from = Sci_Position(startPos);
        while (budget > 0) {
            const Range gap = folded_.firstGap(from, end);
            if (gap.from >= gap.to || !nearMarks(gap.from)) break;
            const Sci_Position folded = foldSome(gap, budget);
            if (folded <= gap.from) break;
            budget -= folded - gap.from;
            from = folded;
        }
    }

    void* SCI_METHOD PrivateCall(int operation, void* pointer) override {
        switch (operation) {
        case kChanged: {
            const auto* change = static_cast<const Change*>(pointer);
            while (marks_.size() > 1 && marks_.back().pos > change->from) marks_.pop_back();
            coloured_.truncate(change->from);
            folded_.truncate(change->lineStart);
            return nullptr;
        }
        case kNextGap: {
            auto* range = static_cast<Range*>(pointer);
            shown_ = *range;
            *range = coloured_.firstGap(range->from, range->to);
            return nullptr;
        }
        case kExact:
            exact_ = pointer != nullptr;
            return nullptr;
        case kBrackets: {
            auto* brackets = static_cast<Brackets*>(pointer);
            brackets->known = doc_ && nearMarks(brackets->from);
            if (!brackets->known) return nullptr;
            Mark start = at(doc_, brackets->from);
            brackets->open = start.open;
            scan(doc_, std::move(start), brackets->to, [](Sci_Position, int) {},
                 [brackets](Sci_Position pos, char c) { brackets->found.emplace_back(pos, c); });
            return nullptr;
        }
        case kIdle:
            return idle() ? this : nullptr;
        case kFoldAll:
            while (idle()) {
            }
            return nullptr;
        default:
            return inner_->PrivateCall(operation, pointer);
        }
    }

    int SCI_METHOD LineEndTypesSupported() override { return inner_->LineEndTypesSupported(); }
    int SCI_METHOD AllocateSubStyles(int styleBase, int numberStyles) override { return inner_->AllocateSubStyles(styleBase, numberStyles); }
    int SCI_METHOD SubStylesStart(int styleBase) override { return inner_->SubStylesStart(styleBase); }
    int SCI_METHOD SubStylesLength(int styleBase) override { return inner_->SubStylesLength(styleBase); }
    int SCI_METHOD StyleFromSubStyle(int subStyle) override { return inner_->StyleFromSubStyle(subStyle); }
    int SCI_METHOD PrimaryStyleFromStyle(int style) override { return inner_->PrimaryStyleFromStyle(style); }
    void SCI_METHOD FreeSubStyles() override { inner_->FreeSubStyles(); }
    void SCI_METHOD SetIdentifiers(int style, const char* identifiers) override { inner_->SetIdentifiers(style, identifiers); }
    int SCI_METHOD DistanceToSecondaryStyles() override { return inner_->DistanceToSecondaryStyles(); }
    const char* SCI_METHOD GetSubStyleBases() override { return inner_->GetSubStyleBases(); }
    int SCI_METHOD NamedStyles() override { return inner_->NamedStyles(); }
    const char* SCI_METHOD NameOfStyle(int style) override { return inner_->NameOfStyle(style); }
    const char* SCI_METHOD TagsOfStyle(int style) override { return inner_->TagsOfStyle(style); }
    const char* SCI_METHOD DescriptionOfStyle(int style) override { return inner_->DescriptionOfStyle(style); }
    const char* SCI_METHOD GetName() override { return inner_->GetName(); }
    int SCI_METHOD GetIdentifier() override { return inner_->GetIdentifier(); }
    const char* SCI_METHOD PropertyGet(const char* key) override { return inner_->PropertyGet(key); }

private:
    // Whether the state at `pos` is known after reading little.
    bool nearMarks(Sci_Position pos) const { return pos - marks_.back().pos <= 2 * kMarkStep; }

    // Folds lines from the start of `gap`, up to its end or about `budget` bytes; returns where
    // it stopped (a line start; the start of `gap`'s line if the state at the end of that line,
    // a long one, is not known yet).
    Sci_Position foldSome(Range gap, Sci_Position budget) {
        Scintilla::IDocument* doc = doc_;
        const Sci_Position line = doc->LineFromPosition(gap.from);
        const Sci_Position a = doc->LineStart(line);
        const Sci_Position next = doc->LineStart(line + 1);
        if (next - a > kLongLine) {
            // A long line (minified): its depths at both ends, from the scan's marks.
            if (!nearMarks(next)) return a;
            const int before = at(doc, a).depth;
            setLevel(doc, line, before, at(doc, next).depth);
            folded_.add(a, next);
            return next;
        }
        const Sci_Position stop = std::min(gap.to, std::max(gap.from, a) + std::max<Sci_Position>(budget, 1));
        Sci_Position b = doc->LineStart(doc->LineFromPosition(stop - 1) + 1);
        // Not into a long line (next time, on its own).
        if (b - stop > kLongLine) b = std::max(next, doc->LineStart(doc->LineFromPosition(stop - 1)));
        foldLines(doc, a, b);
        folded_.add(a, b);
        return b;
    }

    // A little of what is left: reading up to the lines shown, their levels, then the rest of
    // the document's. False when there is nothing left.
    bool idle() {
        if (!doc_) return false;
        const Sci_Position length = doc_->Length();
        // Reading is quick, setting levels is not: far ahead, read up to there first.
        auto readUpTo = [this](Sci_Position pos) {
            const Mark last = marks_.back();
            scan(doc_, last, std::min(pos, last.pos + kScanStep), [](Sci_Position, int) {});
        };
        if (shown_.from < length && !nearMarks(shown_.from)) {  // for the brackets' colours too
            readUpTo(shown_.from);
            return true;
        }
        if (!fold_) return false;
        for (const Range wanted : {Range{shown_.from, std::min(shown_.to, length)}, Range{0, length}}) {
            const Range gap = folded_.firstGap(wanted.from, wanted.to);
            if (gap.from >= gap.to) continue;
            if (!nearMarks(gap.from)) {
                readUpTo(gap.from);
            } else if (foldSome(gap, kFoldStep) <= gap.from) {
                readUpTo(doc_->LineStart(doc_->LineFromPosition(gap.from) + 1));  // the end of a long line
            }
            return true;
        }
        return false;
    }

    // The first bracket outside strings and comments from `from` to `to` (-1: none).
    Sci_Position bracketAfter(Scintilla::IDocument* doc, Sci_Position from, Sci_Position to) {
        Sci_Position found = -1;
        scan(doc, at(doc, from), to, [](Sci_Position, int) {}, [&found](Sci_Position pos, char c) {
            if (found < 0 && (c == '{' || c == '[')) found = pos;
        });
        return found;
    }

    static void setLevel(Scintilla::IDocument* doc, Sci_Position line, int before, int after) {
        int level = foldLevel(before) | (foldLevel(after) << 16);
        if (after > before) level |= SC_FOLDLEVELHEADERFLAG;
        if (doc->GetLevel(line) != level) doc->SetLevel(line, level);
    }

    // The state just before `pos`, from the last one kept before it.
    Mark at(Scintilla::IDocument* doc, Sci_Position pos) {
        const auto after = std::upper_bound(marks_.begin(), marks_.end(), pos,
                                            [](Sci_Position p, const Mark& m) { return p < m.pos; });
        return scan(doc, *std::prev(after), pos, [](Sci_Position, int) {});
    }

    // Reads from `mark` up to `to`, as Lexilla's lexer would see the brackets (outside strings
    // and comments), calling `lineEnd(position after the line end, depth)` at each line end
    // and `bracket(position, character)` at each bracket. Keeps a mark now and then when it
    // reads past the last one.
    template <typename LineEnd, typename Bracket = void (*)(Sci_Position, char)>
    Mark scan(Scintilla::IDocument* doc, Mark mark, Sci_Position to, LineEnd&& lineEnd,
              Bracket&& bracket = [](Sci_Position, char) {}) {
        const Sci_Position length = doc->Length();
        to = std::min(to, length);
        const bool extending = mark.pos >= marks_.back().pos;
        Sci_Position pos = mark.pos;
        int depth = mark.depth;
        State state = mark.state;
        std::string open = std::move(mark.open);
        bool skip = false;  // the next byte is part of the one before (\", /*, */)
        std::vector<char> buffer(size_t(kChunk) + 1);
        char* bytes = buffer.data();
        while (pos < to) {
            const Sci_Position n = std::min(kChunk, to - pos);
            const Sci_Position read = std::min(n + 1, length - pos);
            doc->GetCharRange(bytes, pos, read);
            if (read == n) bytes[n] = 0;
            for (Sci_Position i = 0; i < n; ++i) {
                const char c = bytes[i];
                const bool eol = c == '\n' || (c == '\r' && bytes[i + 1] != '\n');
                if (skip) {
                    skip = false;
                    if (c != '\n' && c != '\r') continue;
                }
                switch (state) {
                case State::Default:
                    switch (c) {
                    case '"': state = State::String; break;
                    case '{':
                    case '[':
                        ++depth;
                        open.push_back(c);
                        bracket(pos + i, c);
                        break;
                    case '}':
                    case ']': {
                        --depth;
                        const size_t match = open.find_last_of(c == '}' ? '{' : '[');
                        if (match != std::string::npos) open.resize(match);
                        bracket(pos + i, c);
                        break;
                    }
                    case '/':
                        if (comments_ && bytes[i + 1] == '/') {
                            state = State::LineComment;
                            skip = true;
                        } else if (comments_ && bytes[i + 1] == '*') {
                            state = State::BlockComment;
                            skip = true;
                        }
                        break;
                    default: break;
                    }
                    break;
                case State::String:
                    if (c == '"' || c == '\n' || c == '\r') state = State::Default;
                    else if (c == '\\') skip = true;
                    break;
                case State::LineComment:
                    if (c == '\n' || c == '\r') state = State::Default;
                    break;
                case State::BlockComment:
                    if (c == '*' && bytes[i + 1] == '/') {
                        state = State::Default;
                        skip = true;
                    }
                    break;
                }
                if (eol) lineEnd(pos + i + 1, depth);
            }
            pos += n;
            if (extending && !skip && pos >= marks_.back().pos + kMarkStep) marks_.push_back({pos, depth, state, open});
        }
        return {pos, depth, state, std::move(open)};
    }

    // The fold levels of the lines from `a` to `b` (line starts): each one's depth, and a
    // header where it opens more than it closes, as Lexilla's folder does.
    void foldLines(Scintilla::IDocument* doc, Sci_Position a, Sci_Position b) {
        const Mark start = at(doc, a);
        Sci_Position line = doc->LineFromPosition(a);
        int before = start.depth;
        auto set = [doc](Sci_Position line, int before, int after) { setLevel(doc, line, before, after); };
        const Mark end = scan(doc, start, b, [&](Sci_Position, int depth) {
            set(line++, before, depth);
            before = depth;
        });
        // The last line, which has no line end (if it is not empty: Lexilla's folder leaves an
        // empty one as it is).
        if (b >= doc->Length() && line == doc->LineFromPosition(doc->Length()) && doc->LineStart(line) < doc->Length())
            set(line, before, end.depth);
    }

    Scintilla::ILexer5* inner_;
    bool fold_ = false;
    bool comments_ = false;
    bool exact_ = false;
    Scintilla::IDocument* doc_ = nullptr;  // the lexer's document (it goes with it)
    Range shown_;
    std::vector<Mark> marks_{Mark{}};
    Ranges coloured_;
    Ranges folded_;
};

}  // namespace

Scintilla::ILexer5* create(Scintilla::ILexer5* inner) {
    return new JsonLexer(inner);
}

}  // namespace jsonlexer

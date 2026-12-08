// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Sublime-style editing commands of EditorView (phase 3, block 1): multiple selections (E-02),
// line commands (E-05), brackets (E-06) and folding (E-07).

#include <Scintilla.h>

#include <QClipboard>
#include <QGuiApplication>
#include <QKeyEvent>

#include <algorithm>
#include <map>
#include <optional>

#include "editor/EditorView.h"

namespace {

struct Sel {
    sptr_t anchor;
    sptr_t caret;
    sptr_t start() const { return std::min(anchor, caret); }
    sptr_t end() const { return std::max(anchor, caret); }
    bool empty() const { return anchor == caret; }
};

struct Selections {
    std::vector<Sel> list;
    size_t main = 0;
};

Selections selectionsOf(const ScintillaEditBase* e) {
    Selections s;
    const sptr_t count = e->send(SCI_GETSELECTIONS);
    for (sptr_t i = 0; i < count; ++i)
        s.list.push_back({e->send(SCI_GETSELECTIONNANCHOR, i), e->send(SCI_GETSELECTIONNCARET, i)});
    s.main = size_t(e->send(SCI_GETMAINSELECTION));
    return s;
}

void setSelections(ScintillaEditBase* e, const std::vector<Sel>& list, size_t main) {
    if (list.empty()) return;
    e->send(SCI_SETSELECTION, list[0].caret, list[0].anchor);
    for (size_t i = 1; i < list.size(); ++i) e->send(SCI_ADDSELECTION, list[i].caret, list[i].anchor);
    e->send(SCI_SETMAINSELECTION, std::min(main, list.size() - 1));
}

// An edit of the original text: `remove` bytes at `position` become `insert`.
struct Edit {
    sptr_t position;
    sptr_t remove;
    QByteArray insert;
};

// Applies edits that do not overlap (any order) as one undo step.
void applyEdits(ScintillaEditBase* e, std::vector<Edit> edits) {
    std::sort(edits.begin(), edits.end(), [](const Edit& a, const Edit& b) { return a.position > b.position; });
    e->send(SCI_BEGINUNDOACTION);
    for (const Edit& edit : edits) {
        // Target replace, not SCI_INSERTTEXT: that one would collapse the selections.
        e->send(SCI_SETTARGETRANGE, edit.position, edit.position + edit.remove);
        e->send(SCI_REPLACETARGET, edit.insert.size(), reinterpret_cast<sptr_t>(edit.insert.constData()));
    }
    e->send(SCI_ENDUNDOACTION);
}

// Where an original position ends up after the edits: text inserted at the position itself
// goes before it.
sptr_t mapPosition(sptr_t p, const std::vector<Edit>& edits) {
    sptr_t shift = 0;
    for (const Edit& edit : edits) {
        const sptr_t end = edit.position + edit.remove;
        if (end < p || (edit.remove == 0 && edit.position == p) || (edit.remove > 0 && end == p)) {
            shift += edit.insert.size() - edit.remove;
        } else if (edit.position < p && p < end) {
            shift += edit.position - p + std::min<sptr_t>(p - edit.position, edit.insert.size());
        }
    }
    return p + shift;
}

QByteArray range(const ScintillaEditBase* e, sptr_t start, sptr_t end) {
    if (end <= start) return {};
    return QByteArray(reinterpret_cast<const char*>(e->send(SCI_GETRANGEPOINTER, start, end - start)), end - start);
}

sptr_t lineOf(const ScintillaEditBase* e, sptr_t position) {
    return e->send(SCI_LINEFROMPOSITION, position);
}

sptr_t lineStart(const ScintillaEditBase* e, sptr_t line) {
    if (line >= e->send(SCI_GETLINECOUNT)) return e->send(SCI_GETLENGTH);
    return e->send(SCI_POSITIONFROMLINE, line);
}

sptr_t lineEnd(const ScintillaEditBase* e, sptr_t line) {
    return e->send(SCI_GETLINEENDPOSITION, line);
}

// The lines a selection works on: those it touches, except the line where it ends when it ends
// at that line's start (a selection of whole lines).
std::pair<sptr_t, sptr_t> linesOf(const ScintillaEditBase* e, const Sel& s) {
    const sptr_t first = lineOf(e, s.start());
    sptr_t last = lineOf(e, s.end());
    if (last > first && s.end() == lineStart(e, last)) --last;
    return {first, last};
}

// Line blocks sorted and merged when they touch.
std::vector<std::pair<sptr_t, sptr_t>> mergeBlocks(std::vector<std::pair<sptr_t, sptr_t>> blocks) {
    std::sort(blocks.begin(), blocks.end());
    std::vector<std::pair<sptr_t, sptr_t>> merged;
    for (const auto& b : blocks) {
        if (!merged.empty() && b.first <= merged.back().second + 1) merged.back().second = std::max(merged.back().second, b.second);
        else merged.push_back(b);
    }
    return merged;
}

// The line blocks of all selections.
std::vector<std::pair<sptr_t, sptr_t>> lineBlocks(const ScintillaEditBase* e, const std::vector<Sel>& list) {
    std::vector<std::pair<sptr_t, sptr_t>> blocks;
    for (const Sel& s : list) blocks.push_back(linesOf(e, s));
    return mergeBlocks(std::move(blocks));
}

QByteArray indentationOf(const ScintillaEditBase* e, sptr_t line) {
    return range(e, lineStart(e, line), e->send(SCI_GETLINEINDENTPOSITION, line));
}

bool isWordByte(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || (c & 0x80);
}

char closerOf(char c) {
    switch (c) {
    case '(': return ')';
    case '[': return ']';
    case '{': return '}';
    case '"':
    case '\'':
    case '`': return c;
    default: return 0;
    }
}

// Highlighting the matching bracket scans the document; above this size it is not worth it.
constexpr sptr_t kBraceMatchLimit = 8 * 1024 * 1024;

}  // namespace

// --- Multiple selections (E-02) ---

namespace {

// The next occurrence of `needle` from `from` on, wrapping around, that is not already selected.
std::optional<Sel> findOccurrence(ScintillaEditBase* e, const QByteArray& needle, sptr_t from, bool wholeWord,
                                  const std::vector<Sel>& selected) {
    const sptr_t length = e->send(SCI_GETLENGTH);
    e->send(SCI_SETSEARCHFLAGS, SCFIND_MATCHCASE | (wholeWord ? SCFIND_WHOLEWORD : 0));
    auto isSelected = [&](sptr_t start, sptr_t end) {
        return std::any_of(selected.begin(), selected.end(), [&](const Sel& s) { return s.start() == start && s.end() == end; });
    };
    for (const auto& [begin, end] : {std::pair{from, length}, std::pair{sptr_t(0), std::min(from + sptr_t(needle.size()), length)}}) {
        sptr_t at = begin;
        while (at < end) {
            e->send(SCI_SETTARGETRANGE, at, end);
            const sptr_t found = e->send(SCI_SEARCHINTARGET, needle.size(), reinterpret_cast<sptr_t>(needle.constData()));
            if (found < 0) break;
            const sptr_t foundEnd = e->send(SCI_GETTARGETEND);
            if (!isSelected(found, foundEnd)) return Sel{found, foundEnd};
            at = foundEnd > found ? foundEnd : found + 1;
        }
    }
    return std::nullopt;
}

}  // namespace

void EditorView::addNextOccurrence() {
    Selections s = selectionsOf(this);
    auto snapshot = [this] {
        occurrenceSelections_.clear();
        for (const Sel& sel : selectionsOf(this).list) occurrenceSelections_.emplace_back(sel.anchor, sel.caret);
    };

    // Empty carets select their word first; the search then only matches whole words.
    if (std::any_of(s.list.begin(), s.list.end(), [](const Sel& sel) { return sel.empty(); })) {
        bool any = false;
        for (Sel& sel : s.list) {
            if (!sel.empty()) continue;
            const sptr_t start = send(SCI_WORDSTARTPOSITION, sel.caret, 1);
            const sptr_t end = send(SCI_WORDENDPOSITION, sel.caret, 1);
            if (start == end) continue;
            sel = {start, end};
            any = true;
        }
        if (!any) return;
        setSelections(this, s.list, s.main);
        occurrenceWholeWord_ = true;
        snapshot();
        return;
    }

    // Whole words only while the selections are the ones that started from a caret.
    std::vector<std::pair<sptr_t, sptr_t>> current;
    for (const Sel& sel : s.list) current.emplace_back(sel.anchor, sel.caret);
    const bool wholeWord = occurrenceWholeWord_ && current == occurrenceSelections_;

    const Sel main = s.list[s.main];
    const QByteArray needle = range(this, main.start(), main.end());
    const std::optional<Sel> found = findOccurrence(this, needle, main.end(), wholeWord, s.list);
    if (found) {
        send(SCI_ADDSELECTION, found->end(), found->start());
        send(SCI_SCROLLRANGE, found->start(), found->end());
    }
    occurrenceWholeWord_ = wholeWord;
    snapshot();
}

void EditorView::skipOccurrence() {
    const Selections s = selectionsOf(this);
    const Sel main = s.list[s.main];
    if (main.empty()) {
        addNextOccurrence();
        return;
    }
    std::vector<std::pair<sptr_t, sptr_t>> current;
    for (const Sel& sel : s.list) current.emplace_back(sel.anchor, sel.caret);
    const bool wholeWord = occurrenceWholeWord_ && current == occurrenceSelections_;
    const QByteArray needle = range(this, main.start(), main.end());
    const std::optional<Sel> found = findOccurrence(this, needle, main.end(), wholeWord, s.list);
    if (!found) return;
    if (s.list.size() == 1) {
        send(SCI_SETSELECTION, found->end(), found->start());
    } else {
        send(SCI_ADDSELECTION, found->end(), found->start());
        send(SCI_DROPSELECTIONN, s.main);
    }
    send(SCI_SCROLLRANGE, found->start(), found->end());
    occurrenceSelections_.clear();
    for (const Sel& sel : selectionsOf(this).list) occurrenceSelections_.emplace_back(sel.anchor, sel.caret);
    occurrenceWholeWord_ = wholeWord;
}

void EditorView::selectAllOccurrences() {
    Selections s = selectionsOf(this);
    Sel main = s.list[s.main];
    bool wholeWord = false;
    if (main.empty()) {
        const sptr_t start = send(SCI_WORDSTARTPOSITION, main.caret, 1);
        const sptr_t end = send(SCI_WORDENDPOSITION, main.caret, 1);
        if (start == end) return;
        main = {start, end};
        wholeWord = true;
    } else {
        std::vector<std::pair<sptr_t, sptr_t>> current;
        for (const Sel& sel : s.list) current.emplace_back(sel.anchor, sel.caret);
        wholeWord = occurrenceWholeWord_ && current == occurrenceSelections_;
    }
    const QByteArray needle = range(this, main.start(), main.end());
    std::vector<Sel> all;
    size_t mainIndex = 0;
    send(SCI_SETSEARCHFLAGS, SCFIND_MATCHCASE | (wholeWord ? SCFIND_WHOLEWORD : 0));
    const sptr_t length = send(SCI_GETLENGTH);
    for (sptr_t at = 0; at < length;) {
        send(SCI_SETTARGETRANGE, at, length);
        const sptr_t found = send(SCI_SEARCHINTARGET, needle.size(), reinterpret_cast<sptr_t>(needle.constData()));
        if (found < 0) break;
        const sptr_t end = send(SCI_GETTARGETEND);
        if (found == main.start()) mainIndex = all.size();
        all.push_back({found, end});
        at = end > found ? end : found + 1;
    }
    if (all.empty()) return;
    setSelections(this, all, mainIndex);
    occurrenceSelections_.clear();
    for (const Sel& sel : all) occurrenceSelections_.emplace_back(sel.anchor, sel.caret);
    occurrenceWholeWord_ = wholeWord;
}

void EditorView::splitSelectionIntoLines() {
    const Selections s = selectionsOf(this);
    std::vector<Sel> split;
    size_t main = 0;
    for (size_t i = 0; i < s.list.size(); ++i) {
        const Sel& sel = s.list[i];
        if (i == s.main) main = split.size();
        const auto [first, last] = linesOf(this, sel);
        if (first == last) {
            split.push_back(sel);
            continue;
        }
        for (sptr_t line = first; line <= last; ++line) {
            const sptr_t start = line == first ? sel.start() : lineStart(this, line);
            const sptr_t end = line == lineOf(this, sel.end()) ? sel.end() : lineEnd(this, line);
            split.push_back({start, end});
        }
    }
    setSelections(this, split, main);
}

void EditorView::addCaret(int direction) {
    const Selections s = selectionsOf(this);
    // From the first caret up, or the last one down.
    const auto edge = direction < 0
                          ? std::min_element(s.list.begin(), s.list.end(), [](const Sel& a, const Sel& b) { return a.caret < b.caret; })
                          : std::max_element(s.list.begin(), s.list.end(), [](const Sel& a, const Sel& b) { return a.caret < b.caret; });
    const sptr_t line = lineOf(this, edge->caret) + direction;
    if (line < 0 || line >= send(SCI_GETLINECOUNT)) return;
    const sptr_t column = send(SCI_GETCOLUMN, edge->caret);
    const sptr_t position = send(SCI_FINDCOLUMN, line, column);
    send(SCI_ADDSELECTION, position, position);
    send(SCI_SCROLLCARET);
}

void EditorView::expandSelectionToLine() {
    Selections s = selectionsOf(this);
    for (Sel& sel : s.list) {
        const sptr_t start = lineStart(this, lineOf(this, sel.start()));
        const sptr_t end = lineStart(this, lineOf(this, sel.end()) + 1);
        sel = {start, end};
    }
    setSelections(this, s.list, s.main);
    send(SCI_SCROLLCARET);
}

// --- Lines (E-05) ---

void EditorView::duplicateLines() {
    const Selections s = selectionsOf(this);
    // The copy goes before the original, so each selection ends up on the second copy.
    std::vector<Edit> edits;
    std::vector<sptr_t> lines;
    for (const Sel& sel : s.list) {
        if (sel.empty()) {
            const sptr_t line = lineOf(this, sel.caret);
            if (std::find(lines.begin(), lines.end(), line) != lines.end()) continue;
            lines.push_back(line);
            const sptr_t start = lineStart(this, line);
            edits.push_back({start, 0, range(this, start, lineEnd(this, line)) + '\n'});
        } else {
            edits.push_back({sel.start(), 0, range(this, sel.start(), sel.end())});
        }
    }
    applyEdits(this, edits);
    std::vector<Sel> moved;
    for (const Sel& sel : s.list) moved.push_back({mapPosition(sel.anchor, edits), mapPosition(sel.caret, edits)});
    setSelections(this, moved, s.main);
    send(SCI_SCROLLCARET);
}

void EditorView::deleteLines() {
    const Selections s = selectionsOf(this);
    const sptr_t length = send(SCI_GETLENGTH);
    const sptr_t lastLine = send(SCI_GETLINECOUNT) - 1;
    const auto blocks = lineBlocks(this, s.list);
    // Each block leaves a caret at the column of its first caret, on the line that takes its place.
    std::vector<Edit> edits;
    std::vector<std::pair<sptr_t, sptr_t>> carets;  // block's first line, column
    for (const auto& [first, last] : blocks) {
        sptr_t column = 0;
        for (const Sel& sel : s.list)
            if (lineOf(this, sel.caret) >= first && lineOf(this, sel.caret) <= last) {
                column = send(SCI_GETCOLUMN, sel.caret);
                break;
            }
        carets.emplace_back(first, column);
        if (last < lastLine) {
            const sptr_t start = lineStart(this, first);
            edits.push_back({start, lineStart(this, last + 1) - start, {}});
        } else {
            // The last line has no line break of its own: take the one before it.
            const sptr_t start = first > 0 ? lineEnd(this, first - 1) : 0;
            edits.push_back({start, length - start, {}});
        }
    }
    applyEdits(this, edits);
    std::vector<Sel> after;
    sptr_t removed = 0;
    const sptr_t lines = send(SCI_GETLINECOUNT);
    for (size_t i = 0; i < blocks.size(); ++i) {
        const sptr_t line = std::min(carets[i].first - removed, lines - 1);
        const sptr_t position = send(SCI_FINDCOLUMN, line, carets[i].second);
        if (after.empty() || after.back().caret != position) after.push_back({position, position});
        removed += blocks[i].second - blocks[i].first + 1;
    }
    setSelections(this, after, 0);
    send(SCI_SCROLLCARET);
}

void EditorView::moveLines(int direction) {
    const Selections s = selectionsOf(this);
    const auto blocks = lineBlocks(this, s.list);
    const sptr_t lastLine = send(SCI_GETLINECOUNT) - 1;
    if (direction < 0 ? blocks.front().first == 0 : blocks.back().second == lastLine) return;
    // Each block swaps places with the line next to it. The text from the first to the last line
    // of the pair keeps its length, so the other blocks do not move.
    std::vector<Edit> edits;
    std::vector<std::pair<std::pair<sptr_t, sptr_t>, sptr_t>> shifts;  // block, shift
    for (const auto& [first, last] : blocks) {
        const sptr_t blockStart = lineStart(this, first);
        const sptr_t blockEnd = lineEnd(this, last);
        const QByteArray block = range(this, blockStart, blockEnd);
        if (direction < 0) {
            const sptr_t otherStart = lineStart(this, first - 1);
            const QByteArray other = range(this, otherStart, lineEnd(this, first - 1));
            edits.push_back({otherStart, blockEnd - otherStart, block + '\n' + other});
            shifts.push_back({{first, last}, -sptr_t(other.size() + 1)});
        } else {
            const sptr_t otherEnd = lineEnd(this, last + 1);
            const QByteArray other = range(this, lineStart(this, last + 1), otherEnd);
            edits.push_back({blockStart, otherEnd - blockStart, other + '\n' + block});
            shifts.push_back({{first, last}, sptr_t(other.size() + 1)});
        }
    }
    std::vector<Sel> moved;
    for (const Sel& sel : s.list) {
        const auto lines = linesOf(this, sel);
        sptr_t shift = 0;
        for (const auto& [block, by] : shifts)
            if (lines.first >= block.first && lines.second <= block.second) shift = by;
        moved.push_back({sel.anchor + shift, sel.caret + shift});
    }
    applyEdits(this, edits);
    // A block that moved to the end left its last line break behind.
    const sptr_t length = send(SCI_GETLENGTH);
    for (Sel& sel : moved) sel = {std::min(sel.anchor, length), std::min(sel.caret, length)};
    setSelections(this, moved, s.main);
    send(SCI_SCROLLCARET);
}

void EditorView::joinLines() {
    const Selections s = selectionsOf(this);
    const sptr_t lastLine = send(SCI_GETLINECOUNT) - 1;
    // A selection within one line joins it with the next; one over several lines joins them.
    std::vector<std::pair<sptr_t, sptr_t>> blocks;
    for (const Sel& sel : s.list) {
        auto lines = linesOf(this, sel);
        if (lines.first == lines.second) lines.second = std::min(lines.first + 1, lastLine);
        blocks.push_back(lines);
    }
    std::vector<Edit> edits;
    for (const auto& [first, last] : mergeBlocks(blocks)) {
        for (sptr_t line = first; line < last; ++line) {
            const sptr_t end = lineEnd(this, line);
            const sptr_t nextText = send(SCI_GETLINEINDENTPOSITION, line + 1);
            const bool blank = end == send(SCI_GETLINEINDENTPOSITION, line) || nextText == lineEnd(this, line + 1);
            const char before = end > 0 ? char(send(SCI_GETCHARAT, end - 1)) : '\n';
            const bool space = !blank && before != ' ' && before != '\t';
            edits.push_back({end, nextText - end, space ? QByteArray(" ") : QByteArray()});
        }
    }
    if (edits.empty()) return;
    std::vector<Sel> after;
    for (const Sel& sel : s.list) {
        if (sel.empty()) {
            // At the join.
            const sptr_t join = lineEnd(this, lineOf(this, sel.caret));
            const sptr_t position = mapPosition(join, edits);
            after.push_back({position, position});
        } else {
            after.push_back({mapPosition(sel.anchor, edits), mapPosition(sel.caret, edits)});
        }
    }
    applyEdits(this, edits);
    setSelections(this, after, s.main);
}

void EditorView::insertLine(bool above) {
    const Selections s = selectionsOf(this);
    const QByteArray unit = indentUnit();
    std::vector<Edit> edits;
    std::vector<sptr_t> lines;
    for (const Sel& sel : s.list) {
        const sptr_t line = lineOf(this, sel.caret);
        if (std::find(lines.begin(), lines.end(), line) != lines.end()) continue;
        lines.push_back(line);
        QByteArray indent = indentationOf(this, line);
        if (above) {
            edits.push_back({lineStart(this, line), 0, indent + '\n'});
        } else {
            const sptr_t end = lineEnd(this, line);
            sptr_t last = end;
            while (last > lineStart(this, line) && (send(SCI_GETCHARAT, last - 1) == ' ' || send(SCI_GETCHARAT, last - 1) == '\t')) --last;
            const char opener = last > lineStart(this, line) ? char(send(SCI_GETCHARAT, last - 1)) : '\0';
            if (opener == '{' || opener == '[' || opener == '(') indent += unit;
            edits.push_back({end, 0, '\n' + indent});
        }
    }
    // Each new line's caret: after its indentation.
    std::vector<sptr_t> carets;
    {
        std::vector<Edit> sorted = edits;
        std::sort(sorted.begin(), sorted.end(), [](const Edit& a, const Edit& b) { return a.position < b.position; });
        sptr_t shift = 0;
        for (const Edit& edit : sorted) {
            const sptr_t newLineIndent = above ? edit.insert.size() - 1 : edit.insert.size();
            carets.push_back(edit.position + shift + newLineIndent);
            shift += edit.insert.size();
        }
    }
    applyEdits(this, edits);
    std::vector<Sel> after;
    for (const sptr_t c : carets) after.push_back({c, c});
    setSelections(this, after, std::min(s.main, after.size() - 1));
    send(SCI_SCROLLCARET);
}

namespace {

// Changes the indentation of the lines of every selection by one level, keeping each caret and
// selection on the same text (Scintilla's own commands select the whole lines).
void reindent(EditorView* e, int direction) {
    const Selections s = selectionsOf(e);
    const sptr_t width = e->indentWidth();
    // Each selection end as its line and its distance from the line's indentation: lines keep
    // their numbers, so the ends can be placed again afterwards.
    struct End {
        sptr_t line;
        sptr_t fromIndent;  // < 0: inside the indentation
        sptr_t fromStart;
    };
    auto endOf = [e](sptr_t position) {
        const sptr_t line = lineOf(e, position);
        return End{line, position - e->send(SCI_GETLINEINDENTPOSITION, line), position - lineStart(e, line)};
    };
    std::vector<std::pair<End, End>> ends;
    for (const Sel& sel : s.list) ends.emplace_back(endOf(sel.anchor), endOf(sel.caret));

    e->send(SCI_BEGINUNDOACTION);
    for (const auto& [first, last] : lineBlocks(e, s.list)) {
        for (sptr_t line = first; line <= last; ++line) {
            const sptr_t columns = e->send(SCI_GETLINEINDENTATION, line);
            // To the next or previous multiple of the indentation width, as Sublime does.
            const sptr_t target = direction > 0 ? (columns / width + 1) * width
                                                : std::max<sptr_t>(0, (columns - 1) / width * width);
            if (target != columns) e->send(SCI_SETLINEINDENTATION, line, target);
        }
    }
    e->send(SCI_ENDUNDOACTION);

    auto place = [e](const End& end) {
        const sptr_t indent = e->send(SCI_GETLINEINDENTPOSITION, end.line);
        if (end.fromIndent >= 0) return indent + end.fromIndent;
        return std::min(lineStart(e, end.line) + end.fromStart, indent);
    };
    std::vector<Sel> after;
    for (const auto& [anchor, caret] : ends) after.push_back({place(anchor), place(caret)});
    setSelections(e, after, s.main);
}

}  // namespace

void EditorView::indentLines() {
    reindent(this, 1);
}

void EditorView::outdentLines() {
    reindent(this, -1);
}

// --- Clipboard ---

namespace {

// The text of the last whole-line copy, to recognise it on the clipboard when pasting.
QString& lineCopy() {
    static QString text;
    return text;
}

bool allEmpty(const Selections& s) {
    return std::all_of(s.list.begin(), s.list.end(), [](const Sel& sel) { return sel.empty(); });
}

}  // namespace

void EditorView::copy() {
    const bool lines = allEmpty(selectionsOf(this));
    send(SCI_COPYALLOWLINE);
    lineCopy() = lines ? QGuiApplication::clipboard()->text() : QString();
}

void EditorView::cut() {
    const bool lines = allEmpty(selectionsOf(this));
    send(SCI_CUTALLOWLINE);
    lineCopy() = lines ? QGuiApplication::clipboard()->text() : QString();
}

void EditorView::paste() {
    const Selections s = selectionsOf(this);
    const QString clip = QGuiApplication::clipboard()->text();
    if (clip.isEmpty() || clip != lineCopy() || !allEmpty(s) || isReadOnly()) {
        send(SCI_PASTE);
        return;
    }
    // A whole line: above each caret's line, the carets staying where they were in the text.
    const QByteArray text = clip.toUtf8();
    std::vector<Edit> edits;
    std::vector<sptr_t> lines;
    for (const Sel& sel : s.list) {
        const sptr_t line = lineOf(this, sel.caret);
        if (std::find(lines.begin(), lines.end(), line) != lines.end()) continue;
        lines.push_back(line);
        edits.push_back({lineStart(this, line), 0, text});
    }
    std::vector<Sel> after;
    for (const Sel& sel : s.list) {
        const sptr_t p = mapPosition(sel.caret, edits);
        after.push_back({p, p});
    }
    applyEdits(this, edits);
    setSelections(this, after, s.main);
    send(SCI_SCROLLCARET);
}

// --- Brackets (E-06) ---

bool EditorView::typeBracket(QKeyEvent* event) {
    if (!autoClose_ || isReadOnly() || send(SCI_SELECTIONISRECTANGLE)) return false;
    if (event->modifiers() & (Qt::ControlModifier | Qt::MetaModifier)) return false;
    const Selections s = selectionsOf(this);

    if (event->key() == Qt::Key_Backspace) {
        if (event->modifiers() & (Qt::ShiftModifier | Qt::AltModifier)) return false;
        // Every caret between an empty pair: delete both halves.
        for (const Sel& sel : s.list) {
            if (!sel.empty() || sel.caret == 0) return false;
            const char before = char(send(SCI_GETCHARAT, sel.caret - 1));
            const char after = char(send(SCI_GETCHARAT, sel.caret));
            if (closerOf(before) == 0 || closerOf(before) != after) return false;
        }
        std::vector<Edit> edits;
        std::vector<Sel> after;
        for (const Sel& sel : s.list) edits.push_back({sel.caret - 1, 2, {}});
        for (const Sel& sel : s.list) {
            const sptr_t p = mapPosition(sel.caret - 1, edits);
            after.push_back({p, p});
        }
        applyEdits(this, edits);
        setSelections(this, after, s.main);
        return true;
    }

    const QString text = event->text();
    if (text.size() != 1) return false;
    const char typed = char(text.at(0).toLatin1());
    const bool quote = typed == '"' || typed == '\'' || typed == '`';
    const bool opener = closerOf(typed) != 0;
    const bool closer = typed == ')' || typed == ']' || typed == '}' || quote;
    if (!opener && !closer) return false;

    enum class Action { Plain, Pair, Wrap, Step };
    std::vector<Action> actions;
    for (const Sel& sel : s.list) {
        const char next = char(send(SCI_GETCHARAT, sel.caret));
        const char before = sel.caret > 0 ? char(send(SCI_GETCHARAT, sel.caret - 1)) : '\0';
        Action action = Action::Plain;
        if (!sel.empty()) {
            if (opener) action = Action::Wrap;
        } else if (closer && next == typed) {
            action = Action::Step;
        } else if (opener) {
            // Only before whitespace, a closing bracket or punctuation; a quote not after a word
            // (an apostrophe) or another quote.
            const bool nextFree = next == '\0' || next == ' ' || next == '\t' || next == '\n' || next == '\r' ||
                                  next == ')' || next == ']' || next == '}' || next == ',' || next == ';' || next == ':';
            const bool beforeFree = !quote || (!isWordByte(before) && before != typed);
            if (nextFree && beforeFree) action = Action::Pair;
        }
        actions.push_back(action);
    }
    if (std::all_of(actions.begin(), actions.end(), [](Action a) { return a == Action::Plain; })) return false;

    std::vector<Edit> edits;
    const QByteArray open(1, typed);
    const QByteArray close(1, closerOf(typed));
    for (size_t i = 0; i < s.list.size(); ++i) {
        const Sel& sel = s.list[i];
        switch (actions[i]) {
        case Action::Plain: edits.push_back({sel.start(), sel.end() - sel.start(), open}); break;
        case Action::Pair: edits.push_back({sel.caret, 0, open + close}); break;
        case Action::Wrap:
            edits.push_back({sel.start(), 0, open});
            edits.push_back({sel.end(), 0, close});
            break;
        case Action::Step: break;
        }
    }
    // Where each selection goes: after what was typed, or around the wrapped text.
    std::vector<Sel> after;
    for (size_t i = 0; i < s.list.size(); ++i) {
        const Sel& sel = s.list[i];
        switch (actions[i]) {
        case Action::Plain: {
            const sptr_t p = mapPosition(sel.end(), edits);
            after.push_back({p, p});
            break;
        }
        case Action::Pair: {
            const sptr_t p = mapPosition(sel.caret, edits) - 1;
            after.push_back({p, p});
            break;
        }
        case Action::Wrap: {
            // mapPosition() puts a position after text inserted at it: the start goes after the
            // opening bracket, the end after the closing one.
            const sptr_t start = mapPosition(sel.start(), edits);
            const sptr_t end = mapPosition(sel.end(), edits) - 1;
            after.push_back(sel.anchor <= sel.caret ? Sel{start, end} : Sel{end, start});
            break;
        }
        case Action::Step: {
            const sptr_t p = mapPosition(sel.caret, edits) + 1;
            after.push_back({p, p});
            break;
        }
        }
    }
    if (!edits.empty()) applyEdits(this, edits);
    setSelections(this, after, s.main);
    send(SCI_SCROLLCARET);
    return true;
}

void EditorView::highlightBraces() {
    if (!display_.matchBrackets) {  // C-06
        send(SCI_BRACEHIGHLIGHT, -1, -1);
        return;
    }
    const sptr_t caret = send(SCI_GETCURRENTPOS);
    auto isBrace = [this](sptr_t p) {
        const char c = char(send(SCI_GETCHARAT, p));
        return c == '(' || c == ')' || c == '[' || c == ']' || c == '{' || c == '}';
    };
    sptr_t brace = -1;
    if (send(SCI_GETSELECTIONEMPTY) && send(SCI_GETLENGTH) <= kBraceMatchLimit) {
        if (caret > 0 && isBrace(caret - 1)) brace = caret - 1;
        else if (isBrace(caret)) brace = caret;
    }
    const sptr_t match = brace >= 0 ? send(SCI_BRACEMATCH, brace, 0) : -1;
    if (match >= 0) send(SCI_BRACEHIGHLIGHT, brace, match);
    else send(SCI_BRACEHIGHLIGHT, -1, -1);
}

bool EditorView::goToMatchingBracket() {
    const sptr_t caret = send(SCI_GETCURRENTPOS);
    for (const sptr_t at : {caret, caret - 1}) {
        if (at < 0) continue;
        const sptr_t match = send(SCI_BRACEMATCH, at, 0);
        if (match < 0) continue;
        // Outside the other bracket when coming from outside, inside when coming from inside:
        // "|(…)" ↔ "(…)|" and "(|…)" ↔ "(…|)".
        const sptr_t target = at == caret ? match + 1 : match;
        send(SCI_SETEMPTYSELECTION, target);
        send(SCI_SCROLLCARET);
        return true;
    }
    return false;
}

// --- Folding (E-07) ---

namespace {

// The fold header of the block around `line`: the line itself if it starts an open block, else
// the block that contains it.
sptr_t foldHeader(const ScintillaEditBase* e, sptr_t line, bool expanded) {
    const bool header = e->send(SCI_GETFOLDLEVEL, line) & SC_FOLDLEVELHEADERFLAG;
    if (header && bool(e->send(SCI_GETFOLDEXPANDED, line)) == expanded) return line;
    for (sptr_t parent = e->send(SCI_GETFOLDPARENT, line); parent >= 0; parent = e->send(SCI_GETFOLDPARENT, parent))
        if (bool(e->send(SCI_GETFOLDEXPANDED, parent)) == expanded) return parent;
    return -1;
}

}  // namespace

void EditorView::fold() {
    const sptr_t line = lineOf(this, send(SCI_GETCURRENTPOS));
    send(SCI_COLOURISE, 0, lineStart(this, line + 1));  // fold levels come from the lexer
    foldPending();
    const sptr_t header = foldHeader(this, line, true);
    if (header < 0) return;
    send(SCI_FOLDLINE, header, SC_FOLDACTION_CONTRACT);
    if (header != line) send(SCI_SETEMPTYSELECTION, lineEnd(this, header));
}

void EditorView::unfold() {
    foldPending();
    const sptr_t line = lineOf(this, send(SCI_GETCURRENTPOS));
    const sptr_t header = foldHeader(this, line, false);
    if (header >= 0) send(SCI_FOLDLINE, header, SC_FOLDACTION_EXPAND);
}

void EditorView::foldAll() {
    foldPending();
    send(SCI_FOLDALL, SC_FOLDACTION_CONTRACT);
    send(SCI_SCROLLCARET);
}

void EditorView::unfoldAll() {
    send(SCI_FOLDALL, SC_FOLDACTION_EXPAND);
    send(SCI_SCROLLCARET);
}

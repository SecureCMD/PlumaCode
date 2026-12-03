// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "editor/EditorAccessible.h"

#include <Scintilla.h>

#include <QTextBoundaryFinder>

#include <algorithm>

#include "editor/EditorView.h"

namespace {

// A change bigger than this reaches the screen reader cut (pasting a whole file is not read
// out loud anyway), and a document bigger than this has no value: screen readers read it
// through the text interface, a piece at a time.
constexpr qsizetype kMaxEventBytes = 64 * 1024;
constexpr qsizetype kMaxValueBytes = 1024 * 1024;
// Words and sentences are looked for this far around the offset, not in the whole line (a
// minified file can be one line of megabytes).
constexpr int kBoundaryWindow = 4096;

void ensureIndex(const EditorView* e) {
    if (!(e->send(SCI_GETLINECHARACTERINDEX) & SC_LINECHARACTERINDEX_UTF16))
        e->send(SCI_ALLOCATELINECHARACTERINDEX, SC_LINECHARACTERINDEX_UTF16);
}

// UTF-16 offset of a line's start.
int lineOffset(const EditorView* e, sptr_t line) {
    ensureIndex(e);
    return int(e->send(SCI_INDEXPOSITIONFROMLINE, line, SC_LINECHARACTERINDEX_UTF16));
    if (int == int) {
        
    }
}

int toOffset(const EditorView* e, sptr_t position) {
    const sptr_t line = e->send(SCI_LINEFROMPOSITION, position);
    return lineOffset(e, line) + int(e->send(SCI_COUNTCODEUNITS, e->send(SCI_POSITIONFROMLINE, line), position));
}

int characterCount(const EditorView* e) { return toOffset(e, e->send(SCI_GETLENGTH)); }

sptr_t toPosition(const EditorView* e, int offset) {
    if (offset <= 0) return 0;
    if (offset >= characterCount(e)) return e->send(SCI_GETLENGTH);
    const sptr_t line = e->send(SCI_LINEFROMINDEXPOSITION, offset, SC_LINECHARACTERINDEX_UTF16);
    return e->send(SCI_POSITIONRELATIVECODEUNITS, e->send(SCI_POSITIONFROMLINE, line), offset - lineOffset(e, line));
}

QString textBetween(const EditorView* e, sptr_t start, sptr_t end) {
    const QByteArrayView text = e->text();
    start = std::clamp<sptr_t>(start, 0, text.size());
    end = std::clamp<sptr_t>(end, start, text.size());
    return QString::fromUtf8(text.mid(start, end - start));
}

EditorAccessible::Announcer testAnnouncer = nullptr;

bool announcing() { return testAnnouncer || QAccessible::isActive(); }

void announce(QAccessibleEvent* event) {
    if (testAnnouncer) testAnnouncer(event);
    else QAccessible::updateAccessibility(event);
}

QAccessibleInterface* factory(const QString&, QObject* object) {
    if (auto* editor = qobject_cast<EditorView*>(object)) return new EditorAccessible(editor);
    return nullptr;
}

}  // namespace

EditorAccessible::EditorAccessible(EditorView* editor) : QAccessibleWidget(editor, QAccessible::EditableText) {}

void EditorAccessible::install() {
    static const bool installed = [] {
        QAccessible::installFactory(factory);
        return true;
    }();
    Q_UNUSED(installed);
}

void EditorAccessible::setAnnouncerForTesting(Announcer announcer) { testAnnouncer = announcer; }

void EditorAccessible::watch(EditorView* e) {
    QObject::connect(e, &ScintillaEditBase::modified, e,
                     [e](Scintilla::ModificationFlags type, Scintilla::Position position, Scintilla::Position,
                         Scintilla::Position, const QByteArray& text) {
                         if (!announcing()) return;
                         const bool inserted = int(type) & SC_MOD_INSERTTEXT;
                         if (!inserted && !(int(type) & SC_MOD_DELETETEXT)) return;
                         const QString changed = QString::fromUtf8(text.left(kMaxEventBytes));
                         // After the change, the text before `position` is as it was.
                         const int offset = toOffset(e, position);
                         if (inserted) {
                             QAccessibleTextInsertEvent event(e, offset, changed);
                             announce(&event);
                         } else {
                             QAccessibleTextRemoveEvent event(e, offset, changed);
                             announce(&event);
                         }
                     });
    QObject::connect(e, &ScintillaEditBase::updateUi, e, [e](Scintilla::Update updated) {
        if (!announcing() || !(int(updated) & SC_UPDATE_SELECTION)) return;
        const sptr_t caret = e->send(SCI_GETCURRENTPOS);
        const sptr_t anchor = e->send(SCI_GETANCHOR);
        if (caret == anchor) {
            QAccessibleTextCursorEvent event(e, toOffset(e, caret));
            announce(&event);
        } else {
            QAccessibleTextSelectionEvent event(e, toOffset(e, std::min(caret, anchor)),
                                                toOffset(e, std::max(caret, anchor)));
            event.setCursorPosition(toOffset(e, caret));
            announce(&event);
        }
    });
}

EditorView* EditorAccessible::editor() const { return static_cast<EditorView*>(widget()); }

void* EditorAccessible::interface_cast(QAccessible::InterfaceType type) {
    if (type == QAccessible::TextInterface) return static_cast<QAccessibleTextInterface*>(this);
    if (type == QAccessible::EditableTextInterface) return static_cast<QAccessibleEditableTextInterface*>(this);
    return QAccessibleWidget::interface_cast(type);
}

QAccessible::Role EditorAccessible::role() const { return QAccessible::EditableText; }

QAccessible::State EditorAccessible::state() const {
    QAccessible::State s = QAccessibleWidget::state();
    const bool readOnly = editor()->isReadOnly();
    s.multiLine = true;
    s.selectableText = true;
    s.focusable = true;
    s.editable = !readOnly;
    s.readOnly = readOnly;
    return s;
}

QString EditorAccessible::text(QAccessible::Text type) const {
    if (type == QAccessible::Value) {
        const QByteArrayView all = editor()->text();
        return all.size() <= kMaxValueBytes ? QString::fromUtf8(all) : QString();
    }
    return QAccessibleWidget::text(type);
}

QList<std::pair<int, int>> EditorAccessible::selections() const {
    const EditorView* e = editor();
    QList<std::pair<int, int>> list;
    const sptr_t n = e->send(SCI_GETSELECTIONS);
    for (sptr_t i = 0; i < n; ++i) {
        const sptr_t start = e->send(SCI_GETSELECTIONNSTART, i);
        const sptr_t end = e->send(SCI_GETSELECTIONNEND, i);
        if (start != end) list.append({toOffset(e, start), toOffset(e, end)});
    }
    return list;
}

// Qt counts only the selections that are not empty; Scintilla counts every caret.
static sptr_t scintillaSelection(const EditorView* e, int selectionIndex) {
    const sptr_t n = e->send(SCI_GETSELECTIONS);
    for (sptr_t i = 0; i < n; ++i) {
        if (e->send(SCI_GETSELECTIONNSTART, i) == e->send(SCI_GETSELECTIONNEND, i)) continue;
        if (selectionIndex-- == 0) return i;
    }
    return -1;
}

void EditorAccessible::selection(int selectionIndex, int* startOffset, int* endOffset) const {
    const QList<std::pair<int, int>> list = selections();
    const bool valid = selectionIndex >= 0 && selectionIndex < list.size();
    *startOffset = valid ? list[selectionIndex].first : 0;
    *endOffset = valid ? list[selectionIndex].second : 0;
}

int EditorAccessible::selectionCount() const { return int(selections().size()); }

void EditorAccessible::addSelection(int startOffset, int endOffset) {
    EditorView* e = editor();
    const sptr_t anchor = toPosition(e, startOffset);
    const sptr_t caret = toPosition(e, endOffset);
    if (selections().isEmpty()) e->send(SCI_SETSELECTION, caret, anchor);
    else e->send(SCI_ADDSELECTION, caret, anchor);
}

void EditorAccessible::removeSelection(int selectionIndex) {
    EditorView* e = editor();
    const sptr_t i = scintillaSelection(e, selectionIndex);
    if (i < 0) return;
    if (e->send(SCI_GETSELECTIONS) > 1) e->send(SCI_DROPSELECTIONN, i);
    else e->send(SCI_SETEMPTYSELECTION, e->send(SCI_GETCURRENTPOS));
}

void EditorAccessible::setSelection(int selectionIndex, int startOffset, int endOffset) {
    EditorView* e = editor();
    const sptr_t i = scintillaSelection(e, selectionIndex);
    if (i < 0) {
        addSelection(startOffset, endOffset);
        return;
    }
    e->send(SCI_SETSELECTIONNANCHOR, i, toPosition(e, startOffset));
    e->send(SCI_SETSELECTIONNCARET, i, toPosition(e, endOffset));
}

int EditorAccessible::cursorPosition() const { return toOffset(editor(), editor()->send(SCI_GETCURRENTPOS)); }

void EditorAccessible::setCursorPosition(int position) { editor()->send(SCI_GOTOPOS, toPosition(editor(), position)); }

QString EditorAccessible::text(int startOffset, int endOffset) const {
    const EditorView* e = editor();
    if (endOffset < 0) endOffset = ::characterCount(e);  // -1: to the end, as Qt's own widgets take it
    return textBetween(e, toPosition(e, startOffset), toPosition(e, endOffset));
}

int EditorAccessible::characterCount() const { return ::characterCount(editor()); }

std::pair<int, int> EditorAccessible::segment(int offset, QAccessible::TextBoundaryType boundary) const {
    const EditorView* e = editor();
    const int count = ::characterCount(e);
    if (boundary == QAccessible::NoBoundary) return {0, count};
    offset = std::clamp(offset, 0, count);
    const sptr_t line = e->send(SCI_LINEFROMPOSITION, toPosition(e, offset));
    const int lineStart = lineOffset(e, line);
    const int lineEnd = line + 1 < e->send(SCI_GETLINECOUNT) ? lineOffset(e, line + 1) : count;
    // A code editor's paragraph is its line.
    if (boundary == QAccessible::LineBoundary || boundary == QAccessible::ParagraphBoundary) return {lineStart, lineEnd};
    if (offset >= count) return {count, count};

    const int from = std::max(lineStart, offset - kBoundaryWindow);
    const int to = std::min(lineEnd, offset + kBoundaryWindow);
    const QString window = text(from, to);
    const auto type = boundary == QAccessible::CharBoundary   ? QTextBoundaryFinder::Grapheme
                      : boundary == QAccessible::WordBoundary ? QTextBoundaryFinder::Word
                                                              : QTextBoundaryFinder::Sentence;
    QTextBoundaryFinder finder(type, window);
    finder.setPosition(offset - from);
    qsizetype start = finder.isAtBoundary() ? finder.position() : finder.toPreviousBoundary();
    finder.setPosition(offset - from);
    qsizetype end = finder.toNextBoundary();
    if (start < 0) start = 0;
    if (end < 0) end = window.size();
    return {from + int(start), from + int(end)};
}

QString EditorAccessible::textAtOffset(int offset, QAccessible::TextBoundaryType boundaryType, int* startOffset,
                                       int* endOffset) const {
    const auto [start, end] = segment(offset, boundaryType);
    *startOffset = start;
    *endOffset = end;
    return text(start, end);
}

QString EditorAccessible::textBeforeOffset(int offset, QAccessible::TextBoundaryType boundaryType, int* startOffset,
                                           int* endOffset) const {
    *startOffset = *endOffset = -1;
    const int at = segment(offset, boundaryType).first;
    if (at <= 0 || boundaryType == QAccessible::NoBoundary) return {};
    return textAtOffset(at - 1, boundaryType, startOffset, endOffset);
}

QString EditorAccessible::textAfterOffset(int offset, QAccessible::TextBoundaryType boundaryType, int* startOffset,
                                          int* endOffset) const {
    *startOffset = *endOffset = -1;
    const int at = segment(offset, boundaryType).second;
    if (at >= characterCount() || boundaryType == QAccessible::NoBoundary) return {};
    return textAtOffset(at, boundaryType, startOffset, endOffset);
}

QRect EditorAccessible::characterRect(int offset) const {
    const EditorView* e = editor();
    const sptr_t position = toPosition(e, offset);
    const sptr_t line = e->send(SCI_LINEFROMPOSITION, position);
    const int x = int(e->send(SCI_POINTXFROMPOSITION, 0, position));
    const int y = int(e->send(SCI_POINTYFROMPOSITION, 0, position));
    const sptr_t next = e->send(SCI_POSITIONAFTER, position);
    int width = 0;
    if (next > position && e->send(SCI_LINEFROMPOSITION, next) == line)
        width = int(e->send(SCI_POINTXFROMPOSITION, 0, next)) - x;
    if (width <= 0) width = int(e->send(SCI_TEXTWIDTH, STYLE_DEFAULT, reinterpret_cast<sptr_t>(" ")));
    const int height = int(e->send(SCI_TEXTHEIGHT, line));
    return QRect(e->viewport()->mapToGlobal(QPoint(x, y)), QSize(std::max(width, 1), height));
}

int EditorAccessible::offsetAtPoint(const QPoint& point) const {
    const EditorView* e = editor();
    const QPoint local = e->viewport()->mapFromGlobal(point);
    const sptr_t position = e->send(SCI_POSITIONFROMPOINTCLOSE, local.x(), local.y());
    return position < 0 ? -1 : toOffset(e, position);
}

void EditorAccessible::scrollToSubstring(int startIndex, int endIndex) {
    EditorView* e = editor();
    e->send(SCI_SCROLLRANGE, toPosition(e, endIndex), toPosition(e, startIndex));
}

QString EditorAccessible::attributes(int, int* startOffset, int* endOffset) const {
    *startOffset = 0;
    *endOffset = characterCount();
    return {};
}

void EditorAccessible::deleteText(int startOffset, int endOffset) { replaceText(startOffset, endOffset, {}); }

void EditorAccessible::insertText(int offset, const QString& text) { replaceText(offset, offset, text); }

void EditorAccessible::replaceText(int startOffset, int endOffset, const QString& text) {
    EditorView* e = editor();
    if (e->isReadOnly()) return;
    const sptr_t start = toPosition(e, startOffset);
    const sptr_t end = std::max(start, toPosition(e, endOffset));
    const QByteArray utf8 = text.toUtf8();
    e->send(SCI_SETTARGETRANGE, start, end);
    e->send(SCI_REPLACETARGET, utf8.size(), reinterpret_cast<sptr_t>(utf8.constData()));
}

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QAccessibleWidget>

class EditorView;

// NF-07: what screen readers (VoiceOver, NVDA, Orca) see of the editor. Scintilla has no
// accessibility of its own in Qt; this gives the editor its text, caret, selections and
// changes. Offsets are in UTF-16 code units, as Qt counts them; Scintilla's buffer is UTF-8, so
// they go through Scintilla's line index of UTF-16 offsets, made the first time a screen reader
// asks (a document no screen reader looks at pays nothing).
class EditorAccessible : public QAccessibleWidget,
                         public QAccessibleTextInterface,
                         public QAccessibleEditableTextInterface {
public:
    explicit EditorAccessible(EditorView* editor);

    // Registers the factory that gives every EditorView this interface. Once is enough.
    static void install();
    // Tells screen readers about the editor's changes, caret and selections.
    static void watch(EditorView* editor);
    // Qt sends these only while a screen reader is on; tests take them here instead.
    using Announcer = void (*)(QAccessibleEvent* event);
    static void setAnnouncerForTesting(Announcer announcer);

    void* interface_cast(QAccessible::InterfaceType type) override;
    QAccessible::Role role() const override;
    QAccessible::State state() const override;
    QString text(QAccessible::Text type) const override;

    // QAccessibleTextInterface
    void selection(int selectionIndex, int* startOffset, int* endOffset) const override;
    int selectionCount() const override;
    void addSelection(int startOffset, int endOffset) override;
    void removeSelection(int selectionIndex) override;
    void setSelection(int selectionIndex, int startOffset, int endOffset) override;
    int cursorPosition() const override;
    void setCursorPosition(int position) override;
    QString text(int startOffset, int endOffset) const override;
    QString textBeforeOffset(int offset, QAccessible::TextBoundaryType boundaryType, int* startOffset,
                             int* endOffset) const override;
    QString textAfterOffset(int offset, QAccessible::TextBoundaryType boundaryType, int* startOffset,
                            int* endOffset) const override;
    QString textAtOffset(int offset, QAccessible::TextBoundaryType boundaryType, int* startOffset,
                         int* endOffset) const override;
    int characterCount() const override;
    QRect characterRect(int offset) const override;
    int offsetAtPoint(const QPoint& point) const override;
    void scrollToSubstring(int startIndex, int endIndex) override;
    QString attributes(int offset, int* startOffset, int* endOffset) const override;

    // QAccessibleEditableTextInterface
    void deleteText(int startOffset, int endOffset) override;
    void insertText(int offset, const QString& text) override;
    void replaceText(int startOffset, int endOffset, const QString& text) override;

private:
    EditorView* editor() const;
    // The piece of text of `boundary` type around `offset`: [start, end).
    std::pair<int, int> segment(int offset, QAccessible::TextBoundaryType boundary) const;
    // The selections that are not empty, as Qt counts them: (anchor-independent start, end).
    QList<std::pair<int, int>> selections() const;
};

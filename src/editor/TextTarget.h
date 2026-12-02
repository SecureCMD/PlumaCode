// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QList>
#include <QMetaObject>

#include <functional>
#include <utility>

#include "core/TextSearch.h"

class QObject;
class QWidget;

// What the find and go-to-line bars need from an editor, whichever kind it is: the code editor
// (EditorView) or the Markdown view. Positions are byte offsets into the UTF-8 text.
class TextTarget {
public:
    virtual ~TextTarget() = default;

    virtual QWidget* widget() = 0;
    // The text as UTF-8 with '\n' line endings, valid until the next change.
    virtual QByteArrayView text() = 0;
    virtual bool isReadOnly() const = 0;

    // The main selection (start <= end) and the number of selections.
    virtual plumacode::TextRange selection() const = 0;
    virtual int selectionCount() const = 0;
    // Selects `range` (caret at its end) and scrolls it into view.
    virtual void select(plumacode::TextRange range) = 0;
    // Selects every range as multiple selections; false if the editor cannot.
    virtual bool selectAll(const QList<plumacode::TextRange>& ranges) = 0;
    // Position of the character after `position`.
    virtual qsizetype positionAfter(qsizetype position) = 0;
    // Replaces ranges (in order, not overlapping) as one undo step.
    virtual void replace(const QList<std::pair<plumacode::TextRange, QByteArray>>& edits) = 0;

    // Marks find matches in `visible` (the rest of that range is cleared).
    virtual void setFindHighlights(plumacode::TextRange visible, const QList<plumacode::TextRange>& matches) = 0;
    virtual void clearFindHighlights() = 0;
    // Byte range of the lines on screen.
    virtual plumacode::TextRange visibleRange() = 0;

    // Go to line (B-02): 1-based line and column.
    virtual qsizetype lineCount() const = 0;
    virtual void goToLine(qsizetype line, qsizetype column) = 0;
    struct ViewState {
        qsizetype anchor = 0;
        qsizetype caret = 0;
        qsizetype scroll = 0;
    };
    virtual ViewState viewState() const = 0;
    virtual void restoreViewState(const ViewState& state) = 0;

    // Calls the functions when the text changes, the view scrolls or the selection moves.
    struct Callbacks {
        std::function<void()> contentChanged;
        std::function<void()> scrolled;
        std::function<void()> selectionChanged;
    };
    virtual QList<QMetaObject::Connection> watch(QObject* receiver, const Callbacks& callbacks) = 0;
};

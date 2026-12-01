// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QByteArray>
#include <QPointer>

#include <vector>

#include "editor/TextTarget.h"

namespace plumamd {
class MarkdownView;
}

// The Markdown view as a TextTarget, so that find, replace and go to line work in it too.
// The view holds UTF-16 text; this keeps a UTF-8 copy (made when it is first needed after a
// change) and converts positions between the two.
class MarkdownTarget : public TextTarget {
public:
    explicit MarkdownTarget(plumamd::MarkdownView* view);

    QWidget* widget() override;
    QByteArrayView text() override;
    bool isReadOnly() const override;
    plumacode::TextRange selection() const override;
    int selectionCount() const override { return 1; }
    void select(plumacode::TextRange range) override;
    bool selectAll(const QList<plumacode::TextRange>&) override { return false; }  // one selection only
    qsizetype positionAfter(qsizetype position) override;
    void replace(const QList<std::pair<plumacode::TextRange, QByteArray>>& edits) override;
    void setFindHighlights(plumacode::TextRange visible, const QList<plumacode::TextRange>& matches) override;
    void clearFindHighlights() override;
    plumacode::TextRange visibleRange() override;
    qsizetype lineCount() const override;
    void goToLine(qsizetype line, qsizetype column) override;
    ViewState viewState() const override;
    void restoreViewState(const ViewState& state) override;
    QList<QMetaObject::Connection> watch(QObject* receiver, const Callbacks& callbacks) override;

    // Position conversions (bytes of the UTF-8 text <-> positions in the QTextDocument).
    qsizetype toDocument(qsizetype byte) const;
    qsizetype toByte(qsizetype position) const;

private:
    void refresh() const;

    QPointer<plumamd::MarkdownView> view_;
    mutable QByteArray utf8_;
    mutable bool stale_ = true;
    mutable bool ascii_ = true;
    // Every kStep bytes: the document position there (only for text that is not ASCII).
    mutable std::vector<qsizetype> checkpoints_;
};

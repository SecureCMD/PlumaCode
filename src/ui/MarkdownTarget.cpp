// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/MarkdownTarget.h"

#include <QAbstractTextDocumentLayout>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextDocument>

#include <algorithm>

#include "markdown/MarkdownView.h"

using plumacode::TextRange;

namespace {

constexpr qsizetype kStep = 1024;

// UTF-16 units of the UTF-8 character starting with `lead`, and its length in bytes.
std::pair<int, int> charSize(unsigned char lead) {
    if (lead >= 0xF0) return {2, 4};
    if (lead >= 0xE0) return {1, 3};
    if (lead >= 0xC0) return {1, 2};
    return {1, 1};
}

}  // namespace

MarkdownTarget::MarkdownTarget(plumamd::MarkdownView* view) : view_(view) {
    QObject::connect(view->document(), &QTextDocument::contentsChanged, view, [this] { stale_ = true; });
}

QWidget* MarkdownTarget::widget() {
    return view_;
}

void MarkdownTarget::refresh() const {
    if (!stale_ || !view_) return;
    utf8_ = view_->text().toUtf8();
    ascii_ = std::all_of(utf8_.cbegin(), utf8_.cend(), [](char c) { return static_cast<unsigned char>(c) < 0x80; });
    checkpoints_.clear();
    if (!ascii_) {
        checkpoints_.reserve(size_t(utf8_.size() / kStep + 1));
        // checkpoints_[k]: UTF-16 units before the character that contains byte k * kStep.
        qsizetype units = 0;
        for (qsizetype byte = 0; byte < utf8_.size();) {
            const auto [u, length] = charSize(static_cast<unsigned char>(utf8_[byte]));
            while (qsizetype(checkpoints_.size()) * kStep < byte + length) checkpoints_.push_back(units);
            units += u;
            byte += length;
        }
    }
    stale_ = false;
}

qsizetype MarkdownTarget::toDocument(qsizetype byte) const {
    refresh();
    byte = std::clamp<qsizetype>(byte, 0, utf8_.size());
    if (ascii_ || checkpoints_.empty()) return byte;
    const qsizetype index = std::min<qsizetype>(byte / kStep, qsizetype(checkpoints_.size()) - 1);
    qsizetype units = checkpoints_[size_t(index)];
    // Back to the start of the character that contains the checkpoint, then forward.
    qsizetype at = index * kStep;
    while (at > 0 && (static_cast<unsigned char>(utf8_[at]) & 0xC0) == 0x80) --at;
    while (at < byte) {
        const auto [u, length] = charSize(static_cast<unsigned char>(utf8_[at]));
        units += u;
        at += length;
    }
    return units;
}

qsizetype MarkdownTarget::toByte(qsizetype position) const {
    refresh();
    if (ascii_ || checkpoints_.empty()) return std::clamp<qsizetype>(position, 0, utf8_.size());
    // The last checkpoint at or before the position, then forward.
    const auto it = std::upper_bound(checkpoints_.cbegin(), checkpoints_.cend(), position);
    const qsizetype index = std::max<qsizetype>(0, (it - checkpoints_.cbegin()) - 1);
    qsizetype units = checkpoints_[size_t(index)];
    qsizetype at = index * kStep;
    while (at > 0 && (static_cast<unsigned char>(utf8_[at]) & 0xC0) == 0x80) --at;
    while (at < utf8_.size() && units < position) {
        const auto [u, length] = charSize(static_cast<unsigned char>(utf8_[at]));
        units += u;
        at += length;
    }
    return at;
}

QByteArrayView MarkdownTarget::text() {
    refresh();
    return utf8_;
}

bool MarkdownTarget::isReadOnly() const {
    return !view_ || view_->isReadOnly();
}

TextRange MarkdownTarget::selection() const {
    if (!view_) return {};
    const QTextCursor c = view_->textCursor();
    return {toByte(c.selectionStart()), toByte(c.selectionEnd())};
}

void MarkdownTarget::select(TextRange range) {
    if (!view_) return;
    QTextCursor c = view_->textCursor();
    c.setPosition(int(toDocument(range.start)));
    c.setPosition(int(toDocument(range.end)), QTextCursor::KeepAnchor);
    view_->setTextCursor(c);
    view_->ensureCursorVisible();
}

qsizetype MarkdownTarget::positionAfter(qsizetype position) {
    refresh();
    if (position >= utf8_.size()) return utf8_.size();
    return position + charSize(static_cast<unsigned char>(utf8_[position])).second;
}

void MarkdownTarget::replace(const QList<std::pair<TextRange, QByteArray>>& edits) {
    if (!view_ || edits.isEmpty()) return;
    // Positions first: each edit makes the UTF-8 copy stale.
    QList<std::pair<int, int>> ranges;
    for (const auto& [range, with] : edits) ranges.append({int(toDocument(range.start)), int(toDocument(range.end))});
    QTextCursor c(view_->document());
    c.beginEditBlock();
    for (qsizetype i = edits.size() - 1; i >= 0; --i) {
        c.setPosition(ranges[i].first);
        c.setPosition(ranges[i].second, QTextCursor::KeepAnchor);
        c.insertText(QString::fromUtf8(edits[i].second));
    }
    c.endEditBlock();
}

void MarkdownTarget::setFindHighlights(TextRange visible, const QList<TextRange>& matches) {
    if (!view_) return;
    QColor colour = view_->palette().color(QPalette::Highlight);
    colour.setAlpha(90);
    QList<QTextEdit::ExtraSelection> selections;
    for (const TextRange& m : matches) {
        if (m.end <= m.start || m.end <= visible.start || m.start >= visible.end) continue;
        QTextEdit::ExtraSelection s;
        s.cursor = QTextCursor(view_->document());
        s.cursor.setPosition(int(toDocument(m.start)));
        s.cursor.setPosition(int(toDocument(m.end)), QTextCursor::KeepAnchor);
        s.format.setBackground(colour);
        selections.append(s);
    }
    view_->setExtraSelections(selections);
}

void MarkdownTarget::clearFindHighlights() {
    if (view_) view_->setExtraSelections({});
}

TextRange MarkdownTarget::visibleRange() {
    if (!view_) return {};
    const QRect r = view_->viewport()->rect();
    const int first = view_->cursorForPosition(r.topLeft()).block().position();
    const QTextBlock last = view_->cursorForPosition(r.bottomRight()).block();
    return {toByte(first), toByte(last.position() + last.length() - 1)};
}

qsizetype MarkdownTarget::lineCount() const {
    return view_ ? view_->document()->blockCount() : 0;
}

void MarkdownTarget::goToLine(qsizetype line, qsizetype column) {
    if (!view_) return;
    const QTextBlock block = view_->document()->findBlockByNumber(int(std::clamp<qsizetype>(line - 1, 0, lineCount() - 1)));
    QTextCursor c(block);
    c.setPosition(block.position() + int(std::clamp<qsizetype>(column - 1, 0, block.length() - 1)));
    view_->setTextCursor(c);
    // The line in the middle of the view.
    const QRectF box = view_->document()->documentLayout()->blockBoundingRect(block);
    view_->verticalScrollBar()->setValue(int(box.top() - view_->viewport()->height() / 2.0));
}

TextTarget::ViewState MarkdownTarget::viewState() const {
    if (!view_) return {};
    const QTextCursor c = view_->textCursor();
    return {c.anchor(), c.position(), view_->verticalScrollBar()->value()};
}

void MarkdownTarget::restoreViewState(const ViewState& state) {
    if (!view_) return;
    QTextCursor c = view_->textCursor();
    c.setPosition(int(state.anchor));
    c.setPosition(int(state.caret), QTextCursor::KeepAnchor);
    view_->setTextCursor(c);
    view_->verticalScrollBar()->setValue(int(state.scroll));
}

QList<QMetaObject::Connection> MarkdownTarget::watch(QObject* receiver, const Callbacks& callbacks) {
    QList<QMetaObject::Connection> list;
    if (!view_) return list;
    list << QObject::connect(view_->document(), &QTextDocument::contentsChanged, receiver, [callbacks] {
        if (callbacks.contentChanged) callbacks.contentChanged();
    });
    list << QObject::connect(view_->verticalScrollBar(), &QScrollBar::valueChanged, receiver, [callbacks] {
        if (callbacks.scrolled) callbacks.scrolled();
    });
    list << QObject::connect(view_, &QTextEdit::cursorPositionChanged, receiver, [callbacks] {
        if (callbacks.selectionChanged) callbacks.selectionChanged();
    });
    return list;
}

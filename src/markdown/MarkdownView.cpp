// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "markdown/MarkdownView.h"

#include <QApplication>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QMimeData>
#include <QMouseEvent>
#include <QScrollBar>
#include <QTextBlock>

#include "markdown/MdLayout.h"

namespace plumamd {

MarkdownView::MarkdownView(QWidget* parent) : QTextEdit(parent) {
    setAcceptRichText(false);
    setLineWrapMode(QTextEdit::NoWrap);  // wrapping is done by MdLayout
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    QFont text = QApplication::font();
    text.setPointSizeF(15);
    QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    mono.setPointSizeF(13);
    document()->setDefaultFont(text);

    layout_ = new MdLayout(document());
    layout_->setFonts(text, mono);
    layout_->setColors(palette());
    document()->setDocumentLayout(layout_);

    connect(this, &QTextEdit::cursorPositionChanged, this, &MarkdownView::updateActiveRange);
    connect(this, &QTextEdit::selectionChanged, this, &MarkdownView::updateActiveRange);
}

bool MarkdownView::openFile(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return false;
    layout_->setBaseDirectory(QFileInfo(path).absolutePath());
    setPlainText(QString::fromUtf8(file.readAll()));
    document()->setModified(false);
    moveCursor(QTextCursor::Start);
    return true;
}

void MarkdownView::setSourceMode(bool on) {
    layout_->setSourceMode(on);
    ensureCursorVisible();
}

bool MarkdownView::sourceMode() const {
    return layout_->sourceMode();
}

void MarkdownView::updateActiveRange() {
    const QTextCursor cursor = textCursor();
    const QTextBlock first = document()->findBlock(cursor.selectionStart());
    const QTextBlock last = document()->findBlock(cursor.selectionEnd());
    layout_->setActiveRange(first.position(), last.position() + last.length() - 1);
}

void MarkdownView::resizeEvent(QResizeEvent* event) {
    QTextEdit::resizeEvent(event);
    layout_->setViewportWidth(viewport()->width());
}

void MarkdownView::changeEvent(QEvent* event) {
    QTextEdit::changeEvent(event);
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::ApplicationPaletteChange) {
        layout_->setColors(palette());
    }
}

void MarkdownView::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        const QPointF docPos = event->position() + QPointF(horizontalScrollBar()->value(),
                                                           verticalScrollBar()->value());
        const int block = layout_->taskBlockAt(docPos);
        if (block >= 0) {
            toggleTask(block);
            event->accept();
            return;
        }
    }
    QTextEdit::mousePressEvent(event);
}

void MarkdownView::toggleTask(int blockNumber) {
    const LineInfo* info = layout_->lineInfo(blockNumber);
    if (info == nullptr || info->taskBoxStart < 0) return;
    const QTextBlock block = document()->findBlockByNumber(blockNumber);
    // Replace exactly the character inside "[ ]": a normal, undoable edit of one byte.
    QTextCursor cursor(block);
    cursor.setPosition(block.position() + info->taskBoxStart + 1);
    cursor.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor);
    cursor.insertText(info->taskChecked ? QStringLiteral(" ") : QStringLiteral("x"));
}

void MarkdownView::insertFromMimeData(const QMimeData* source) {
    // Markdown is plain text: never insert rich text.
    if (source->hasText()) insertPlainText(source->text());
}

}  // namespace plumamd

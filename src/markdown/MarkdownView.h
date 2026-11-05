// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#pragma once

#include <QTextEdit>

#include "core/TextFile.h"

namespace plumamd {

class MdLayout;

// Markdown live-preview editor: a QTextEdit whose document holds the raw Markdown text and
// whose layout is MdLayout.
class MarkdownView : public QTextEdit {
    Q_OBJECT

public:
    explicit MarkdownView(QWidget* parent = nullptr);

    // The first time a line needs a fallback font (CJK, emoji…) the platform looks it up, which
    // can take tens of milliseconds. Call this early (e.g. when a Markdown file is about to be
    // opened) to do that work on a background thread. Returns immediately.
    static void prepareFontsInBackground();

    // Opens and saves files byte-exactly: encoding, BOM and line endings are kept (MD-04, F-03).
    bool openFile(const QString& path, QString* error = nullptr);
    bool saveFile(const QString& path, QString* error = nullptr);
    const plumacode::TextFormat& textFormat() const { return format_; }
    QString filePath() const { return filePath_; }

    // MD-10: pasted images are saved in this folder, relative to the document (default
    // "attachments"), and linked from the text.
    void setAttachmentsFolder(const QString& folder) { attachmentsFolder_ = folder; }
    QString attachmentsFolder() const { return attachmentsFolder_; }

    // The document text exactly as it will be saved ('\n' line endings). Unlike
    // QTextDocument::toPlainText(), non-breaking spaces are kept.
    QString text() const;

    void setSourceMode(bool on);
    bool sourceMode() const;
    MdLayout* mdLayout() const { return layout_; }
    void toggleTask(int blockNumber);

    // Markdown editing commands (also bound to keys, see keyPressEvent). Each one is a single
    // undo step.
    void toggleBold() { toggleWrap(QStringLiteral("**")); }   // Ctrl/Cmd+B
    void toggleItalic() { toggleWrap(QStringLiteral("*")); }  // Ctrl/Cmd+I
    void newLine(bool continueItem);                         // Enter / Shift+Enter
    void indentLines(bool indent);                           // Tab / Shift+Tab

protected:
    void keyPressEvent(QKeyEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    bool canInsertFromMimeData(const QMimeData* source) const override;
    void insertFromMimeData(const QMimeData* source) override;
    void changeEvent(QEvent* event) override;

private:
    void updateActiveRange();
    void toggleWrap(const QString& marker);
    void renumberAfter(int blockNumber);
    // Saves or copies an image into the attachments folder; returns its link path ("" on error).
    QString storeAttachment(const QImage& image);
    QString copyAttachment(const QString& file);
    QString attachmentPath(const QString& fileName) const;

    MdLayout* layout_ = nullptr;
    plumacode::TextFormat format_;
    QString filePath_;
    QString attachmentsFolder_ = QStringLiteral("attachments");
};

}  // namespace plumamd

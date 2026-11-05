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

    // Opens and saves files byte-exactly: encoding, BOM and line endings are kept (MD-04, F-03).
    bool openFile(const QString& path, QString* error = nullptr);
    bool saveFile(const QString& path, QString* error = nullptr);
    const plumacode::TextFormat& textFormat() const { return format_; }

    // The document text exactly as it will be saved ('\n' line endings). Unlike
    // QTextDocument::toPlainText(), non-breaking spaces are kept.
    QString text() const;

    void setSourceMode(bool on);
    bool sourceMode() const;
    MdLayout* mdLayout() const { return layout_; }
    void toggleTask(int blockNumber);

protected:
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void insertFromMimeData(const QMimeData* source) override;
    void changeEvent(QEvent* event) override;

private:
    void updateActiveRange();

    MdLayout* layout_ = nullptr;
    plumacode::TextFormat format_;
};

}  // namespace plumamd

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#pragma once

#include <QTextEdit>

namespace proto {

class MdLayout;

// Phase-0 prototype of the Markdown live-preview editor: a QTextEdit whose document holds the
// raw Markdown text and whose layout is MdLayout.
class MarkdownView : public QTextEdit {
    Q_OBJECT

public:
    explicit MarkdownView(QWidget* parent = nullptr);

    bool openFile(const QString& path);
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
};

}  // namespace proto

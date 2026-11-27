// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD
//
// GT-07: a file's changes as Tower shows them: a unified diff with the old and the new line
// numbers in the margin, each hunk under a header, removed and added lines on their colours, the
// words that changed within a line marked, and the file's language coloured. A read-only code
// editor (D-GT3), so selecting, copying and finding work as in any document. Binary files say
// so; images are shown before and after.

#pragma once

#include <QList>
#include <QWidget>

#include "core/GitParse.h"
#include "core/Theme.h"

class EditorView;
class QCheckBox;
class QLabel;
class QStackedWidget;
class QToolButton;

class DiffView : public QWidget {
    Q_OBJECT

public:
    explicit DiffView(QWidget* parent = nullptr);

    void setAppearance(const plumacode::Theme& theme, const QString& fontFamily, double fontSize);

    // `diff` of the file `path` (from the repository's root); `truncated`: only its start.
    void showDiff(const QString& path, const QList<plumacode::gitparse::FileDiff>& diff, bool truncated);
    void showImages(const QString& path, const QImage& before, const QImage& after);
    // A note instead of a diff: nothing chosen, a binary file, an error.
    void showMessage(const QString& path, const QString& message);
    void clear();

    // Options the window reads the diff again with.
    int context() const { return context_; }
    bool ignoreWhitespace() const;
    void setOptions(int context, bool ignoreWhitespace);

    EditorView* editor() const { return editor_; }
    QString path() const { return path_; }
    // The line of the file (1-based, in its new version) a line of the view (0-based) is, or
    // is nearest to (a removed line: the line after it; a header: its hunk's first line).
    int fileLine(int viewLine) const;
    // The view's text, as shown (tests).
    QByteArray text() const;
    // What each line of the view is (tests): 'h' header, ' ' context, '+' added, '-' removed.
    QByteArray kinds() const { return kinds_; }

signals:
    void optionsChanged();
    // Open the file in the editor, at `line` (1-based, 0: its start).
    void openRequested(const QString& path, int line);

private:
    void updateHeader();

    QLabel* title_ = nullptr;
    QToolButton* less_ = nullptr;
    QToolButton* more_ = nullptr;
    QCheckBox* whitespace_ = nullptr;
    QToolButton* open_ = nullptr;
    QStackedWidget* stack_ = nullptr;
    EditorView* editor_ = nullptr;
    QLabel* message_ = nullptr;
    QWidget* images_ = nullptr;
    QWidget* imagesPage_ = nullptr;
    QLabel* before_ = nullptr;
    QLabel* after_ = nullptr;
    QString path_;
    int context_ = 3;
    QByteArray kinds_;
    QList<int> fileLines_;  // per line of the view, see fileLine()
    plumacode::Theme theme_;
};

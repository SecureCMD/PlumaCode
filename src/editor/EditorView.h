// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#pragma once

#include <ScintillaEditBase.h>

#include <QByteArray>
#include <QByteArrayView>
#include <QList>
#include <QString>

#include "core/TextSearch.h"
#include "core/Theme.h"
#include "editor/TextTarget.h"

#include "core/LanguageRegistry.h"

// Code editor widget: Scintilla configured with PlumaCode defaults.
namespace Scintilla {
class ILoader;
}

class EditorView : public ScintillaEditBase, public TextTarget {
    Q_OBJECT

public:
    explicit EditorView(QWidget* parent = nullptr);

    // Replaces the buffer content (UTF-8) and resets undo history and save point.
    void setContent(const QByteArray& utf8);

    // Loading without blocking (F-04): createLoader() returns a Scintilla loader whose
    // AddData() may be called from any thread; adoptDocument() then shows the loaded document
    // (from ILoader::ConvertToDocument()) in place of the current one, on the GUI thread, with
    // empty undo history and the editor's settings. A loader that is not adopted must be
    // released with ILoader::Release().
    Scintilla::ILoader* createLoader(qsizetype expectedBytes);
    void adoptDocument(void* document);
    // Returns the buffer content as UTF-8 without copying it twice.
    QByteArray content() const;
    // The buffer itself, valid until the next change (Scintilla makes it contiguous).
    QByteArrayView text() const;

    // Colours and font (U-03, U-04). `fontFamily` empty: the system's fixed-width font.
    void setAppearance(const plumacode::Theme& theme, const QString& fontFamily, double fontSize);
    // Zoom in points added to the font size (Cmd/Ctrl + and −).
    void setZoom(int points);
    int zoom() const;
    QString fontFamily() const { return fontFamily_; }

    void setLanguage(const Language& language);
    const Language& language() const { return language_; }

    bool isModified() const;
    void markSaved();

    // Indentation (U-02; detection comes with E-03).
    bool usesTabs() const;
    int indentWidth() const;
    void setIndentation(bool tabs, int width);
    // E-03: takes the indentation from the document's first lines; false if they do not tell.
    bool detectIndentation();

    // E-04: comments or uncomments the lines of every selection with the language's line
    // comment, or wraps each selection (or line) in its block comment. False if the language
    // has no comments.
    bool toggleComment();

    // TextTarget (find and go to line, B-01 and B-02). goToLine() scrolls the line into the middle.
    QWidget* widget() override { return this; }
    QByteArrayView text() override { return std::as_const(*this).text(); }
    bool isReadOnly() const override;
    plumacode::TextRange selection() const override;
    int selectionCount() const override;
    void select(plumacode::TextRange range) override;
    bool selectAll(const QList<plumacode::TextRange>& ranges) override;
    qsizetype positionAfter(qsizetype position) override;
    void replace(const QList<std::pair<plumacode::TextRange, QByteArray>>& edits) override;
    void setFindHighlights(plumacode::TextRange visible, const QList<plumacode::TextRange>& matches) override;
    void clearFindHighlights() override;
    plumacode::TextRange visibleRange() override;
    qsizetype lineCount() const override;
    void goToLine(qsizetype line, qsizetype column = 1) override;
    ViewState viewState() const override;
    void restoreViewState(const ViewState& state) override;
    QList<QMetaObject::Connection> watch(QObject* receiver, const Callbacks& callbacks) override;

    // 1-based line and column of the main caret (tabs expanded), and selected characters.
    int caretLine() const;
    int caretColumn() const;
    qsizetype selectedCharacters() const;

protected:
    void keyPressEvent(QKeyEvent* event) override;

private:
    void applyDefaults();
    void applyDocumentSettings();
    void applyStyles();
    void updateLineNumberMargin();
    void autoIndentNewLines();
    void outdentClosingBracket();
    QByteArray indentUnit() const;

    Language language_ = LanguageRegistry::plainText();
    plumacode::Theme theme_;
    QString fontFamily_;
    double fontSize_ = 13;
};

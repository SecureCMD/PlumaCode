// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#pragma once

#include <ScintillaEditBase.h>

#include <QByteArray>
#include <QString>

#include "core/LanguageRegistry.h"

// Code editor widget: Scintilla configured with PlumaCode defaults.
namespace Scintilla {
class ILoader;
}

class EditorView : public ScintillaEditBase {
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

    void setLanguage(const Language& language);
    const Language& language() const { return language_; }

    bool isModified() const;
    void markSaved();

    // Indentation (U-02; detection comes with E-03).
    bool usesTabs() const;
    int indentWidth() const;
    void setIndentation(bool tabs, int width);

    // 1-based line and column of the main caret (tabs expanded), and selected characters.
    int caretLine() const;
    int caretColumn() const;
    qsizetype selectedCharacters() const;

private:
    void applyDefaults();
    void applyDocumentSettings();
    void applyStyles();
    void updateLineNumberMargin();

    Language language_ = LanguageRegistry::plainText();
};

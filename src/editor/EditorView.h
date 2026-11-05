// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#pragma once

#include <ScintillaEditBase.h>

#include <QByteArray>
#include <QString>

#include "core/LanguageRegistry.h"

// Code editor widget: Scintilla configured with PlumaCode defaults.
class EditorView : public ScintillaEditBase {
    Q_OBJECT

public:
    explicit EditorView(QWidget* parent = nullptr);

    // Replaces the buffer content (UTF-8) and resets undo history and save point.
    void setContent(const QByteArray& utf8);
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
    void applyStyles();
    void updateLineNumberMargin();

    Language language_ = LanguageRegistry::plainText();
};

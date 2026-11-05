// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#pragma once

#include <QString>
#include <QWidget>

#include <optional>

#include "core/LanguageRegistry.h"
#include "core/TextFile.h"

class EditorView;

// One open document: the editor widget plus what the editor does not know about the file
// (path, encoding, BOM and line endings). The editor buffer is always UTF-8 with '\n'; the
// file's format is applied when saving, so an untouched file is saved byte for byte (F-03).
class DocumentTab : public QWidget {
    Q_OBJECT

public:
    enum class LoadResult { Ok, Binary, InvalidEncoding, Error };
    enum class SaveResult { Ok, Unencodable, Error };

    explicit DocumentTab(QWidget* parent = nullptr);

    // Loads `path`. Binary files are refused unless `allowBinary` (F-10). With `encoding`,
    // the file is decoded as that encoding instead of detecting it.
    LoadResult load(const QString& path, QString* error = nullptr, bool allowBinary = false,
                    std::optional<plumacode::Encoding> encoding = std::nullopt);
    // Starts an empty document; `path` (may be empty) is where it will be saved.
    void startNew(const QString& path = {});
    // Writes the document atomically and makes `path` its file.
    SaveResult save(const QString& path, QString* error = nullptr);

    QString path() const { return path_; }
    bool isUntitled() const { return path_.isEmpty(); }
    QString fileName() const;
    // An untitled, empty and unmodified document, which opening a file replaces.
    bool isPristine() const;
    bool isModified() const;

    const plumacode::TextFormat& format() const { return format_; }
    // Both mark the document modified: the file changes when it is saved.
    void setEncoding(plumacode::Encoding encoding);
    void setLineEnding(plumacode::LineEnding ending);
    // True if the text can be saved in the current encoding.
    bool canEncode() const;

    const Language& language() const;
    void setLanguage(const Language& language);

    EditorView* editor() const { return editor_; }
    // Widget that receives drops and the first paint.
    QWidget* viewport() const;

signals:
    void modifiedChanged();
    void formatChanged();
    void caretMoved();

private:
    void setFormatDirty(bool dirty);

    EditorView* editor_ = nullptr;
    QString path_;
    plumacode::TextFormat format_;
    bool formatDirty_ = false;  // encoding or line endings changed since the last save
};

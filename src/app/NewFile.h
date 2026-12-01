// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QString>

// MAC-03 (D-5): creating a file from Finder's "New File…".
namespace newfile {

// Why `name` cannot be a file name ("" if it can): it may not be empty, ".", ".." or contain
// "/" or ":" (Finder shows ":" as "/").
QString nameError(const QString& name);

// `name` with ".txt" added when it has no extension ("notes" → "notes.txt"; ".env" and
// "a.md" are kept).
QString withDefaultExtension(const QString& name);

// `name`, or the first of "base 2.ext", "base 3.ext"… that does not exist in `dir`.
QString uniqueName(const QString& dir, const QString& name);

// Creates the empty file `name` in `dir`. Never overwrites: fails if the file appears in the
// meantime. Returns the file's path, or "" with `error`.
QString create(const QString& dir, const QString& name, QString* error = nullptr);

}  // namespace newfile

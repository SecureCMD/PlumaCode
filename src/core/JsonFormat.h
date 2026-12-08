// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// JS-03: JSON formatted (one value per line, indented) or minified. Only the whitespace
// between tokens changes: strings, numbers, words and comments (JSONC) keep every byte. So it
// formats what it does not understand too (it is not a validator); it refuses only when the
// brackets do not pair or a string does not end, where moving whitespace could change meaning.
// Several values one after another (JSON Lines) stay one per line.

#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QString>

#include <functional>
#include <optional>

namespace plumacode::json {

struct FormatOptions {
    bool minify = false;
    QByteArray indent = "  ";  // one level, when formatting
};

struct FormatResult {
    std::optional<QByteArray> text;  // nullopt: refused or cancelled
    QString error;                   // why it was refused (empty if cancelled)
};

// `progress(bytes read)` is called now and then; returning false cancels.
FormatResult format(QByteArrayView json, const FormatOptions& options,
                    const std::function<bool(qsizetype)>& progress = {});

}  // namespace plumacode::json

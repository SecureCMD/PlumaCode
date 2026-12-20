// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Format and Minify JSON: valid JSON in, the same JSON out (formatting the minified text
// and minifying the formatted one agree), and never a crash on anything else.

#include <QJsonDocument>

#include "FuzzInput.h"
#include "core/JsonFormat.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
    if (size > 64 * 1024) return 0;
    const QByteArray json(reinterpret_cast<const char*>(data), qsizetype(size));
    plumacode::json::FormatOptions pretty;
    plumacode::json::FormatOptions minify;
    minify.minify = true;
    const auto formatted = plumacode::json::format(json, pretty);
    const auto minified = plumacode::json::format(json, minify);
    QJsonParseError error;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &error);
    if (error.error == QJsonParseError::NoError && formatted.text && minified.text) {
        // Minify keeps the line breaks between values at the top (JSON Lines), so the final one
        // of the formatted text stays.
        const auto again = plumacode::json::format(*formatted.text, minify);
        FUZZ_ASSERT(again.text && again.text->trimmed() == minified.text->trimmed());
        const QJsonDocument back = QJsonDocument::fromJson(*minified.text);
        FUZZ_ASSERT(back == doc);
    }
    return 0;
}

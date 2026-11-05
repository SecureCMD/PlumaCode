// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD
//
// Text file decoding and encoding that preserves the file's bytes (F-03, MD-04).
//
// decodeText() detects the encoding (BOM, valid UTF-8, otherwise Latin-1) and the line ending
// style, and returns the text with '\n' line endings. encodeText() reverses it. For any input
// with a single line ending style, encodeText(decodeText(bytes)) == bytes: invalid UTF-8 falls
// back to Latin-1, which maps every byte to one character and back.
//
// Files that mix line endings are the one exception: they are reported (mixedLineEndings) and
// saved with the most frequent ending.

#pragma once

#include <QByteArray>
#include <QString>
#include <QStringView>

#include <optional>

namespace plumacode {

enum class Encoding { Utf8, Utf8Bom, Utf16LE, Utf16BE, Latin1 };
enum class LineEnding { LF, CRLF, CR };

struct TextFormat {
    Encoding encoding = Encoding::Utf8;
    LineEnding lineEnding = LineEnding::LF;
    bool mixedLineEndings = false;  // the file had more than one style; saving normalizes it
};

struct DecodedText {
    QString text;  // '\n' line endings
    TextFormat format;
};

DecodedText decodeText(const QByteArray& bytes);
// Decodes as the given encoding ("Reopen with Encoding"). Returns nullopt if the bytes are not
// valid in it. A leading BOM of that encoding is skipped.
std::optional<DecodedText> decodeTextAs(const QByteArray& bytes, Encoding encoding);

// F-10: a file that has a NUL byte in its first 8 KiB and no UTF-16 byte order mark.
bool looksBinary(QByteArrayView bytes);

// Returns nullopt if the text cannot be represented in the encoding (e.g. "日本" in Latin-1).
std::optional<QByteArray> encodeText(QStringView text, const TextFormat& format);

const char* encodingName(Encoding encoding);
const char* lineEndingName(LineEnding ending);  // "LF", "CRLF", "CR"

}  // namespace plumacode

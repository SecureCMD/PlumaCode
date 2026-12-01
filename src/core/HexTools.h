// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// The hex editor's tools, apart from its view (so they are tested on their own):
//   HX-11  the data inspector: the bytes at the caret as numbers, a character, a date, bits;
//          and the bytes a value typed there becomes.
//   HX-13  checksums of a range of a ByteBuffer: CRC-32, MD5, SHA-1, SHA-256, SHA-512.
//   HX-14  operations on bytes: fill with a pattern, XOR/AND/OR/add/subtract, reverse them,
//          swap the order within 16/32/64-bit values.
//   HX-15  bytes as code: hex digits, a C array, Python bytes, Base64, an escaped string.
//   HX-18  the text column in ASCII, Latin-1, UTF-8 or EBCDIC.
//   HX-19  patterns of hex digits with wildcards ("4D ?? 9?").
//   HX-17  bookmarks: ranges of bytes with a colour and a note.
//   HX-20  byte histogram and entropy, an entropy map of the whole file, strings in it.

#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QString>

#include <array>
#include <functional>
#include <map>
#include <optional>
#include <vector>

namespace plumacode {

class ByteBuffer;

namespace hextools {

// --- HX-11 ---------------------------------------------------------------------------------

enum class Value {
    Binary,  // the byte's eight bits
    Int8,
    UInt8,
    Int16,
    UInt16,
    Int32,
    UInt32,
    Int64,
    UInt64,
    Float32,
    Float64,
    Utf8,        // the character that starts at the caret
    UnixTime32,  // seconds since 1970, UTC
    UnixTime64,
};
const std::vector<Value>& allValues();
// The bytes the value takes (the most, for a UTF-8 character).
int valueSize(Value value);
// The value of the bytes at the caret (`bytes` from there on); nullopt when there are too few
// or they are not one (a UTF-8 character).
std::optional<QString> formatValue(Value value, QByteArrayView bytes, bool bigEndian);
// The bytes for a typed value: decimal, or 0x… hex, for integers; the eight bits (or fewer)
// for Binary; a character, or U+XXXX, for UTF-8; "2026-11-26 10:00:00" (UTC) or seconds for a
// date. Nullopt when it is not one, or does not fit.
std::optional<QByteArray> parseValue(Value value, const QString& text, bool bigEndian);
// How many of the bytes at the caret the value covers now (for UTF-8, the character's).
int valueLength(Value value, QByteArrayView bytes);

// --- HX-13 ---------------------------------------------------------------------------------

enum class Checksum { Crc32, Md5, Sha1, Sha256, Sha512 };
const std::vector<Checksum>& allChecksums();
QString checksumName(Checksum checksum);
// All the checksums of [start, end) of `buffer`, in allChecksums() order and as lowercase hex.
// `progress` is told how many bytes are done after each block; returning false cancels (and
// gives nullopt).
std::optional<std::vector<QString>> checksums(const ByteBuffer& buffer, qint64 start, qint64 end,
                                              const std::function<bool(qint64)>& progress = {});
quint32 crc32(QByteArrayView bytes, quint32 crc = 0);

// --- HX-14 ---------------------------------------------------------------------------------

enum class Operation { Xor, And, Or, Add, Subtract };
// Each byte with the operand's bytes, in turn (the operand repeats); Add and Subtract wrap
// around at 256.
QByteArray apply(Operation operation, QByteArrayView bytes, QByteArrayView operand);
// `length` bytes of `pattern`, repeated.
QByteArray fill(QByteArrayView pattern, qint64 length);
QByteArray reversed(QByteArrayView bytes);
// The bytes of each `width`-byte value in the other order; nullopt when the length is not a
// multiple of `width`.
std::optional<QByteArray> swapped(QByteArrayView bytes, int width);

// --- HX-15 ---------------------------------------------------------------------------------

enum class CodeFormat { Hex, C, Python, Base64, Escaped };
QString codeText(CodeFormat format, QByteArrayView bytes);

// --- HX-18 ---------------------------------------------------------------------------------

enum class TextEncoding { Ascii, Latin1, Utf8, Ebcdic };
const std::vector<TextEncoding>& allTextEncodings();
// As in the settings: "ascii", "latin1", "utf8", "ebcdic".
QString textEncodingId(TextEncoding encoding);
std::optional<TextEncoding> textEncodingFromId(const QString& id);

// How the hex editor shows the bytes.
struct Display {
    int group = 1;  // bytes together in the hex column: 1, 2, 4 or 8
    bool decimalOffsets = false;
    TextEncoding encoding = TextEncoding::Ascii;
    // HX-37: each byte as its 8 bits instead of 2 hex digits.
    bool binary = false;
    // HX-35: bytes coloured by kind: zero, printable ASCII, white space and control, above 0x7F.
    bool byteClasses = false;
    bool operator==(const Display&) const = default;
};

// What the text column shows for each of the `count` bytes at `from` in `bytes`: a character,
// "" for the rest of a UTF-8 character drawn at its first byte, or "." (not printable) for a
// byte that is not one. `bytes` may hold up to 3 bytes more before `from` and after, so that
// UTF-8 characters across the edges are drawn whole.
struct TextCell {
    QString text;
    bool printable = false;
};
std::vector<TextCell> textCells(TextEncoding encoding, QByteArrayView bytes, qsizetype from, qsizetype count);
// The bytes of typed or pasted text (ASCII: its UTF-8); nullopt when a character has none.
std::optional<QByteArray> encodeText(TextEncoding encoding, const QString& text);
// Bytes as text, for the clipboard (ASCII: UTF-8 when they are, else one character a byte).
QString decodeText(TextEncoding encoding, QByteArrayView bytes);

// --- HX-34 ---------------------------------------------------------------------------------

// A character table (.tbl), as ROM hacking tools use for the text of games in their own
// encodings: "41=A", "8283=the" (several bytes, several characters), "*FE" (a new line), "/FF"
// (the end of a string); "#" and ";" start comments.
struct CharTable {
    std::map<QByteArray, QString> decode;
    std::vector<std::pair<QString, QByteArray>> encode;  // the longest text first
    int longestKey = 0;
    bool isEmpty() const { return decode.empty(); }
};
// Nullopt (with `error` saying the line) when it is not a table.
std::optional<CharTable> parseCharTable(QByteArrayView text, QString* error = nullptr);
// The table as a .tbl file.
QByteArray charTableText(const CharTable& table);
// As textCells(), with the table: a key of several bytes shows its text at its first byte.
std::vector<TextCell> tableCells(const CharTable& table, QByteArrayView bytes, qsizetype from, qsizetype count);
std::optional<QByteArray> tableEncode(const CharTable& table, const QString& text);
QString tableDecode(const CharTable& table, QByteArrayView bytes);

// Relative search: where the bytes differ from each other as the letters of `text` do, so
// that text in an unknown encoding where the letters are in order is found. `shift` is what is
// added to a character to get its byte (mod 256). At most `limit`; nullopt when cancelled.
struct RelativeMatch {
    qint64 offset = 0;
    int shift = 0;
    bool operator==(const RelativeMatch&) const = default;
};
std::optional<std::vector<RelativeMatch>> relativeSearch(const ByteBuffer& buffer, const QString& text, qint64 limit,
                                                         const std::function<bool(qint64)>& progress = {});
// The table a match gives: A-Z (and a-z, 0-9 when the text has them) shifted.
CharTable relativeTable(const QString& text, int shift);

// --- HX-17 ---------------------------------------------------------------------------------

// A range of bytes with a colour (one of kBookmarkColours) and a note. They stay at their
// offsets when bytes are added or removed before them, as in HxD.
struct Bookmark {
    qint64 start = 0;
    qint64 length = 1;
    int colour = 0;
    QString note;
    bool operator==(const Bookmark&) const = default;
};
constexpr int kBookmarkColours = 6;
// Yellow, green, blue, red, purple, orange: tints that read on light and dark themes.
quint32 bookmarkColour(int index);

// --- HX-20 ---------------------------------------------------------------------------------

using Histogram = std::array<qint64, 256>;
// How many times each byte value is in [start, end); nullopt when `progress` cancels.
std::optional<Histogram> histogram(const ByteBuffer& buffer, qint64 start, qint64 end,
                                   const std::function<bool(qint64)>& progress = {});
// Shannon entropy in bits per byte: 0 (one value) to 8 (all equally often: compressed or
// encrypted data).
double entropy(const Histogram& histogram);
// The entropy of each of `parts` equal parts of the file, from up to `sample` bytes at the
// start of each (so a file of gigabytes is mapped at once).
std::vector<double> entropyMap(const ByteBuffer& buffer, int parts, qint64 sample = 4096);

// A run of printable ASCII (or of UTF-16LE characters in the ASCII range), as `strings` finds.
struct FoundString {
    qint64 offset = 0;
    qint64 length = 0;  // in bytes
    QString text;       // the first 200 characters
    bool utf16 = false;
};
// The strings of at least `minLength` characters in [start, end), by offset; at most `limit`.
// Nullopt when `progress` cancels.
std::optional<std::vector<FoundString>> findStrings(const ByteBuffer& buffer, qint64 start, qint64 end, int minLength,
                                                    bool utf16, qint64 limit,
                                                    const std::function<bool(qint64)>& progress = {});

// --- HX-19 ---------------------------------------------------------------------------------

// Hex digits, with "?" for any digit: the bytes, and a mask with the bits that must match.
struct BytePattern {
    QByteArray bytes;
    QByteArray mask;
    bool hasWildcards() const;
};
std::optional<BytePattern> parseHexPattern(const QString& text);

// --- HX-25 ---------------------------------------------------------------------------------

// Two files aligned: runs of bytes equal in both, changed (as many in each), only in the first
// (deleted) or only in the second (inserted). Each run's place in both files, in order.
struct DiffRun {
    enum Kind { Equal, Changed, Deleted, Inserted };
    Kind kind = Equal;
    qint64 aStart = 0;
    qint64 aLength = 0;
    qint64 bStart = 0;
    qint64 bLength = 0;
    bool operator==(const DiffRun&) const = default;
};
// Common start and end; between them, runs of 32 bytes or more found in both (by a rolling
// hash) in order, and the gaps between those compared byte by byte (Myers) when small, else
// counted as changed. Near-linear for similar files. Nullopt when `progress` (given how far into
// `b`) cancels.
std::optional<std::vector<DiffRun>> alignBytes(QByteArrayView a, QByteArrayView b,
                                               const std::function<bool(qint64)>& progress = {});

// --- HX-29 ---------------------------------------------------------------------------------

// A repeating XOR key, as it lines up with the first byte of the data it was found in (byte i
// is XORed with key[i % size]), and how much of the data it turns into text (0 to 1).
struct XorKey {
    QByteArray key;
    double score = 0;
    qint64 offset = -1;  // where the known text was found; -1 for a single-byte guess
    bool operator==(const XorKey&) const = default;
};
// How much of `bytes` reads as text: letters, digits, spaces and punctuation (0 to 1).
double textScore(QByteArrayView bytes);
// The `count` single-byte keys that make most text of `data`, best first.
std::vector<XorKey> singleByteXorKeys(QByteArrayView data, int count = 8);
// Keys of 1 to `maxLength` bytes (and at most half the known text) under which `plaintext`
// appears somewhere in `data`; each key once, the most text first; at most `limit`.
std::vector<XorKey> xorKeysForPlaintext(QByteArrayView data, QByteArrayView plaintext, int maxLength = 16, int limit = 20);
// The key as it lines up with offset `at` instead of 0.
QByteArray alignKey(const QByteArray& key, qint64 at);

}  // namespace hextools
}  // namespace plumacode

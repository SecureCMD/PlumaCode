// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// HX-16: structure templates, as 010 Editor's and ImHex's: a file's bytes read as the parts of
// its format, in a tree. PNG (chunks, the image header), ZIP (the end record, the central
// directory, each local header), ELF (header, program and section headers), PE (DOS header,
// COFF and optional headers, sections) and Mach-O (header, load commands, segments and their
// sections; the architectures of a universal binary).
//
// The files may be truncated or crafted: every read is bounds-checked against the buffer, and
// counts and offsets taken from the file are capped, so a bad file gives a shorter tree (with a
// note saying where it stopped), never a crash or a long wait.

#pragma once

#include <QString>

#include <optional>
#include <vector>

namespace plumacode {

class ByteBuffer;

namespace templates {

// HX-30: and the formats of HexTemplatesMore.cpp.
enum class Format { Png, Zip, Elf, Pe, MachO, Gif, Jpeg, Bmp, Riff, IsoBmff, Pdf, Sqlite, Gzip, Tar, JavaClass, Dex, Wasm };
const std::vector<Format>& allFormats();
QString formatName(Format format);

struct Field {
    QString name;
    QString value;  // shown beside the name; empty for a group of fields
    qint64 offset = 0;
    qint64 length = 0;
    std::vector<Field> children;
    // Something was wrong here (a bad CRC, an offset outside the file).
    bool problem = false;
};

// The format the first bytes say, if one of these.
std::optional<Format> detect(const ByteBuffer& buffer);
// The tree of the file as `format`: its top-level fields in order. Empty when the bytes are not
// that format at all.
std::vector<Field> parse(const ByteBuffer& buffer, Format format);

}  // namespace templates
}  // namespace plumacode

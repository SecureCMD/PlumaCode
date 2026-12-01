// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// HX-23: structure templates of your own, in a small language in the spirit of ImHex's pattern
// language and 010 Editor's binary templates. A template (a .hexstruct file) describes a
// format; run over the bytes it gives the same tree of fields as the built-in templates.
//
//   #pragma name "My format"
//   #pragma magic 4D 59 46 @ 0          // chosen by itself for files that start so
//   #pragma endian little               // or big (little by default)
//
//   enum Kind : u8 { Text = 1, Image, Sound = 0x10 }
//   bitfield Flags { compressed : 1; encrypted : 1; level : 4; }
//   struct Entry { u32 offset; u32 size; char name[16]; }
//   struct Header {
//       char magic[3];
//       be u16 version;                 // big endian, this field only
//       Kind kind;
//       Flags flags;
//       u32 count;
//       Entry entries[count];           // as many as an earlier field says
//       if (version >= 2) { u64 stamp; } else { padding[4]; }
//       char comment[];                 // up to a zero byte
//       u8 data[filesize - $];          // $: where we are
//   }
//   Header header @ 0;                  // at an offset; without @, after the one before
//                                       // (in a struct, a field with @ is read there and the
//                                       // next one goes on after the one before it)
//   u32 tail @ filesize - 4;
//
// Types: u8 u16 u24 u32 u64, s8 s16 s32 s64, float, double, char, bool; struct, enum and
// bitfield types declared earlier. Expressions: numbers (12, 0x1F, 0b101, 'A'), fields read
// earlier (count, header.count, entries[2].size), $, filesize, + - * / % << >> & | ^ ~,
// comparisons, && || !, parentheses. Every read is checked against the file, and counts and
// depth are capped: a bad file or template gives a shorter tree with a note, never a hang.

#pragma once

#include <QString>

#include <memory>
#include <optional>
#include <vector>

#include "core/HexTemplates.h"

namespace plumacode {

class ByteBuffer;

namespace hexpat {

struct Error {
    int line = 0;
    QString message;
};

class Template {
public:
    Template();
    ~Template();
    Template(Template&&) noexcept;
    Template& operator=(Template&&) noexcept;

    // Nullopt (with `error`) when the text is not a template this understands.
    static std::optional<Template> compile(const QString& source, Error* error = nullptr);
    // #pragma name, else empty.
    QString name() const;
    // Whether the bytes are this format by its #pragma magic (false without one).
    bool matches(const ByteBuffer& buffer) const;
    // The fields, as templates::parse gives them. When the bytes end or a count is too large,
    // the fields so far, the last with a problem; `error` says why (and the line).
    std::vector<templates::Field> run(const ByteBuffer& buffer, Error* error = nullptr) const;

private:
    struct Data;
    std::unique_ptr<Data> d_;
};

}  // namespace hexpat
}  // namespace plumacode

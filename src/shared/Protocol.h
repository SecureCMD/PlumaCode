// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Part of the shared core (src/shared): plain C++20, no Qt (see GitIgnore.h).
//
// The protocol between PlumaCode and plumacode-agent (phase 7), over the agent's stdin and
// stdout, inside an ssh connection. It has file and search operations, and one command: git
// (GT-44), never another program.
//
// A frame:  u32 size (of what follows) | u32 id | u8 type | payload
// Integers are little endian. str and bytes are a u32 size and that many bytes; paths are
// absolute, with "/" separators, as the server has them (normally UTF-8). A stat is
// u8 kind (0 file, 1 folder, 2 other) | u64 size | i64 modified (ns since 1970).
//
// The client numbers its requests (id ≥ 1); every reply carries the id of its request and the
// last one is Done, SearchDone, Exited or Error. Requests run concurrently: replies to different
// requests interleave. Events carry id 0.
//
//   request (client → agent)                          replies (agent → client)
//   Hello                                             HelloReply  u32 protocol, str version,
//                                                                 str os, str arch, str home
//   Stat         str path                             StatReply   stat
//   ListDirectory str path                            Entries…    u32 n, n × (str name, u8 dir)
//                                                     Done        (a link counts as its target)
//   ListFiles    str root, filter                     Paths…      u32 n, n × str (relative)
//                                                     Done
//   ReadFile     str path                             StatReply   (before reading), Data… bytes,
//                                                     Done
//   ReadRange    str path, u64 offset, u64 length     StatReply, Data… (at most `length` bytes
//                                                     from `offset`, fewer at the end), Done
//                                                     — HX-21; `length` at most kMaxRange
//   WriteFile    str path, u8 check, stat expected,   StatReply   (after writing), Done
//                bytes content                        — atomic, keeps the permissions; with
//                                                       `check`, Error Conflict if the file is
//                                                       no longer `expected` (size, modified)
//   CreateFile   str path                             Done        — fails with Exists
//   Watch        u8 kind (0 file, 1 folder), str path Done        — then Event when it changes
//   Unwatch      u8 kind, str path                    Done
//   FindInFiles  str root, filter, str pattern,       Hits…       u32 order, str path, u32 n,
//                u8 regex, u8 matchCase, u8 word,                 n × (u32 line, u32 column,
//                str where, u64 maxFileSize,                      u32 length, u32 from,
//                                                                 bytes text)
//                u32 maxMatches                       SearchDone  u32 searched, u32 matches,
//                                                                 u8 complete
//   RemoveFile   str path                             Done        — GT-44: a file, not a folder
//   RunGit       str folder, u32 n, n × str args,     Output…     u8 stream (1 stdout, 2 stderr),
//                u32 n, n × (str name, str value),                bytes
//                bytes input                          Exited      u8 started, i32 exit code
//                                                     — GT-44: runs the server's git (from its
//                                                       PATH) in `folder` with `args`, with those
//                                                       variables added to the environment and
//                                                       `input` on its stdin; started 0: git could
//                                                       not run; exit code -1: killed by a
//                                                       signal (Cancel kills it)
//   MakeFolder   str path                             Done        — FT-01: fails with Exists
//   Rename       str from, str to                     Done        — FT-01: a file or a folder;
//                                                       fails with Exists, never replaces
//   RemoveTree   str path                             Done        — FT-01: a file, or a folder
//                                                       with all it has (links are removed,
//                                                       never followed)
//   CopyTree     str from, str to                     Done        — FT-02: a file, or a folder
//                                                       with all it has (links copied as
//                                                       links); fails with Exists, never
//                                                       replaces; nothing left on a failure
//   OpenTerminal str directory, u32 rows, u32 columns,  Output…     u8 stream (always 1), bytes
//                u32 n, n × str "NAME=value"          Exited      u8 started, i32 exit code
//                                                     — TM-05: the user's shell, as a login shell, on a
//                                                       pseudo-terminal in `directory`, with those
//                                                       variables; Cancel hangs it up (SIGHUP)
//   TerminalInput u32 terminal, bytes                 (none)      — typed into that OpenTerminal's
//   TerminalResize u32 terminal, u32 rows, u32 columns (none)
//   TerminalState u32 terminal                        TerminalStateReply  str program in front,
//                                                                 str its folder, u8 others in front
//                                                     — what runs and where (empty if gone)
//   Cancel       u32 id (of a ListFiles, FindInFiles, RunGit, ReadFile or
//                OpenTerminal; its last reply
//                still comes: a ReadFile's, Error "cancelled")
//   Quit         (the agent exits)
//   —                                                 Event       u8 kind (0 file changed,
//                                                                 1 folder changed), str path
//   any failure                                       Error       u32 code, str message
//
// filter: u32 n, n × str folder excludes, u32 n, n × str file excludes, u8 gitIgnore.
// FindInFiles lists the files itself (as ListFiles with `filter`) and searches them as Find in
// Files does locally: `where` is a PathFilter, larger or binary files are skipped, at most
// `maxMatches` matches. Hits' `order` is the file's place in that listing; `column` and
// `length` are bytes in the line; `text` is the line from byte `from`, cut around the match
// when long (cutLine()); `more` is 1 when the line goes on after `text`.

#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include "shared/ListFiles.h"

namespace plumacode::shared::protocol {

inline constexpr uint32_t kVersion = 6;
inline constexpr uint32_t kMaxFrame = 1u << 30;
inline constexpr uint64_t kMaxRange = 64u << 20;

enum Type : uint8_t {
    Hello = 1,
    Stat = 2,
    ListDirectory = 3,
    ListFiles = 4,
    ReadFile = 5,
    WriteFile = 6,
    CreateFile = 7,
    Watch = 8,
    Unwatch = 9,
    FindInFiles = 10,
    Cancel = 11,
    Quit = 12,
    ReadRange = 13,
    RemoveFile = 14,
    RunGit = 15,
    MakeFolder = 16,
    Rename = 17,
    RemoveTree = 18,
    CopyTree = 19,
    OpenTerminal = 20,
    TerminalInput = 21,
    TerminalResize = 22,
    TerminalState = 23,

    HelloReply = 0x81,
    StatReply = 0x82,
    Entries = 0x83,
    Paths = 0x84,
    Data = 0x85,
    Done = 0x86,
    Hits = 0x87,
    SearchDone = 0x88,
    Error = 0x89,
    Event = 0x8A,
    Output = 0x8B,
    Exited = 0x8C,
    TerminalStateReply = 0x8D,
};

enum class ErrorCode : uint32_t { Other = 0, NotFound, Exists, Denied, NotFolder, IsFolder, NoSpace, Conflict, Invalid };
enum class Kind : uint8_t { File = 0, Folder = 1, Other = 2 };
enum class EventKind : uint8_t { FileChanged = 0, FolderChanged = 1 };

struct FileStat {
    Kind kind = Kind::File;
    uint64_t size = 0;
    int64_t modified = 0;  // ns since 1970
    bool operator==(const FileStat&) const = default;
};

// Builds a payload, or a whole frame with frame().
class Writer {
public:
    Writer& u8(uint8_t v) {
        buf_.push_back(char(v));
        return *this;
    }
    Writer& u32(uint32_t v) {
        for (int i = 0; i < 4; ++i) buf_.push_back(char(v >> (8 * i)));
        return *this;
    }
    Writer& u64(uint64_t v) {
        for (int i = 0; i < 8; ++i) buf_.push_back(char(v >> (8 * i)));
        return *this;
    }
    Writer& i64(int64_t v) { return u64(uint64_t(v)); }
    Writer& i32(int32_t v) { return u32(uint32_t(v)); }
    Writer& str(std::string_view s) {
        u32(uint32_t(s.size()));
        buf_.append(s);
        return *this;
    }
    Writer& stat(const FileStat& s) { return u8(uint8_t(s.kind)).u64(s.size).i64(s.modified); }
    Writer& filter(const FolderFilter& f) {
        u32(uint32_t(f.folderExcludes.size()));
        for (const std::string& p : f.folderExcludes) str(p);
        u32(uint32_t(f.fileExcludes.size()));
        for (const std::string& p : f.fileExcludes) str(p);
        return u8(f.gitIgnore);
    }
    Writer& raw(std::string_view bytes) {
        buf_.append(bytes);
        return *this;
    }
    const std::string& payload() const { return buf_; }
    size_t size() const { return buf_.size(); }
    void clear() { buf_.clear(); }

    static std::string frame(uint32_t id, Type type, std::string_view payload = {}) {
        Writer w;
        w.u32(uint32_t(4 + 1 + payload.size())).u32(id).u8(type);
        w.buf_.append(payload);
        return std::move(w.buf_);
    }

private:
    std::string buf_;
};

// Reads a payload. Reading past its end sets !ok() and returns zeros.
class Reader {
public:
    explicit Reader(std::string_view data) : data_(data) {}

    uint8_t u8() { return uint8_t(take(1)); }
    uint32_t u32() { return uint32_t(take(4)); }
    uint64_t u64() { return take(8); }
    int64_t i64() { return int64_t(take(8)); }
    int32_t i32() { return int32_t(uint32_t(take(4))); }
    std::string_view str() {
        const uint32_t n = u32();
        if (!ok_ || data_.size() < n) return fail();
        const std::string_view s = data_.substr(0, n);
        data_.remove_prefix(n);
        return s;
    }
    FileStat stat() {
        FileStat s;
        s.kind = Kind(u8());
        s.size = u64();
        s.modified = i64();
        return s;
    }
    FolderFilter filter() {
        FolderFilter f;
        for (uint32_t n = u32(); ok_ && n > 0; --n) f.folderExcludes.emplace_back(str());
        for (uint32_t n = u32(); ok_ && n > 0; --n) f.fileExcludes.emplace_back(str());
        f.gitIgnore = u8() != 0;
        return f;
    }
    std::string_view rest() {
        const std::string_view r = data_;
        data_ = {};
        return r;
    }
    bool ok() const { return ok_; }
    bool atEnd() const { return data_.empty(); }

private:
    uint64_t take(int bytes) {
        if (!ok_ || data_.size() < size_t(bytes)) {
            fail();
            return 0;
        }
        uint64_t v = 0;
        for (int i = 0; i < bytes; ++i) v |= uint64_t(uint8_t(data_[size_t(i)])) << (8 * i);
        data_.remove_prefix(size_t(bytes));
        return v;
    }
    std::string_view fail() {
        ok_ = false;
        data_ = {};
        return {};
    }

    std::string_view data_;
    bool ok_ = true;
};

// Long lines in search results are cut around the match: [from, to) of `line`, on UTF-8
// boundaries, keeps 60 bytes before the match and 200 after it.
struct Cut {
    size_t from = 0;
    size_t to = 0;
};
inline Cut cutLine(std::string_view line, size_t column, size_t length) {
    constexpr size_t kLongLine = 300;
    Cut cut{0, line.size()};
    if (line.size() <= kLongLine) return cut;
    auto continuation = [&line](size_t i) { return (static_cast<unsigned char>(line[i]) & 0xC0) == 0x80; };
    cut.from = column > 60 ? column - 60 : 0;
    cut.to = std::min(line.size(), column + length + 200);
    while (cut.from > 0 && continuation(cut.from)) --cut.from;
    while (cut.to < line.size() && continuation(cut.to)) ++cut.to;
    return cut;
}

}  // namespace plumacode::shared::protocol

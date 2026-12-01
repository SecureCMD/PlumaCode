// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Part of the shared core (src/shared): plain C++20, no Qt (see GitIgnore.h).

#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace plumacode::shared {

// Sublime's "Where" field (B-05): comma-separated globs. "*.cpp" keeps only matching files,
// "-*.min.js" leaves files out, "-build/" (a trailing "/") leaves out every folder of that name.
// A glob without "/" matches a file or folder name; with "/" a path from the folder's root.
class PathFilter {
public:
    explicit PathFilter(std::string_view where = {});
    bool accepts(std::string_view path) const;  // relative to the folder, with "/" separators

private:
    struct Glob {
        std::string pattern;
        bool folder = false;  // matches a folder somewhere in the path
    };
    static bool matches(const Glob& glob, std::string_view path);
    std::vector<Glob> includes_;
    std::vector<Glob> excludes_;
};

}  // namespace plumacode::shared

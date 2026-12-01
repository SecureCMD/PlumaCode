// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Part of the shared core (src/shared): plain C++20, no Qt (see GitIgnore.h).

#pragma once

#include <atomic>
#include <string>
#include <string_view>
#include <vector>

namespace plumacode::shared {

// What a folder listing leaves out (B-03, B-05). Patterns are globs ("*.o", "build"): one
// without "/" matches the name at any depth, one with "/" the path from the folder's root.
struct FolderFilter {
    std::vector<std::string> folderExcludes;
    std::vector<std::string> fileExcludes;
    bool gitIgnore = true;  // also leave out what .gitignore files and .git/info/exclude say

    bool operator==(const FolderFilter&) const = default;
};

// True if one of `patterns` matches: those with "/" against `path`, the others against `name`.
bool matchesAny(const std::vector<std::string>& patterns, std::string_view name, std::string_view path);

// Folder and file names in the order the tree and the index show them: ignoring case (ASCII
// letters), then byte by byte.
bool nameLess(std::string_view a, std::string_view b);

// The files below `root` (UTF-8), relative to it with "/" separators: each folder's files, by
// name, then its subfolders. Symbolic links to folders are not followed; sockets, devices and
// the like are left out. Stops early, with what it has, when `cancel` becomes true.
std::vector<std::string> listFiles(std::string_view root, const FolderFilter& filter,
                                   const std::atomic<bool>* cancel = nullptr);

}  // namespace plumacode::shared

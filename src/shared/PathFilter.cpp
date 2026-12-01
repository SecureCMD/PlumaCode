// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "shared/PathFilter.h"

#include "shared/GitIgnore.h"

namespace plumacode::shared {

namespace {

std::string_view trimmed(std::string_view s) {
    const auto space = [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; };
    while (!s.empty() && space(s.front())) s.remove_prefix(1);
    while (!s.empty() && space(s.back())) s.remove_suffix(1);
    return s;
}

}  // namespace

PathFilter::PathFilter(std::string_view where) {
    while (!where.empty()) {
        const size_t comma = where.find(',');
        std::string_view token = trimmed(where.substr(0, comma));
        where = comma == std::string_view::npos ? std::string_view() : where.substr(comma + 1);
        const bool exclude = !token.empty() && token.front() == '-';
        if (exclude) token = trimmed(token.substr(1));
        Glob glob;
        glob.folder = !token.empty() && token.back() == '/';
        if (glob.folder) token.remove_suffix(1);
        if (token.substr(0, 2) == "./") token.remove_prefix(2);
        if (token.empty()) continue;
        glob.pattern = std::string(token);
        (exclude ? excludes_ : includes_).push_back(std::move(glob));
    }
}

bool PathFilter::matches(const Glob& glob, std::string_view path) {
    const bool anchored = glob.pattern.find('/') != std::string::npos;
    if (!glob.folder) {
        const size_t slash = path.rfind('/');
        return wildmatch(glob.pattern, anchored || slash == std::string_view::npos ? path : path.substr(slash + 1));
    }
    // A folder: each folder of the path, or each path down to one.
    size_t start = 0;
    for (size_t slash = path.find('/'); slash != std::string_view::npos; slash = path.find('/', slash + 1)) {
        if (wildmatch(glob.pattern, anchored ? path.substr(0, slash) : path.substr(start, slash - start))) return true;
        start = slash + 1;
    }
    return false;
}

bool PathFilter::accepts(std::string_view path) const {
    for (const Glob& glob : excludes_)
        if (matches(glob, path)) return false;
    if (includes_.empty()) return true;
    for (const Glob& glob : includes_)
        if (matches(glob, path)) return true;
    return false;
}

}  // namespace plumacode::shared

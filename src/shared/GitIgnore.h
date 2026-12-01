// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Part of the shared core (src/shared): plain C++20, no Qt, built into both the application and
// plumacode-agent, so that a folder on a server is filtered and searched exactly as a local one.
// Text is UTF-8; paths are relative, with "/" separators.

#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace plumacode::shared {

// Glob matching as git does it (wildmatch): `*` and `?` do not match "/" when `pathname` is
// set, `**` between slashes matches any number of folders, `[a-z]`, `[!x]` and `[^x]` are
// character classes and a backslash escapes the next character. `?` and classes take one
// character (a UTF-8 sequence), not one byte. True if `pattern` matches all of `text`.
bool wildmatch(std::string_view pattern, std::string_view text, bool pathname = true);

// The rules of one .gitignore file (B-05, B-03), as described in gitignore(5):
// - blank lines and lines starting with "#" are skipped; trailing spaces are dropped unless
//   escaped with a backslash;
// - "!" re-includes what an earlier rule excluded;
// - a trailing "/" makes the rule match folders only;
// - a rule with a "/" at the start or in the middle is relative to the .gitignore's folder;
//   one without matches the name at any depth below it.
// Paths are relative to the repository (or the opened folder).
class GitIgnore {
public:
    GitIgnore() = default;
    // `base` is the folder of the .gitignore file, relative to the root, with a trailing "/"
    // ("" for the root itself).
    explicit GitIgnore(std::string_view text, std::string base = {});

    enum class Match { None, Ignored, Included };
    // What the last rule that matches says about `path` (relative to the root). A file inside
    // an ignored folder is not matched by the folder's rule: walkers skip ignored folders.
    Match match(std::string_view path, bool isDir) const;

    bool isEmpty() const { return rules_.empty(); }
    const std::string& base() const { return base_; }

private:
    struct Rule {
        std::string pattern;
        bool negated = false;
        bool dirOnly = false;
        bool anchored = false;  // matched against the whole path below the base
    };
    std::string base_;
    std::vector<Rule> rules_;
};

// Several .gitignore files, the root's first and deeper ones after it: a rule of a deeper file
// wins over the root's, as in git.
class IgnoreRules {
public:
    void add(const GitIgnore* rules) { stack_.push_back(rules); }
    void removeLast() { stack_.pop_back(); }
    size_t size() const { return stack_.size(); }
    bool isIgnored(std::string_view path, bool isDir) const;

private:
    std::vector<const GitIgnore*> stack_;
};

}  // namespace plumacode::shared

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#pragma once

#include <QList>
#include <QString>
#include <QStringView>

namespace plumacode {

// Glob matching as git does it (wildmatch): `*` and `?` do not match "/" when `pathname` is
// set, `**` between slashes matches any number of folders, `[a-z]`, `[!x]` and `[^x]` are
// character classes and a backslash escapes the next character. True if `pattern` matches all
// of `text`.
bool wildmatch(QStringView pattern, QStringView text, bool pathname = true);

// The rules of one .gitignore file (B-05, B-03), as described in gitignore(5):
// - blank lines and lines starting with "#" are skipped; trailing spaces are dropped unless
//   escaped with a backslash;
// - "!" re-includes what an earlier rule excluded;
// - a trailing "/" makes the rule match folders only;
// - a rule with a "/" at the start or in the middle is relative to the .gitignore's folder;
//   one without matches the name at any depth below it.
// Paths are relative to the repository (or the opened folder), with "/" separators.
class GitIgnore {
public:
    GitIgnore() = default;
    // `base` is the folder of the .gitignore file, relative to the root, with a trailing "/"
    // ("" for the root itself).
    explicit GitIgnore(QStringView text, const QString& base = {});

    enum class Match { None, Ignored, Included };
    // What the last rule that matches says about `path` (relative to the root). A file inside
    // an ignored folder is not matched by the folder's rule: walkers skip ignored folders.
    Match match(QStringView path, bool isDir) const;

    bool isEmpty() const { return rules_.isEmpty(); }
    const QString& base() const { return base_; }

private:
    struct Rule {
        QString pattern;
        bool negated = false;
        bool dirOnly = false;
        bool anchored = false;  // matched against the whole path below the base
    };
    QString base_;
    QList<Rule> rules_;
};

// Several .gitignore files, the root's first and deeper ones after it: a rule of a deeper file
// wins over the root's, as in git.
class IgnoreRules {
public:
    void add(const GitIgnore* rules) { stack_.append(rules); }
    void removeLast() { stack_.removeLast(); }
    qsizetype size() const { return stack_.size(); }
    bool isIgnored(QStringView path, bool isDir) const;

private:
    QList<const GitIgnore*> stack_;
};

}  // namespace plumacode

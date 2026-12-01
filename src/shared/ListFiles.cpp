// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "shared/ListFiles.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <list>
#include <system_error>

#include "shared/GitIgnore.h"

namespace fs = std::filesystem;

namespace plumacode::shared {

namespace {

fs::path toPath(std::string_view utf8) {
    return fs::path(std::u8string(utf8.begin(), utf8.end()));
}

std::string toUtf8(const fs::path& path) {
    const std::u8string s = path.u8string();
    return std::string(s.begin(), s.end());
}

std::string readText(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::string text(1024 * 1024, '\0');
    in.read(text.data(), std::streamsize(text.size()));
    text.resize(size_t(in.gcount()));
    return text;
}

char fold(char c) {
    return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c;
}

class Walker {
public:
    Walker(const FolderFilter& filter, const std::atomic<bool>* cancel) : filter_(filter), cancel_(cancel) {}

    std::vector<std::string> list(std::string_view root) {
        std::error_code error;
        const fs::path absolute = fs::absolute(toPath(root), error).lexically_normal();
        if (error) return {};
        if (filter_.gitIgnore) loadRepository(absolute);
        walk(absolute, std::string(), 0);
        return std::move(out_);
    }

private:
    // In a git repository, the rules above the folder apply too: .git/info/exclude, then the
    // .gitignore of the repository's root and of each folder down to this one. Rules are
    // matched against paths from the repository's root, so the folder's path is a prefix.
    void loadRepository(fs::path dir) {
        if (!dir.has_filename()) dir = dir.parent_path();  // a trailing separator
        std::vector<std::string> below;  // folder names from the repository's root down to `dir`
        std::error_code error;
        while (!fs::exists(dir / ".git", error)) {
            if (!dir.has_parent_path() || dir.parent_path() == dir) return;  // not in a repository
            below.insert(below.begin(), toUtf8(dir.filename()));
            dir = dir.parent_path();
        }
        if (const std::string exclude = readText(dir / ".git" / "info" / "exclude"); !exclude.empty())
            push(exclude, std::string());
        fs::path path = dir;
        for (const std::string& name : below) {
            if (const std::string text = readText(path / ".gitignore"); !text.empty()) push(text, prefix_);
            path /= toPath(name);
            prefix_ += name + '/';
        }
    }

    bool push(std::string_view text, std::string base) {
        GitIgnore rules(text, std::move(base));
        if (rules.isEmpty()) return false;
        owned_.push_back(std::move(rules));
        rules_.add(&owned_.back());
        return true;
    }

    void walk(const fs::path& dir, const std::string& relative, int depth) {
        if (depth > 128 || (cancel_ && cancel_->load(std::memory_order_relaxed))) return;
        struct Entry {
            std::string name;
            bool isDir;
        };
        std::vector<Entry> entries;
        bool hasGitIgnore = false;
        std::error_code error;
        for (fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, error), end;
             !error && it != end; it.increment(error)) {
            std::error_code ignored;
            const fs::file_status status = it->symlink_status(ignored);
            const bool isDir = fs::is_directory(status);
            if (fs::is_symlink(status)) {
                if (fs::is_directory(it->status(ignored))) continue;  // not followed: it could loop
            } else if (!isDir && !fs::is_regular_file(status)) {
                continue;  // sockets, devices…
            }
            std::string name = toUtf8(it->path().filename());
            if (!isDir && name == ".gitignore") hasGitIgnore = true;
            entries.push_back({std::move(name), isDir});
        }
        const bool pushed = hasGitIgnore && filter_.gitIgnore && push(readText(dir / ".gitignore"), prefix_ + relative);
        std::vector<std::string> files;
        std::vector<std::string> dirs;
        for (Entry& entry : entries) {
            const std::string path = relative + entry.name;
            const auto& excludes = entry.isDir ? filter_.folderExcludes : filter_.fileExcludes;
            if (matchesAny(excludes, entry.name, path)) continue;
            if (rules_.size() > 0 && rules_.isIgnored(prefix_ + path, entry.isDir)) continue;
            (entry.isDir ? dirs : files).push_back(std::move(entry.name));
        }
        std::sort(files.begin(), files.end(), nameLess);
        std::sort(dirs.begin(), dirs.end(), nameLess);
        for (const std::string& name : files) out_.push_back(relative + name);
        for (const std::string& name : dirs) walk(dir / toPath(name), relative + name + '/', depth + 1);
        if (pushed) rules_.removeLast();
    }

    const FolderFilter& filter_;
    const std::atomic<bool>* cancel_;
    std::string prefix_;  // the folder's path from the repository's root, with a trailing "/"
    std::list<GitIgnore> owned_;  // stable addresses for rules_
    IgnoreRules rules_;
    std::vector<std::string> out_;
};

}  // namespace

bool matchesAny(const std::vector<std::string>& patterns, std::string_view name, std::string_view path) {
    for (const std::string& pattern : patterns)
        if (wildmatch(pattern, pattern.find('/') != std::string::npos ? path : name)) return true;
    return false;
}

bool nameLess(std::string_view a, std::string_view b) {
    const size_t n = std::min(a.size(), b.size());
    for (size_t i = 0; i < n; ++i) {
        const char x = fold(a[i]);
        const char y = fold(b[i]);
        if (x != y) return static_cast<unsigned char>(x) < static_cast<unsigned char>(y);
    }
    if (a.size() != b.size()) return a.size() < b.size();
    return a < b;
}

std::vector<std::string> listFiles(std::string_view root, const FolderFilter& filter, const std::atomic<bool>* cancel) {
    std::error_code error;
    if (root.empty() || !fs::is_directory(toPath(root), error)) return {};
    return Walker(filter, cancel).list(root);
}

}  // namespace plumacode::shared

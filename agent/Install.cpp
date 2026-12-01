// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "Install.h"

#include <dirent.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cctype>
#include <ctime>
#include <string_view>

namespace agent {

namespace {

// "<version>-<12 hex digits>", as the bootstrap names them.
bool looksLikeAgentFolder(std::string_view name) {
    const size_t dash = name.rfind('-');
    if (dash == std::string_view::npos || dash == 0 || name.size() - dash - 1 != 12) return false;
    for (const char c : name.substr(dash + 1))
        if (!std::isxdigit(static_cast<unsigned char>(c))) return false;
    for (const char c : name.substr(0, dash))
        if (!std::isdigit(static_cast<unsigned char>(c)) && c != '.') return false;
    return true;
}

void removeFolder(const std::string& dir) {
    if (DIR* d = ::opendir(dir.c_str())) {
        while (const dirent* e = ::readdir(d)) {
            const std::string_view name = e->d_name;
            if (name != "." && name != "..") ::unlink((dir + '/' + e->d_name).c_str());  // files only
        }
        ::closedir(d);
    }
    ::rmdir(dir.c_str());
}

}  // namespace

void holdAndClean(const std::string& base, const std::string& self) {
    const int lock = ::open((self + "/.lock").c_str(), O_RDONLY | O_CREAT | O_CLOEXEC, 0600);
    if (lock < 0 || ::flock(lock, LOCK_SH | LOCK_NB) != 0) return;  // kept open: held until exit
    DIR* d = ::opendir(base.c_str());
    if (!d) return;
    const std::string selfName = self.substr(self.rfind('/') + 1);
    while (const dirent* e = ::readdir(d)) {
        const std::string name = e->d_name;
        if (name == selfName || !looksLikeAgentFolder(name)) continue;
        const std::string dir = base + '/' + name;
        struct stat st {};
        if (::stat(dir.c_str(), &st) != 0 || !S_ISDIR(st.st_mode) || std::time(nullptr) - st.st_mtime < 600) continue;
        const int other = ::open((dir + "/.lock").c_str(), O_RDONLY | O_CREAT | O_CLOEXEC, 0600);
        if (other < 0) continue;
        if (::flock(other, LOCK_EX | LOCK_NB) == 0) removeFolder(dir);  // no agent runs from it
        ::close(other);
    }
    ::closedir(d);
}

}  // namespace agent

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "shared/Bootstrap.h"

namespace plumacode::shared {

namespace {

// Single quotes for sh: a quote inside becomes '\''.
std::string quoted(std::string_view s) {
    std::string out = "'";
    for (const char c : s) out += c == '\'' ? std::string("'\\''") : std::string(1, c);
    return out + "'";
}

// The uname -s / uname -m pairs each build runs on.
const char* systems(std::string_view name) {
    if (name == "linux-x86_64") return "Linux-x86_64|Linux-amd64";
    if (name == "linux-arm64") return "Linux-aarch64|Linux-arm64";
    if (name == "macos-x86_64") return "Darwin-x86_64";
    if (name == "macos-arm64") return "Darwin-arm64";
    if (name == "freebsd-x86_64") return "FreeBSD-amd64|FreeBSD-x86_64";
    if (name == "freebsd-arm64") return "FreeBSD-arm64|FreeBSD-aarch64";
    return nullptr;
}

}  // namespace

std::string bootstrapScript(std::string_view version, const std::vector<AgentBuild>& builds, std::string_view dir) {
    std::string table;
    for (const AgentBuild& b : builds) {
        const char* match = systems(b.name);
        if (!match) continue;
        table += "  " + std::string(match) + ") name=" + b.name + " sub=" + quoted(std::string(version) + "-" + b.sha256.substr(0, 12)) +
                 " size=" + std::to_string(b.size) + " sum=" + b.sha256 + " ;;\n";
    }
    std::string base;
    if (dir.empty()) base = "\"${XDG_CACHE_HOME:-$HOME/.cache}/plumacode/agent\"";
    else if (dir.substr(0, 2) == "~/") base = "\"$HOME\"/" + quoted(dir.substr(2));
    else base = quoted(dir);

    return "{\n"
           "os=$(uname -s); arch=$(uname -m)\n"
           "case \"$os-$arch\" in\n" + table +
           "  *) echo \"PLUMA-FAIL unsupported $os $arch\"; exit 1 ;;\n"
           "esac\n"
           "base=" + base + "\n"
           "dir=\"$base/$sub\"; agent=\"$dir/plumacode-agent\"\n"
           "if [ ! -x \"$agent\" ]; then\n"
           "  echo \"PLUMA-SEND $name\"\n"
           "  mkdir -p \"$dir\" || { echo \"PLUMA-FAIL cannot create $dir\"; exit 1; }\n"
           "  tmp=\"$dir/.upload.$$\"\n"
           "  head -c \"$size\" > \"$tmp\" || { echo \"PLUMA-FAIL cannot write $tmp\"; exit 1; }\n"
           "  got=$( (sha256sum \"$tmp\" || shasum -a 256 \"$tmp\" || sha256 -q \"$tmp\") 2>/dev/null | cut -d' ' -f1)\n"
           "  if [ \"$got\" != \"$sum\" ]; then rm -f \"$tmp\"; echo \"PLUMA-FAIL checksum\"; exit 1; fi\n"
           "  chmod 700 \"$tmp\" && mv -f \"$tmp\" \"$agent\" || { echo \"PLUMA-FAIL cannot install in $dir\"; exit 1; }\n"
           "  \"$agent\" --version >/dev/null 2>&1 || { rm -f \"$agent\"; echo \"PLUMA-FAIL cannot run programs in $dir\"; exit 1; }\n"
           "fi\n"
           "echo \"PLUMA-READY $name\"\n"
           "exec \"$agent\" \"$base\"\n"
           "}\n";
}

}  // namespace plumacode::shared

// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Part of the shared core (src/shared): plain C++20, no Qt (see GitIgnore.h).

#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace plumacode::shared {

// One build of plumacode-agent that the client carries (phase 7, R-06, R-07–R-09).
struct AgentBuild {
    std::string name;    // "linux-x86_64", "linux-arm64", "macos-arm64", "freebsd-x86_64"…
    uint64_t size = 0;
    std::string sha256;  // hex
};

// The script the client sends to `sh` on the server (ssh HOST sh), as the first thing on the
// connection. It is one compound command, so the shell has read all of it before it runs.
// On the server it:
//   1. picks the build for the server's system from `builds` ("PLUMA-FAIL unsupported …" if
//      there is none);
//   2. if `<dir>/<version>-<first 12 of sha256>/plumacode-agent` is missing, prints
//      "PLUMA-SEND <name>", reads exactly that many bytes (the client sends the binary then and
//      nothing else), checks the SHA-256 with whatever tool the system has, installs it and
//      checks that it can run (a folder mounted noexec cannot);
//   3. prints "PLUMA-READY <name>" and runs the agent in place of the shell, with `dir`.
// A problem ends it with "PLUMA-FAIL <reason>". Lines before the first "PLUMA-" one come from
// the user's shell start-up files and are to be ignored. `dir` is the agents' folder, by
// default `${XDG_CACHE_HOME:-$HOME/.cache}/plumacode/agent` (R-06); a custom one (R-12) may
// start with "~/".
std::string bootstrapScript(std::string_view version, const std::vector<AgentBuild>& builds, std::string_view dir = {});

}  // namespace plumacode::shared

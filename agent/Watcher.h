// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <memory>
#include <string>

#include "Output.h"

namespace agent {

// R-15: tells the client when watched files or folders change, as Event frames. A file is
// watched for its content (written, replaced by an atomic save, deleted, created); a folder
// for its entries (added, removed, renamed). Uses inotify on Linux and kqueue on macOS and
// FreeBSD, on a thread of its own; what the system cannot watch (inotify's limit, too many
// open files) is checked every second instead. Changes are told once they settle (50 ms), one
// event per path.
class Watcher {
public:
    explicit Watcher(Output& out);
    ~Watcher();

    // Each watch() is undone by one unwatch() of the same path.
    void watch(protocol::EventKind kind, const std::string& path);
    void unwatch(protocol::EventKind kind, const std::string& path);

    struct Impl;

private:
    std::unique_ptr<Impl> impl_;
};

}  // namespace agent

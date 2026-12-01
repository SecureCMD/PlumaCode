// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <unistd.h>

#include <cerrno>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>

#include "shared/Protocol.h"

namespace agent {

namespace protocol = plumacode::shared::protocol;

// Frames to stdout, whole, from any thread. If the client is gone the agent exits.
class Output {
public:
    void send(uint32_t id, protocol::Type type, std::string_view payload = {}) {
        const std::string frame = protocol::Writer::frame(id, type, payload);
        const std::lock_guard lock(mutex_);
        const char* p = frame.data();
        size_t left = frame.size();
        while (left > 0) {
            const ssize_t n = ::write(1, p, left);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) _exit(0);
            p += n;
            left -= size_t(n);
        }
    }
    void error(uint32_t id, protocol::ErrorCode code, std::string_view message) {
        protocol::Writer w;
        w.u32(uint32_t(code)).str(message);
        send(id, protocol::Error, w.payload());
    }
    // An error from errno, with the path it is about.
    void systemError(uint32_t id, int error, std::string_view what);

private:
    std::mutex mutex_;
};

protocol::ErrorCode codeOf(int error);

}  // namespace agent

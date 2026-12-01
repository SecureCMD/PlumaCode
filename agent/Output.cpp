// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "Output.h"

#include <cstring>
#include <string>

namespace agent {

protocol::ErrorCode codeOf(int error) {
    switch (error) {
    case ENOENT: return protocol::ErrorCode::NotFound;
    case EEXIST: return protocol::ErrorCode::Exists;
    case EACCES:
    case EPERM:
    case EROFS: return protocol::ErrorCode::Denied;
    case ENOTDIR: return protocol::ErrorCode::NotFolder;
    case EISDIR: return protocol::ErrorCode::IsFolder;
    case ENOSPC:
#ifdef EDQUOT
    case EDQUOT:
#endif
        return protocol::ErrorCode::NoSpace;
    default: return protocol::ErrorCode::Other;
    }
}

void Output::systemError(uint32_t id, int error, std::string_view what) {
    this->error(id, codeOf(error), std::string(what) + ": " + std::strerror(error));
}

}  // namespace agent

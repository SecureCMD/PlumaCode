// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <string>

namespace agent {

// R-06: the installed agents live in `base`/<version>-<hash>/. A running agent holds a shared
// lock on its folder's ".lock" for as long as it runs; at start it removes the other versions'
// folders that no agent holds and that were not installed in the last ten minutes (one may be
// on its way to start). Only folders named like an agent's are touched.
void holdAndClean(const std::string& base, const std::string& self);

}  // namespace agent

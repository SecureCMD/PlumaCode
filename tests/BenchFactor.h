// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QtGlobal>

// How much more time the timing checks allow than their targets (measured on a Mac). CI sets
// PLUMAMD_BENCH_FACTOR for its runners, which are slower and share the machine with other jobs;
// a build with AddressSanitizer is many times slower still, so it only catches the gross cases.
inline double benchFactor() {
#if defined(__SANITIZE_ADDRESS__)
    return 40;
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
    return 40;
#endif
#endif
    const double f = qEnvironmentVariable("PLUMAMD_BENCH_FACTOR").toDouble();
    return f > 0 ? f : 1;
}

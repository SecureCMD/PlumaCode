// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "core/ProcessEnvironment.h"

#include <cstring>

#if defined(Q_OS_MACOS)
#include <crt_externs.h>
#elif defined(Q_OS_UNIX)
extern char** environ;
#endif

namespace plumacode {

QProcessEnvironment systemEnvironment() {
#if defined(Q_OS_UNIX)
#if defined(Q_OS_MACOS)
    char** variables = *_NSGetEnviron();
#else
    char** variables = environ;
#endif
    QProcessEnvironment env;
    for (char** v = variables; v && *v; ++v) {
        const char* equals = std::strchr(*v, '=');
        if (!equals || equals == *v) continue;
        env.insert(QString::fromLocal8Bit(*v, equals - *v), QString::fromLocal8Bit(equals + 1));
    }
    return env;
#else
    return QProcessEnvironment::systemEnvironment();
#endif
}

}  // namespace plumacode

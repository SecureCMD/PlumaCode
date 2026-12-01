// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QString>
#include <QStringList>

namespace plumacode::remote {

// R-01: the hosts of an ssh configuration file (by default ~/.ssh/config), in order and once
// each: the names of its "Host" lines, without patterns ("*", "?", "!"), following "Include"
// (relative to ~/.ssh, with wildcards), as ssh would.
QStringList sshConfigHosts(const QString& configPath = {});

}  // namespace plumacode::remote

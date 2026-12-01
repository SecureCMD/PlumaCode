// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QByteArrayView>

#include <optional>

namespace plumacode {

struct Indentation {
    bool tabs = false;
    int width = 0;  // spaces per level; 0 with tabs: the file does not tell
};

// E-03: how a file is indented, from its first `maxLines` lines ('\n' line endings): tabs or
// spaces, and with spaces, the most frequent change of indentation between consecutive lines.
// nullopt when nothing is indented (the editor's defaults then apply).
std::optional<Indentation> detectIndentation(QByteArrayView text, int maxLines = 1000);

}  // namespace plumacode

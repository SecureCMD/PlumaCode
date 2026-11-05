// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD
//
// CommonMark 0.31 parser with the GitHub Flavored Markdown extensions (tables, task list
// items, strikethrough, extended autolinks). Produces a Tree with exact source positions.

#pragma once

#include <QStringView>

#include "markdown/MdTree.h"

namespace plumamd {

struct ParseOptions {
    bool gfm = true;  // tables, task lists, strikethrough, extended autolinks
};

Tree parse(QStringView text, const ParseOptions& options = {});

}  // namespace plumamd

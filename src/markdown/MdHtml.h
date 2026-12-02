// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// HTML rendering of a Tree, byte-compatible with the reference renderers (commonmark.js /
// cmark-gfm). Used to check the parser against the CommonMark and GFM spec examples, and later
// for "copy as HTML" / export.

#pragma once

#include <QString>

#include "markdown/MdTree.h"

namespace plumamd {

struct HtmlOptions {
    bool tagFilter = false;  // GFM: neutralize <script>, <style>, <iframe>… in raw HTML
};

QString toHtml(const Tree& tree, const HtmlOptions& options = {});

}  // namespace plumamd

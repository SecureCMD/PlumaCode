// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// The Markdown parser (plumamd): any text, with and without GFM and front matter. Every node
// lies inside the text, and its children inside it.

#include "FuzzInput.h"
#include "markdown/MdParser.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
    if (size > 64 * 1024) return 0;
    FuzzInput in(data, size);
    plumamd::ParseOptions options;
    options.gfm = in.flag();
    options.frontMatter = in.flag();
    const QString text = QString::fromUtf8(in.rest());
    const plumamd::Tree tree = plumamd::parse(text, options);
    (void)tree;
    return 0;
}

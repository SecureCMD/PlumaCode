// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Text tools: find with regular expressions (a pattern from the fuzzer over a text from the
// fuzzer, never hanging past its deadline), .gitignore patterns, colour codes, and the line and
// word comparisons behind the change marks.

#include <chrono>

#include "FuzzInput.h"
#include "core/ColourCodes.h"
#include "core/LineDiff.h"
#include "core/WordDiff.h"
#include "shared/GitIgnore.h"
#include "shared/Search.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
    if (size > 32 * 1024) return 0;
    FuzzInput in(data, size);
    const int which = in.byte() % 4;
    const uint8_t flags = in.byte();
    const QByteArray a = in.field();
    const QByteArray b = in.rest();
    namespace sh = plumacode::shared;
    switch (which) {
    case 0: {
        sh::SearchOptions options;
        options.regex = flags & 1;
        options.matchCase = flags & 2;
        options.wholeWord = flags & 4;
        sh::Matcher m;
        std::string error;
        if (!m.setPattern(std::string_view(a.constData(), size_t(a.size())), options, &error)) break;
        const std::string_view text(b.constData(), size_t(b.size()));
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
        size_t last = 0;
        int n = 0;
        m.forEach(text, 0, text.size(), [&](sh::TextRange r) {
            FUZZ_ASSERT(r.start <= r.end && r.end <= text.size() && r.start >= last);
            last = r.start;
            if (n++ < 4) (void)m.replacement(text, r, "[$1\\1$&]");
            return n < 1000;
        }, deadline);
        if (const auto f = m.findForward(text, 0)) FUZZ_ASSERT(f->end <= text.size());
        if (const auto bk = m.findBackward(text, text.size())) FUZZ_ASSERT(bk->end <= text.size());
        break;
    }
    case 1: {
        const std::string_view pattern(a.constData(), size_t(a.size()));
        const std::string_view path(b.constData(), size_t(b.size()));
        (void)sh::wildmatch(pattern, path, flags & 1);
        const sh::GitIgnore rules(pattern, "base");
        (void)rules.match(path, flags & 2);
        break;
    }
    case 2:
        for (const auto& code : plumacode::colours::find(QString::fromUtf8(a + b))) FUZZ_ASSERT(code.start >= 0 && code.length > 0);
        break;
    default: {
        if (const auto changes = plumacode::diffLines(a, b))
            for (qsizetype line = 0; line < 20; ++line) (void)plumacode::mapLine(*changes, line);
        (void)plumacode::worddiff::compare(a, b);
        break;
    }
    }
    return 0;
}

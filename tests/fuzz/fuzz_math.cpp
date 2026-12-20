// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Math in the text (MA-01..03): any text, in both decimal modes. A result read back is the
// same number (format() keeps 15 significant digits); an error column is inside the text.

#include <cmath>

#include "FuzzInput.h"
#include "core/MathExpression.h"

using namespace plumacode::math;

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
    if (size > 4096) return 0;
    FuzzInput in(data, size);
    const Decimal decimal = in.flag() ? Decimal::Comma : Decimal::Point;
    const QString text = QString::fromUtf8(in.rest());

    const Result r = evaluate(text, decimal);
    FUZZ_ASSERT(r.error >= 0 && r.error <= text.size() + 1);
    if (r.ok()) {
        for (Output o : {Output::Decimal, Output::Hexadecimal, Output::Binary}) FUZZ_ASSERT(!format(r, o, decimal).isEmpty());
        // Read back: the same value (rand() aside, which no one can read twice).
        const QString shown = format(r, Output::Decimal, decimal);
        if (!r.logical && std::isfinite(r.value) && !text.contains(QLatin1String("rand"), Qt::CaseInsensitive)) {
            const Result back = evaluate(shown, decimal);
            FUZZ_ASSERT(back.ok());
            const double tolerance = std::max(1e-8, std::fabs(r.value) * 1e-14);
            FUZZ_ASSERT(std::fabs(back.value - r.value) <= tolerance);
        }
    }
    (void)evaluateBeforeEquals(text, decimal);
    (void)selectionExpression(text.split(u'\n'));
    return 0;
}

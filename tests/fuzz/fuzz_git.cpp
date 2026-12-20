// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// What git prints, read back: status, refs, stashes, diffs (and the patches built from their
// lines, as staging a part does), the log, and conflict markers with their resolutions.

#include "FuzzInput.h"
#include "core/Conflicts.h"
#include "core/GitLog.h"
#include "core/GitParse.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
    if (size > 64 * 1024) return 0;
    FuzzInput in(data, size);
    const int which = in.byte() % 4;
    const uint8_t pick = in.byte();
    const QByteArray out = in.rest();
    namespace gp = plumacode::gitparse;
    switch (which) {
    case 0:
        (void)gp::parseStatus(out);
        (void)gp::parseRefs(out);
        (void)gp::parseStashes(out);
        break;
    case 1: {
        const QList<gp::FileDiff> files = gp::parseDiff(out);
        for (const gp::FileDiff& f : files) {
            QList<gp::PatchPart> parts;
            for (int h = 0; h < f.hunks.size(); ++h) {
                gp::PatchPart part{h, {}};
                for (int l = 0; l < f.hunks[h].lines.size(); ++l)
                    if ((l + pick) % 3) part.lines << l;
                parts << part;
            }
            (void)gp::buildPatch(f, parts, pick & 1);
        }
        break;
    }
    case 2: {
        plumacode::gitlog::Graph graph;
        (void)graph.add(plumacode::gitlog::parseLog(out));
        break;
    }
    default: {
        namespace c = plumacode::conflicts;
        const QList<c::Conflict> found = c::find(out);
        for (const c::Conflict& conflict : found) {
            FUZZ_ASSERT(conflict.start < conflict.middle && conflict.middle < conflict.end);
            for (const c::Keep keep : {c::Keep::Ours, c::Keep::Theirs, c::Keep::Both}) (void)c::resolution(out, conflict, keep);
        }
        break;
    }
    }
    return 0;
}

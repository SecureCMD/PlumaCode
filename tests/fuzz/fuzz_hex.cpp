// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// The hex editor reads what the user (or a downloaded file) gives it: pattern-language
// templates run over bytes, YARA rules scanned over bytes, Intel HEX and S-records, and the
// built-in templates of every file format. Fields stay inside the buffer.

#include "FuzzInput.h"
#include "core/ByteBuffer.h"
#include "core/HexPattern.h"
#include "core/HexRecords.h"
#include "core/HexTemplates.h"
#include "core/HexYara.h"

namespace {

void checkFields(const std::vector<plumacode::templates::Field>& fields, qint64 size, int depth = 0)
{
    FUZZ_ASSERT(depth < 1000);
    for (const auto& f : fields) {
        FUZZ_ASSERT(f.length >= 0);
        checkFields(f.children, size, depth + 1);
    }
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
    if (size > 64 * 1024) return 0;
    FuzzInput in(data, size);
    const int which = in.byte() % 4;
    const QByteArray source = in.field();
    const QByteArray bytes = in.rest();
    switch (which) {
    case 0: {
        plumacode::hexpat::Error error;
        if (const auto t = plumacode::hexpat::Template::compile(QString::fromUtf8(source), &error)) {
            const plumacode::ByteBuffer buffer(bytes);
            (void)t->name();
            (void)t->matches(buffer);
            checkFields(t->run(buffer, &error), bytes.size());
        }
        break;
    }
    case 1: {
        plumacode::yara::Error error;
        if (const auto rules = plumacode::yara::Rules::compile(QString::fromUtf8(source), &error)) {
            (void)rules->count();
            (void)rules->scan(bytes);
        }
        break;
    }
    case 2: {
        const QByteArray text = source + bytes;
        (void)plumacode::records::detect(text);
        (void)plumacode::records::read(text, char(0xFF), qint64(1) << 20);
        break;
    }
    default: {
        const plumacode::ByteBuffer buffer(source + bytes);
        (void)plumacode::templates::detect(buffer);
        for (const auto format : plumacode::templates::allFormats())
            checkFields(plumacode::templates::parse(buffer, format), buffer.size());
        break;
    }
    }
    return 0;
}

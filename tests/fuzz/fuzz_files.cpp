// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Files from elsewhere: zip archives (.vsix themes), VS Code and TextMate themes, the SVG of
// images, and text in every encoding (decoded, and UTF-8 encoded back to the same bytes).

#include "FuzzInput.h"
#include "core/SvgCss.h"
#include "core/TextFile.h"
#include "core/ThemeImport.h"
#include "core/Zip.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
    if (size > 128 * 1024) return 0;
    FuzzInput in(data, size);
    const int which = in.byte() % 4;
    const QByteArray bytes = in.rest();
    switch (which) {
    case 0: {
        QString error;
        (void)plumacode::zip::read(bytes, {}, &error);
        break;
    }
    case 1: {
        QString error;
        (void)plumacode::themeimport::convert(bytes, QStringLiteral("Fuzz"), &error);
        (void)plumacode::themeimport::extensionThemes(bytes, QStringLiteral("/ext"));
        break;
    }
    case 2:
        (void)plumacode::svgcss::resolve(bytes, true);
        (void)plumacode::svgcss::dependsOnAppearance(bytes);
        break;
    default: {
        const plumacode::DecodedText decoded = plumacode::decodeText(bytes);
        (void)plumacode::looksBinary(bytes);
        for (const auto encoding : {plumacode::Encoding::Utf8, plumacode::Encoding::Utf16LE, plumacode::Encoding::Utf16BE,
                                    plumacode::Encoding::Latin1})
            (void)plumacode::decodeTextAs(bytes, encoding);
        plumacode::DecodeOptions options;
        options.chunkSize = 7;  // pieces that cut characters and line endings
        QByteArray utf8;
        (void)plumacode::decodeToUtf8(bytes, options, [&](QByteArrayView piece, qsizetype) {
            utf8 += piece;
            return true;
        });
        (void)decoded;
        break;
    }
    }
    return 0;
}

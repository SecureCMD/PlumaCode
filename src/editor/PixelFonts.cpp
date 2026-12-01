// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "editor/PixelFonts.h"

#include <QFontDatabase>
#include <QHash>

#include <algorithm>
#include <cmath>

namespace pixelfonts {

namespace {

struct Font {
    const char* name;  // after "Px437 " / "PxPlus "
    const char* file;  // after "Px437_" / "PxPlus_", without ".ttf"
    int cell;          // character cell height in pixels
};

constexpr Font kFonts[] = {
    {"IBM VGA 8x16", "IBM_VGA_8x16", 16},       {"IBM VGA 9x16", "IBM_VGA_9x16", 16},
    {"IBM EGA 8x14", "IBM_EGA_8x14", 14},       {"IBM MDA", "IBM_MDA", 14},
    {"ToshibaSat 8x16", "ToshibaSat_8x16", 16}, {"IBM BIOS", "IBM_BIOS", 8},
    {"Amstrad PC", "Amstrad_PC", 8},
};
constexpr const char* kVariants[] = {"Px437", "PxPlus"};

struct Entry {
    QString resource;
    int cell = 0;
    bool tried = false;
    bool loaded = false;
};

QHash<QString, Entry>& registry() {
    static QHash<QString, Entry> fonts = [] {
        QHash<QString, Entry> map;
        for (const char* variant : kVariants)
            for (const Font& f : kFonts)
                map.insert(QStringLiteral("%1 %2").arg(QLatin1StringView(variant), QLatin1StringView(f.name)),
                           {QStringLiteral(":/fonts/%1_%2.ttf").arg(QLatin1StringView(variant), QLatin1StringView(f.file)),
                            f.cell});
        return map;
    }();
    return fonts;
}

}  // namespace

QStringList families() {
    QStringList list;
    for (const char* variant : kVariants)
        for (const Font& f : kFonts) list << QStringLiteral("%1 %2").arg(QLatin1StringView(variant), QLatin1StringView(f.name));
    return list;
}

int cellHeight(const QString& family) {
    const auto it = registry().constFind(family);
    return it == registry().constEnd() ? 0 : it->cell;
}

bool ensureLoaded(const QString& family) {
    const auto it = registry().find(family);
    if (it == registry().end()) return false;
    if (!it->tried) {
        it->tried = true;
        it->loaded = QFontDatabase::addApplicationFont(it->resource) >= 0;
    }
    return it->loaded;
}

int crispPixelSize(const QString& family, double points, double dpi, int steps) {
    const int cell = cellHeight(family);
    if (cell == 0) return 0;
    const double pixels = points * dpi / 72.0;
    const int multiple = std::max(1, int(std::lround(pixels / cell)) + steps);
    return multiple * cell;
}

}  // namespace pixelfonts

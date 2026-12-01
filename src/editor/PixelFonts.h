// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// The pixel fonts that come with PlumaCode: a selection from VileR's Ultimate Oldschool PC Font
// Pack (https://int10h.org/oldschool-pc-fonts/, CC BY-SA 4.0), each as Px437 (code page 437,
// as the original hardware) and PxPlus (the same glyphs, with many more characters).
//
// A pixel font is only sharp at its cell height or a whole multiple of it (16, 32… px for an
// 8x16 font); in between, its square pixels are smeared. crispPixelSize() picks that size.
// Each font is loaded the first time it is asked for, not at startup.

#pragma once

#include <QString>
#include <QStringList>

namespace pixelfonts {

// The families that come with PlumaCode, Px437 first.
QStringList families();

// Height in pixels of the font's character cell, or 0 if `family` is not one of them.
int cellHeight(const QString& family);

// Makes `family` available to Qt if it is one of the fonts that come with PlumaCode (once;
// later calls return at once). False if it is not one of them or could not be loaded.
bool ensureLoaded(const QString& family);

// The sharp pixel size for `family` near `points` (a font size in points, for a screen of
// `dpi` logical dots per inch), moved `steps` whole multiples up or down (the zoom), and never
// below the cell height. 0 if `family` is not a pixel font.
int crispPixelSize(const QString& family, double points, double dpi, int steps = 0);

}  // namespace pixelfonts

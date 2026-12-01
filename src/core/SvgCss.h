// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// MD-19: what Qt SVG does not draw of the CSS in SVG files. Qt reads <style> rules, but not
// custom properties ("--ink: #1D1C26" … "fill: var(--ink)") or @media rules: an SVG coloured
// that way, as design tools and hand-written figures do, comes out all black. Before it is
// drawn, each var() is replaced by its value, and the prefers-color-scheme rules of the wanted
// appearance (light or dark) are kept as plain rules, the others dropped. Nor does Qt read
// colours with alpha (rgba(), #RRGGBBAA): they become rgb() and fill-opacity, stroke-opacity…;
// nor feDropShadow: it becomes the blur, offset, flood and merge it stands for. And a
// <clipPath> or <mask> outside <defs>, which Qt draws, goes into one.

#pragma once

#include <QByteArray>

namespace plumacode::svgcss {

// `svg` as Qt can draw it, its custom properties resolved for a light or `dark` appearance.
// Returned as it is (the same bytes) when it needs nothing, and for compressed files (.svgz).
QByteArray resolve(const QByteArray& svg, bool dark);

// Whether `svg` looks different light and dark (has prefers-color-scheme rules), so that a
// change of appearance has to draw it again.
bool dependsOnAppearance(const QByteArray& svg);

}  // namespace plumacode::svgcss

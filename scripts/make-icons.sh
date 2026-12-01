#!/bin/bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 SECURE CODE METADYNAMICS SL
#
# Regenerates the app icons from resources/icons/plumacode.svg (run on macOS: iconutil makes
# the .icns). Usage: scripts/make-icons.sh [build-dir]   (default: build/release)
# Writes resources/icons/hicolor/*, plumacode.ico and plumacode.icns; review and commit them.

set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
build="${1:-$root/build/release}"
icons="$root/resources/icons"

cmake --build "$build" --target make-icons
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
"$build/tools/make-icons/make-icons" "$icons/plumacode.svg" "$tmp"

rm -rf "$icons/hicolor"
cp -R "$tmp/hicolor" "$icons/hicolor"
cp "$tmp/plumacode.ico" "$icons/plumacode.ico"
iconutil -c icns "$tmp/plumacode.iconset" -o "$icons/plumacode.icns"
echo "==> $icons"

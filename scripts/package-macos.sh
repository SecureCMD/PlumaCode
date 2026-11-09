#!/bin/bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 SecureCMD
#
# Builds PlumaCode.app for other Macs and zips it: universal (Apple Silicon and Intel), for
# macOS 12 or later, with Qt inside the bundle, and signed ad hoc (not notarized: the first
# time, macOS asks to allow it in System Settings → Privacy & Security).
#
# Usage: scripts/package-macos.sh [--qt /path/to/Qt/6.x/macos] [--min-macos 12.0] [--arch "arm64;x86_64"]
# Qt is looked up in $QT_PREFIX, then in ~/Qt/<newest 6.x>/macos.
# Result: build/dist/PlumaCode-<version>-macOS.zip

set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
qt="${QT_PREFIX:-}"
min_macos="12.0"
archs="arm64;x86_64"

while [ $# -gt 0 ]; do
    case "$1" in
        --qt) qt="$2"; shift 2 ;;
        --min-macos) min_macos="$2"; shift 2 ;;
        --arch) archs="$2"; shift 2 ;;
        -h|--help) sed -n '4,11p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) echo "Unknown option: $1" >&2; exit 2 ;;
    esac
done

if [ -z "$qt" ]; then
    qt="$(ls -d "$HOME"/Qt/6.*/macos 2>/dev/null | sort -V | tail -1 || true)"
fi
if [ -z "$qt" ] || [ ! -x "$qt/bin/macdeployqt" ]; then
    echo "Qt for macOS not found; pass --qt /path/to/Qt/6.x/macos or set QT_PREFIX." >&2
    exit 1
fi

build="$root/build/dist"
version="$(sed -n 's/^ *VERSION \([0-9.]*\).*/\1/p' "$root/CMakeLists.txt" | head -1)"
zip="$build/PlumaCode-${version:-dev}-macOS.zip"

echo "==> Qt: $qt"
echo "==> Building for macOS $min_macos+, architectures $archs"
cmake -S "$root" -B "$build" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_PREFIX_PATH="$qt" \
    -DCMAKE_OSX_DEPLOYMENT_TARGET="$min_macos" \
    "-DCMAKE_OSX_ARCHITECTURES=$archs" \
    -DPLUMACODE_BUILD_TESTS=OFF >/dev/null
cmake --build "$build"

app="$build/src/PlumaCode.app"
echo "==> Bundling Qt"
"$qt/bin/macdeployqt" "$app"
codesign --force --deep --sign - "$app"
# --deep signs the Finder extension without its sandbox, which Finder requires: again with it,
# then the app over it.
codesign --force --sign - --entitlements "$root/src/macos/FinderExtension/FinderExtension.entitlements" \
    "$app/Contents/PlugIns/PlumaCodeFinder.appex"
codesign --force --sign - "$app"
codesign --verify --deep --strict "$app"

echo "==> Checking the bundle"
# Nothing may load from this machine's folders (Qt's install, Homebrew…).
leaks="$(find "$app" -type f \( -perm -u+x -o -name '*.dylib' \) -exec otool -L {} \; 2>/dev/null \
         | grep -E '^\s+(/Users/|/opt/homebrew/|/usr/local/)' || true)"
if [ -n "$leaks" ]; then
    echo "The bundle still refers to local libraries:" >&2
    echo "$leaks" >&2
    exit 1
fi
echo "    architectures: $(lipo -archs "$app/Contents/MacOS/PlumaCode")"
echo "    minimum macOS: $(plutil -extract LSMinimumSystemVersion raw "$app/Contents/Info.plist")"

rm -f "$zip"
ditto -c -k --sequesterRsrc --keepParent "$app" "$zip"
echo "==> $zip ($(du -h "$zip" | cut -f1))"

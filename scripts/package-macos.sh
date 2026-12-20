#!/bin/bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 SECURE CODE METADYNAMICS SL
#
# Builds PlumaCode.app for other Macs (MAC-04): universal (Apple Silicon and Intel), for macOS
# 12 or later, with Qt inside the bundle, and packs it as a .dmg and a .zip.
#
# Usage: scripts/package-macos.sh [--qt /path/to/Qt/6.x/macos] [--min-macos 12.0]
#            [--arch "arm64;x86_64"] [--sign "Developer ID Application: …"]
#            [--notarize PROFILE | --notary-key AuthKey_XXXX.p8 --notary-key-id ID --notary-issuer UUID]
#            [--agents DIR]
#
# --agents: a folder with the remote agents (plumacode-agent-<os>-<arch>, made by
# scripts/build-agent.sh), copied to Contents/Resources/agents; the macOS ones are signed like
# the rest. Without it the app cannot open folders on servers.
#
# Without --sign it is signed ad hoc: the first time, macOS asks to allow it in System Settings
# → Privacy & Security. With --sign, everything is signed from the inside out with that
# identity and the Hardened Runtime; --notarize then sends the .dmg to Apple with the
# notarytool keychain profile PROFILE (made once with `xcrun notarytool store-credentials`)
# and staples the ticket to the .dmg and to the app in the .zip, so Gatekeeper opens them
# without warnings, also offline. In CI, --notary-key and its ID and issuer use an App Store
# Connect API key instead of a keychain profile.
# Qt is looked up in $QT_PREFIX, then in ~/Qt/<newest 6.x>/macos.
# Result: build/dist/PlumaCode-<version>-macOS.dmg and .zip

set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
qt="${QT_PREFIX:-}"
min_macos="12.0"
archs="arm64;x86_64"
identity="-"
profile=""
notary_key=""
notary_key_id=""
notary_issuer=""
agents=""

while [ $# -gt 0 ]; do
    case "$1" in
        --qt) qt="$2"; shift 2 ;;
        --min-macos) min_macos="$2"; shift 2 ;;
        --arch) archs="$2"; shift 2 ;;
        --sign) identity="$2"; shift 2 ;;
        --notarize) profile="$2"; shift 2 ;;
        --notary-key) notary_key="$2"; shift 2 ;;
        --notary-key-id) notary_key_id="$2"; shift 2 ;;
--notary-issuer) notary_issuer="$2"; shift 2 ;;
        --agents) agents="$(cd "$2" && pwd)"; shift 2 ;;
        -h|--help) sed -n '4,25p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) echo "Unknown option: $1" >&2; exit 2 ;;
    esac
done

notary=()
if [ -n "$profile" ]; then
    notary=(--keychain-profile "$profile")
elif [ -n "$notary_key" ]; then
    if [ -z "$notary_key_id" ] || [ -z "$notary_issuer" ]; then
        echo "--notary-key needs --notary-key-id and --notary-issuer." >&2
        exit 2
    fi
    notary=(--key "$notary_key" --key-id "$notary_key_id" --issuer "$notary_issuer")
fi
if [ ${#notary[@]} -gt 0 ] && [ "$identity" = "-" ]; then
    echo "--notarize needs --sign with a Developer ID Application identity." >&2
    exit 2
fi
if [ -z "$qt" ]; then
    qt="$(ls -d "$HOME"/Qt/6.*/macos 2>/dev/null | sort -V | tail -1 || true)"
fi
if [ -z "$qt" ] || [ ! -x "$qt/bin/macdeployqt" ]; then
    echo "Qt for macOS not found; pass --qt /path/to/Qt/6.x/macos or set QT_PREFIX." >&2
    exit 1
fi

build="$root/build/dist"
version="$(sed -n 's/^ *VERSION \([0-9.]*\).*/\1/p' "$root/CMakeLists.txt" | head -1)"
name="PlumaCode-${version:-dev}-macOS"
zip="$build/$name.zip"
dmg="$build/$name.dmg"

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
# NF-04: the executable without its local symbols (a release build keeps them): megabytes per
# architecture. Before signing, which this would undo.
strip -x "$app/Contents/MacOS/PlumaCode"
rm -rf "$app/Contents/Resources/agents"
if [ -n "$agents" ]; then
    echo "==> Bundling the remote agents"
    mkdir -p "$app/Contents/Resources/agents"
    cp "$agents"/plumacode-agent-* "$app/Contents/Resources/agents/"
    chmod 755 "$app/Contents/Resources/agents"/*
fi

# From the inside out, never with --deep (it would sign the Finder extension without its
# sandbox): Qt's plugins and frameworks, the extension with its entitlements, the app.
echo "==> Signing ($([ "$identity" = "-" ] && echo "ad hoc" || echo "$identity"))"
# The Hardened Runtime (needed for notarization) only with a real identity: its library
# validation refuses ad hoc frameworks, which have no Team ID.
sign=(codesign --force --sign "$identity")
[ "$identity" != "-" ] && sign+=(--options runtime --timestamp)
find "$app/Contents/PlugIns" -name '*.dylib' -print0 | xargs -0 "${sign[@]}"
# The macOS agents are programs (uploaded to Macs that are servers); notarization wants every
# Mach-O inside signed. The Linux and FreeBSD ones are plain resources to it.
find "$app/Contents/Resources" -path '*/agents/plumacode-agent-macos-*' -print0 | xargs -0 -r "${sign[@]}"
find "$app/Contents/Frameworks" -maxdepth 1 \( -name '*.framework' -o -name '*.dylib' \) -print0 \
    | xargs -0 "${sign[@]}"
"${sign[@]}" --entitlements "$root/src/macos/FinderExtension/FinderExtension.entitlements" \
    "$app/Contents/PlugIns/PlumaCodeFinder.appex"
"${sign[@]}" "$app"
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
if ! codesign -d --entitlements - "$app/Contents/PlugIns/PlumaCodeFinder.appex" 2>/dev/null \
        | grep -q com.apple.security.app-sandbox; then
    echo "The Finder extension lost its sandbox." >&2
    exit 1
fi
echo "    architectures: $(lipo -archs "$app/Contents/MacOS/PlumaCode")"
echo "    agents: $(ls "$app/Contents/Resources/agents" 2>/dev/null | wc -l | tr -d ' ')"
echo "    minimum macOS: $(plutil -extract LSMinimumSystemVersion raw "$app/Contents/Info.plist")"

echo "==> Disk image"
staging="$build/dmg"
rm -rf "$staging" "$dmg"
mkdir -p "$staging"
ditto "$app" "$staging/PlumaCode.app"
ln -s /Applications "$staging/Applications"
hdiutil create -quiet -volname "PlumaCode $version" -srcfolder "$staging" -fs HFS+ -format UDZO "$dmg"
rm -rf "$staging"
if [ "$identity" != "-" ]; then
    codesign --force --sign "$identity" --timestamp "$dmg"
fi

if [ ${#notary[@]} -gt 0 ]; then
    echo "==> Notarizing (this takes a few minutes)"
    xcrun notarytool submit "$dmg" "${notary[@]}" --wait --timeout 1h
    xcrun stapler staple "$dmg"
    # The ticket also covers the app: staple it before zipping.
    xcrun stapler staple "$app"
    spctl --assess --type execute -vv "$app"
    spctl --assess --type open --context context:primary-signature -vv "$dmg"
fi

rm -f "$zip"
ditto -c -k --sequesterRsrc --keepParent "$app" "$zip"
echo "==> $dmg ($(du -h "$dmg" | cut -f1))"
echo "==> $zip ($(du -h "$zip" | cut -f1))"

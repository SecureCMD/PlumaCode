#!/bin/bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 SECURE CODE METADYNAMICS SL
#
# Builds the Linux packages (LIN-01) for x86_64.
#
# Usage: scripts/package-linux.sh deb [--agents DIR]
#        scripts/package-linux.sh appimage [--qt /path/to/Qt/6.x/gcc_64] [--agents DIR]
#
#   deb       a .deb that uses the distribution's Qt (6.8 or later): build it on the oldest
#             system it is for (Debian 13). Needs cmake, ninja, g++, dpkg-dev and Qt's -dev
#             packages.
#   appimage  an AppImage with Qt inside (xcb and Wayland), for any distribution with the
#             glibc of the build machine or newer: build it on an old one (Ubuntu 22.04) with
#             Qt from qt.io ($QT_PREFIX or --qt). Downloads linuxdeploy (checked by SHA-256).
#   --agents  a folder with the remote agents (plumacode-agent-<os>-<arch>, made by
#             scripts/build-agent.sh), installed in share/plumacode/agents. Without it the
#             package cannot open folders on servers.
#
# Result: build/dist-linux/PlumaCode-<version>-Linux-amd64.deb or -x86_64.AppImage

set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
kind="${1:-}"
[ $# -gt 0 ] && shift
qt="${QT_PREFIX:-}"
agents=""
while [ $# -gt 0 ]; do
    case "$1" in
        --qt) qt="$2"; shift 2 ;;
        --agents) agents="$(cd "$2" && pwd)"; shift 2 ;;
        *) echo "Unknown option: $1" >&2; exit 2 ;;
    esac
done
case "$kind" in
    deb|appimage) ;;
    -h|--help) sed -n '4,20p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) echo "Usage: $0 deb | appimage [--qt PREFIX] [--agents DIR]" >&2; exit 2 ;;
esac

version="$(sed -n 's/^ *VERSION \([0-9.]*\).*/\1/p' "$root/CMakeLists.txt" | head -1)"
dist="$root/build/dist-linux"
build="$dist/$kind"
mkdir -p "$dist"

configure=(cmake -S "$root" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release
           -DCMAKE_INSTALL_PREFIX=/usr -DPLUMACODE_BUILD_TESTS=OFF -DPLUMACODE_BUILD_TOOLS=OFF)
[ -n "$qt" ] && configure+=(-DCMAKE_PREFIX_PATH="$qt")
configure+=(-DPLUMACODE_AGENTS_DIR="$agents")  # also "": none, even if a previous build had them

echo "==> Building PlumaCode $version ($kind)"
"${configure[@]}" >/dev/null
cmake --build "$build"

if [ "$kind" = deb ]; then
    # dpkg-shlibdeps over the application only: CPack would also hand it the FreeBSD agents,
    # whose libraries no Debian has.
    shlibs="$build/shlibdeps"
    rm -rf "$shlibs" && mkdir -p "$shlibs/debian" && touch "$shlibs/debian/control"
    depends="$(cd "$shlibs" && dpkg-shlibdeps -O --ignore-missing-info "$build/src/plumacode" \
               | sed -n 's/^shlibs:Depends=//p')"
    rm -rf "$shlibs"
    [ -n "$depends" ] || { echo "dpkg-shlibdeps found no dependencies" >&2; exit 1; }
    (cd "$build" && cpack -G DEB -B "$dist" -D CPACK_DEBIAN_PACKAGE_SHLIBDEPS=OFF \
        -D "CPACK_DEBIAN_PACKAGE_DEPENDS=qt6-qpa-plugins, qt6-wayland, $depends" >/dev/null)
    rm -rf "$dist/_CPack_Packages"
    deb="$dist/PlumaCode-$version-Linux-amd64.deb"
    dpkg-deb --info "$deb" | sed -n '/Package:/,$p'
    echo "    agents: $(dpkg-deb -c "$deb" | grep -c 'share/plumacode/agents/plumacode-agent-' || true)"
    echo "==> $deb ($(du -h "$deb" | cut -f1))"
    exit 0
fi

# AppImage: install into an AppDir, then linuxdeploy copies Qt and its plugins next to it.
if [ -z "$qt" ]; then
    qt="$(dirname "$(dirname "$(command -v qmake6 || command -v qmake)")")"
fi
tools="$dist/tools"
mkdir -p "$tools"
fetch() {  # url, file, sha256
    if [ ! -f "$tools/$2" ] || ! echo "$3  $tools/$2" | sha256sum -c --status; then
        curl -fsSL -o "$tools/$2" "$1"
        echo "$3  $tools/$2" | sha256sum -c --quiet
    fi
    chmod +x "$tools/$2"
}
fetch https://github.com/linuxdeploy/linuxdeploy/releases/download/1-alpha-20251107-1/linuxdeploy-x86_64.AppImage \
      linuxdeploy-x86_64.AppImage c20cd71e3a4e3b80c3483cef793cda3f4e990aca14014d23c544ca3ce1270b4d
fetch https://github.com/linuxdeploy/linuxdeploy-plugin-qt/releases/download/1-alpha-20250213-1/linuxdeploy-plugin-qt-x86_64.AppImage \
      linuxdeploy-plugin-qt-x86_64.AppImage 15106be885c1c48a021198e7e1e9a48ce9d02a86dd0a1848f00bdbf3c1c92724

appdir="$build/AppDir"
rm -rf "$appdir"
DESTDIR="$appdir" cmake --install "$build" >/dev/null
appimage="$dist/PlumaCode-$version-Linux-x86_64.AppImage"
rm -f "$appimage"

export PATH="$tools:$PATH"
export QMAKE="$qt/bin/qmake"
export LD_LIBRARY_PATH="$qt/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export EXTRA_PLATFORM_PLUGINS="libqwayland-egl.so;libqwayland-generic.so"
export APPIMAGE_EXTRACT_AND_RUN=1   # no FUSE in containers
export ARCH=x86_64   # appimagetool sees the agents of other architectures too
export LDAI_OUTPUT="$appimage" OUTPUT="$appimage"
(cd "$dist" && linuxdeploy-x86_64.AppImage --appdir "$appdir" \
    --desktop-file "$appdir/usr/share/applications/plumacode.desktop" \
    --icon-file "$appdir/usr/share/icons/hicolor/256x256/apps/plumacode.png" \
    --plugin qt --output appimage)
echo "    platform plugins: $(ls "$appdir/usr/plugins/platforms" | tr '\n' ' ')"
echo "    agents: $(ls "$appdir/usr/share/plumacode/agents" 2>/dev/null | wc -l)"
echo "==> $appimage ($(du -h "$appimage" | cut -f1))"

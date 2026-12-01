#!/bin/bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 SECURE CODE METADYNAMICS SL
#
# Builds plumacode-agent (phase 7) for one server system: the agent, the shared core
# (src/shared) and PCRE2, with zig as a cross compiler. Linux builds are static (musl), so they
# run on any distribution.
#
# Usage: scripts/build-agent.sh TARGET OUTPUT
#   TARGET  a zig target (x86_64-linux-musl, aarch64-linux-musl, x86_64-macos, aarch64-macos,
#           x86_64-freebsd, aarch64-freebsd), or "native" for this machine's cc/c++ (development)
#   OUTPUT  the binary to write
#
# PCRE2 is downloaded as cmake/Pcre2.cmake says (same version and SHA-256) into
# build/agent-deps.

set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
[ $# -eq 2 ] || { sed -n '4,15p' "$0" | sed 's/^# \{0,1\}//'; exit 2; }
target="$1"
out="$2"

version="$(sed -n 's/^ *VERSION \([0-9.]*\).*/\1/p' "$root/CMakeLists.txt" | head -1)"
pcre2_version="$(sed -n 's/^set(PLUMACODE_PCRE2_VERSION \([0-9.]*\))/\1/p' "$root/cmake/Pcre2.cmake")"
pcre2_sha="$(sed -n 's/.*URL_HASH SHA256=\([0-9a-f]*\).*/\1/p' "$root/cmake/Pcre2.cmake")"

if [ "$target" = native ]; then
    cc=(cc) cxx=(c++) static=()
else
    cc=(zig cc -target "$target") cxx=(zig c++ -target "$target") static=()
    case "$target" in *-linux-*) static=(-static) ;; esac
fi

deps="$root/build/agent-deps"
pcre2="$deps/pcre2-$pcre2_version"
if [ ! -f "$pcre2/src/pcre2.h.generic" ]; then
    mkdir -p "$deps"
    tarball="$deps/pcre2-$pcre2_version.tar.gz"
    curl -fsSL -o "$tarball" \
        "https://github.com/PCRE2Project/pcre2/releases/download/pcre2-$pcre2_version/pcre2-$pcre2_version.tar.gz"
    echo "$pcre2_sha  $tarball" | shasum -a 256 -c --quiet
    tar xzf "$tarball" -C "$deps"
fi

work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
cp "$pcre2/src/config.h.generic" "$work/config.h"
cp "$pcre2/src/pcre2.h.generic" "$work/pcre2.h"
cp "$pcre2/src/pcre2_chartables.c.dist" "$work/pcre2_chartables.c"
defines=(-DPCRE2_CODE_UNIT_WIDTH=8 -DPCRE2_STATIC)

# The same files as cmake/Pcre2.cmake.
sources=("$work/pcre2_chartables.c")
for name in auto_possess chkdint compile compile_cgroup compile_class config context convert dfa_match \
            error extuni find_bracket jit_compile maketables match match_data match_next newline ord2utf \
            pattern_info script_run serialize string_utils study substitute substring tables ucd \
            valid_utf xclass; do
    sources+=("$pcre2/src/pcre2_$name.c")
done
pids=()
for src in "${sources[@]}"; do
    "${cc[@]}" -O2 -w -std=c11 "${defines[@]}" -DHAVE_CONFIG_H -DSUPPORT_UNICODE -DHAVE_STDINT_H=1 \
        -DHAVE_INTTYPES_H=1 -I"$work" -I"$pcre2/src" -c "$src" -o "$work/$(basename "$src" .c).o" &
    pids+=($!)
done
for pid in "${pids[@]}"; do wait "$pid"; done

mkdir -p "$(dirname "$out")"
"${cxx[@]}" -std=c++20 -O2 -s -pthread ${static[@]+"${static[@]}"} "${defines[@]}" \
    -DPLUMACODE_AGENT_VERSION="\"$version\"" -I"$root/src" -I"$work" \
    "$root"/agent/*.cpp "$root"/src/shared/*.cpp "$work"/*.o -o "$out"
echo "$out ($(wc -c < "$out" | tr -d ' ') bytes)"

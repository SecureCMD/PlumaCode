#!/bin/bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 SECURE CODE METADYNAMICS SL
#
# Prints the notes of one version from CHANGELOG.md (its "## <version>" section) followed by
# the list of downloads, for the GitHub release. Usage: scripts/release-notes.sh 0.3.0

set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
version="${1:?Usage: $0 VERSION}"

notes="$(awk -v heading="## $version" '
    $0 == heading || index($0, heading " ") == 1 { found = 1; next }
    found && /^## / { exit }
    found { print }' "$root/CHANGELOG.md")"
if [ -z "$(echo "$notes" | tr -d '[:space:]')" ]; then
    echo "CHANGELOG.md has no notes for $version" >&2
    exit 1
fi
echo "$notes" | sed -e '/./,$!d'
cat <<NOTES

## Downloads
- **macOS 12 or later** (Apple Silicon and Intel): \`PlumaCode-$version-macOS.dmg\`, signed and notarized. Open it and drag PlumaCode to Applications.
- **Windows 10 or later** (x64): \`PlumaCode-$version-Windows-x64-Setup.exe\` (installs without administrator rights), or the portable \`PlumaCode-$version-Windows-x64.zip\`. Not signed yet: the first time, SmartScreen asks to confirm ("More info" → "Run anyway").
- **Linux** (x86_64): \`PlumaCode-$version-Linux-x86_64.AppImage\` for any distribution from Ubuntu 22.04 / Debian 12 on (\`chmod +x\` and run), or \`PlumaCode-$version-Linux-amd64.deb\` for Debian 13 and Ubuntu 25.04 or later (\`sudo apt install ./PlumaCode-$version-Linux-amd64.deb\`).

\`SHA256SUMS.txt\` has the checksums.
NOTES

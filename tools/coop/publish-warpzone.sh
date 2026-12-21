#!/bin/bash
# Copyright (C) 2026 s25coop contributors
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Publishes a release build to warpzone.gg as a hosted release (the Warpzone launcher installs and updates from
# there). The player-facing notes are CHANGELOG.md's "## <version>" section; the descriptor goes along.
#   tools/coop/publish-warpzone.sh <version>      (after the build-*.sh scripts and merge-macos.sh <version>)
# Needs the Warpzone CLI (`wz` on PATH or $WZ), WARPZONE_SERVER (default https://warpzone.gg) and
# WARPZONE_PUBLISH_TOKEN in the environment. A published version never changes: raise it for every release.
set -euo pipefail
VERSION=${1:?usage: publish-warpzone.sh <version>}
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
cd "$ROOT"
WZ=${WZ:-wz}
export WARPZONE_SERVER=${WARPZONE_SERVER:-https://warpzone.gg}
: "${WARPZONE_PUBLISH_TOKEN:?WARPZONE_PUBLISH_TOKEN is not set}"
ASSETS=("build/dist/s25coop-$VERSION-linux-x86_64.tar.gz" "build/dist/s25coop-$VERSION-portmaster.zip"
        "build/dist/s25coop-$VERSION-windows-x86_64.zip" "build/dist/s25coop-$VERSION-macos-universal.tar.gz")
for a in "${ASSETS[@]}"; do [ -s "$a" ] || { echo "missing $a: build it first" >&2; exit 1; }; done
tar -xzOf "${ASSETS[0]}" s25coop/VERSION | grep -qx "$VERSION" || { echo "the tarball is not version $VERSION" >&2; exit 1; }
python3 -I -c 'import sys, zipfile; sys.exit(zipfile.ZipFile(sys.argv[1]).read("s25coop/VERSION").decode().strip() != sys.argv[2])' \
    "${ASSETS[1]}" "$VERSION" || { echo "the PortMaster zip is not version $VERSION" >&2; exit 1; }
python3 -I -c 'import sys, zipfile; sys.exit(zipfile.ZipFile(sys.argv[1]).read("s25coop/VERSION").decode().strip() != sys.argv[2])' \
    "${ASSETS[2]}" "$VERSION" || { echo "the Windows zip is not version $VERSION" >&2; exit 1; }
tar -xzOf "${ASSETS[3]}" s25coop/VERSION | grep -qx "$VERSION" || { echo "the macOS tarball is not version $VERSION" >&2; exit 1; }

NOTES="build/dist/notes-$VERSION.md"
sed -n "/^## $(printf '%s' "$VERSION" | sed 's/\./\\./g')\$/,/^## /{/^## /d;p}" CHANGELOG.md > "$NOTES"
grep -q '[^[:space:]]' "$NOTES" || { echo "CHANGELOG.md has no section '## $VERSION'" >&2; exit 1; }
cat "$NOTES"

DESC=packaging/warpzone/s25coop.toml
"$WZ" publish s25coop "$VERSION" --prerelease --name "The Settlers II: Coop $VERSION" --notes "$NOTES" \
    --descriptor "$DESC" "${ASSETS[@]}"
if curl -fsS "$WARPZONE_SERVER/api/v1/games/s25coop/releases/$VERSION" >/dev/null; then echo "published s25coop $VERSION"
else echo "warning: could not read the release back from the server" >&2; fi

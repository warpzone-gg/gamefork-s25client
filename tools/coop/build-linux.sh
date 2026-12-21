#!/bin/bash
# Copyright (C) 2026 s25coop contributors
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Local release build for Linux x86_64 (SteamOS, Mint and other distros whose glibc is at least the build
# machine's): configures build/release-linux, installs into build/stage-linux/s25coop, bundles the shared
# libraries and writes build/dist/s25coop-<version>-linux-x86_64.tar.gz.
#   tools/coop/build-linux.sh <version>
# Downloads and caches live in .state/ (never fetched twice); build output stays under build/.
set -euo pipefail
VERSION=${1:?usage: build-linux.sh <version>}
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
cd "$ROOT"
export CCACHE_DIR="$ROOT/.state/ccache" CCACHE_MAXSIZE=3G
DL="$ROOT/.state/dl/tools"
mkdir -p "$DL" build/dist
STAGE="$ROOT/build/stage-linux/s25coop"
# Warpzone rooms: the pinned libwarpzone package (tools/coop/libwarpzone.sh)
. tools/coop/libwarpzone.sh
WZ=$(libwarpzone_pkg x86_64-linux-gnu)

# Fan campaigns that are fetched, not stored here
tools/coop/fan-campaigns.sh
cmake -S . -B build/release-linux -G Ninja -DCMAKE_BUILD_TYPE=Release -DRTTR_VERSION="$VERSION" \
    -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
    -DCMAKE_INSTALL_PREFIX="$STAGE" -DBUILD_TESTING=OFF -DRTTR_WARPZONE_DIR="$WZ" ${S25COOP_NO_WARPZONE:+-DRTTR_ENABLE_WERROR=OFF}
cmake --build build/release-linux --parallel "${JOBS:-8}"
rm -rf "$STAGE"
cmake --install build/release-linux
install -m755 tools/coop/s25coop.sh tools/coop/install.sh tools/coop/add-to-steam.py tools/coop/s2-extract.py "$STAGE/"
install -m644 tools/coop/s2-help.html "$STAGE/"
# innoextract unpacks the GOG installer of Settlers II (static build, zlib licence)
IE="$DL/innoextract-1.9-linux.tar.xz"
[ -f "$IE" ] || curl -fsSL https://constexpr.org/innoextract/files/innoextract-1.9-linux.tar.xz -o "$IE"
echo "008efe5011476ccc4aae17c3e22038b5a1bc5c7aad2b9d4d869537bf3874d21f  $IE" | sha256sum -c
tmp=$(mktemp -d)
tar -xJf "$IE" -C "$tmp"
install -m755 "$tmp/innoextract-1.9-linux/bin/amd64/innoextract" "$STAGE/bin/"
mkdir -p "$STAGE/licenses/innoextract" && cp "$tmp"/innoextract-1.9-linux/license/* "$STAGE/licenses/innoextract/"
rm -rf "$tmp"
[ -z "$WZ" ] || { mkdir -p "$STAGE/licenses/libwarpzone" && cp "$WZ"/LICENSE-* "$WZ/THIRD-PARTY-NOTICES.html" "$STAGE/licenses/libwarpzone/"; }
cp tools/release/debian/s25rttr.png "$STAGE/s25coop.png"
cp CHANGELOG.md README.md LICENSE "$STAGE/"
echo "$VERSION" > "$STAGE/VERSION"
tools/coop/bundle-linux.sh "$STAGE"
# Smoke test: every binary resolves all its libraries from the bundle or the host.
LD_LIBRARY_PATH="$STAGE/lib" ldd "$STAGE/bin/s25client" | { ! grep 'not found'; }
OUT="$ROOT/build/dist/s25coop-$VERSION-linux-x86_64.tar.gz"
# The launcher's names for the replay charts (B11d): <install dir>/i18n, next to s25coop/
rm -rf "$(dirname "$STAGE")/i18n" && python3 -I tools/coop/replay-i18n.py "$(dirname "$STAGE")/i18n"
tar -czf "$OUT" -C "$(dirname "$STAGE")" s25coop i18n
ls -l "$OUT"

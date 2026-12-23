#!/bin/bash
# Copyright (C) 2026 s25coop contributors
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Release build for macOS on a Mac (Homebrew: cmake ninja boost sdl2 sdl2_mixer gettext miniupnpc; Lua comes
# from external/dev-tools): one architecture, the one of this Mac. The app bundle (RTTR.app, with
# its libraries, ad-hoc signed) goes into build/stage-macos/s25coop next to s25coop.sh and is packed as
# build/dist/s25coop-<version>-macos-<arch>.tar.gz. tools/coop/merge-macos.sh joins an arm64 and an x86_64
# build into the universal package.
#   tools/coop/build-macos.sh <version>
set -euo pipefail
VERSION=${1:?usage: build-macos.sh <version>}
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
cd "$ROOT"
ARCH=$(uname -m)
STAGE="$ROOT/build/stage-macos/s25coop"
BUILD="$ROOT/build/release-macos"
mkdir -p build/dist
# Warpzone rooms: the pinned libwarpzone package (tools/coop/libwarpzone.sh)
. tools/coop/libwarpzone.sh
WZ=$(libwarpzone_pkg universal-apple-darwin)
# Fan campaigns that are fetched, not stored here
tools/coop/fan-campaigns.sh
# No -Werror: Homebrew's Boost moves on (1.92's ptr_container headers warn); Linux CI keeps it on.
cmake -S . -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release -DRTTR_VERSION="$VERSION" \
    ${CCACHE:+-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache} \
    -DCMAKE_INSTALL_PREFIX="$STAGE" -DBUILD_TESTING=OFF -DRTTR_BUILD_UPDATER=OFF -DRTTR_SIGN_BUNDLE_ON_INSTALL=OFF -DRTTR_WARPZONE_DIR="$WZ" \
    -DRTTR_ENABLE_WERROR=OFF
cmake --build "$BUILD" --parallel "${JOBS:-$(sysctl -n hw.ncpu)}"
rm -rf "$STAGE"
# Installs RTTR.app with its libraries (fixup_bundle).
cmake --install "$BUILD"
APP="$STAGE/RTTR.app"
# s25coop.sh starts the client itself: without the Terminal starter and the bundle's Info.plist every file is signed
# on its own (codesign refuses a main executable next to unsigned data in Contents/MacOS), ad hoc.
rm -f "$APP/Contents/MacOS/starter" "$APP/Contents/MacOS/rttr.terminal" "$APP/Contents/Info.plist"
cmake -DCMAKE_HOST_APPLE=1 -DAPP_DIR="$APP" -P tools/release/signAppleBundle.cmake
[ -x "$APP/Contents/MacOS/s25client" ] || { echo "no s25client in $APP" >&2; exit 1; }
install -m755 tools/coop/s25coop.sh tools/coop/s2-extract.py "$STAGE/"
install -m644 tools/coop/s2-help.html "$STAGE/"
[ -z "$WZ" ] || { mkdir -p "$STAGE/licenses/libwarpzone" && cp "$WZ"/LICENSE-* "$WZ/THIRD-PARTY-NOTICES.html" "$STAGE/licenses/libwarpzone/"; }
cp CHANGELOG.md README.md LICENSE "$STAGE/"
echo "$VERSION" > "$STAGE/VERSION"
# Smoke test: the bundled client starts and knows its version.
"$APP/Contents/MacOS/s25client" --version | tee /dev/stderr | grep -q "$VERSION"
# Every library is inside the bundle or part of macOS.
find "$APP" -type f -perm -u+x -o -type f -name '*.dylib' | while read -r f; do
    otool -L "$f" 2>/dev/null | tail -n +2 | awk '{print $1}' | grep -vE '^(/usr/lib/|/System/|@executable_path|@loader_path|@rpath)' \
        | sed "s#^#$f needs #" || true
done | { ! grep . >&2; }
rm -rf "$(dirname "$STAGE")/i18n" && python3 -I tools/coop/replay-i18n.py "$(dirname "$STAGE")/i18n"
OUT="$ROOT/build/dist/s25coop-$VERSION-macos-$ARCH.tar.gz"
tar -czf "$OUT" -C "$(dirname "$STAGE")" s25coop i18n
ls -l "$OUT"

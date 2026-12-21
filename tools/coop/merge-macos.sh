#!/bin/bash
# Copyright (C) 2026 s25coop contributors
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Joins the arm64 and x86_64 macOS packages of tools/coop/build-macos.sh into one universal package (lipo on
# every Mach-O file, then signed ad hoc again): build/dist/s25coop-<version>-macos-universal.tar.gz. Runs on a Mac.
#   tools/coop/merge-macos.sh <version> <arm64.tar.gz> <x86_64.tar.gz>
set -euo pipefail
VERSION=${1:?usage: merge-macos.sh <version> <arm64.tar.gz> <x86_64.tar.gz>}
ARM=$(cd "$(dirname "$2")" && pwd)/$(basename "$2")
X86=$(cd "$(dirname "$3")" && pwd)/$(basename "$3")
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp/arm" "$tmp/x86"
tar -xzf "$ARM" -C "$tmp/arm"
tar -xzf "$X86" -C "$tmp/x86"
is_macho() { [ -f "$1" ] && [ ! -L "$1" ] && case $(xxd -p -l 4 "$1") in feedface|feedfacf|cefaedfe|cffaedfe|cafebabe|bebafeca) true ;; *) false ;; esac; }
n=0
while IFS= read -r -d '' f; do
    rel=${f#"$tmp/arm/"}
    is_macho "$f" || continue
    other="$tmp/x86/$rel"
    is_macho "$other" || { echo "$rel: no x86_64 counterpart" >&2; exit 1; }
    lipo -create "$f" "$other" -output "$f.fat"
    mv "$f.fat" "$f"
    n=$((n + 1))
done < <(find "$tmp/arm" -type f -print0)
[ "$n" -gt 0 ] || { echo "no Mach-O files found" >&2; exit 1; }
# A library only the x86_64 build bundled would be missing on Intel Macs.
while IFS= read -r -d '' f; do
    rel=${f#"$tmp/x86/"}
    is_macho "$f" && ! is_macho "$tmp/arm/$rel" && { echo "$rel: only in the x86_64 build" >&2; exit 1; }
done < <(find "$tmp/x86" -type f -print0)
# lipo invalidated the signatures: sign every Mach-O file ad hoc again, as the build itself does.
APP="$tmp/arm/s25coop/s25client.app"
cmake -DCMAKE_HOST_APPLE=1 -DAPP_DIR="$APP" -P "$ROOT/tools/release/signAppleBundle.cmake"
lipo -info "$APP/Contents/MacOS/s25client"
OUT="$ROOT/build/dist/s25coop-$VERSION-macos-universal.tar.gz"
mkdir -p "$(dirname "$OUT")"
tar -czf "$OUT" -C "$tmp/arm" s25coop i18n
ls -l "$OUT"

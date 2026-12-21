#!/bin/bash
# Copyright (C) 2026 s25coop contributors
# SPDX-License-Identifier: GPL-2.0-or-later
#
# The pinned libwarpzone package (static lib, header, NATIVE_LIBS.txt, licences) for one target, kept in
# .state/libwarpzone/ so it is fetched only once. Sourced by the build scripts:
#   . tools/coop/libwarpzone.sh; WZ=$(libwarpzone_pkg x86_64-linux-gnu)
# It comes from the Warpzone platform's GitHub release, or is copied from $S25COOP_LIBWARPZONE_SRC
# (a folder holding libwarpzone-<version>-<target>/) when that is set. S25COOP_NO_WARPZONE=1: none (empty path),
# the game is then built without Warpzone rooms (test builds only).
LIBWARPZONE_VERSION=${LIBWARPZONE_VERSION:-0.3.73}
LIBWARPZONE_REPO=${LIBWARPZONE_REPO:-warpzone-gg/warpzone}

libwarpzone_pkg() { # libwarpzone_pkg <target> -> prints the package directory
    local target=$1 root name dir tmp ext
    [ "${S25COOP_NO_WARPZONE:-}" = 1 ] && { echo "warning: building without libwarpzone" >&2; return 0; }
    root=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
    name="libwarpzone-$LIBWARPZONE_VERSION-$target"
    dir="$root/.state/libwarpzone/$name"
    if [ ! -f "$dir/include/warpzone.h" ]; then
        mkdir -p "$root/.state/libwarpzone"
        if [ -n "${S25COOP_LIBWARPZONE_SRC:-}" ] && [ -d "$S25COOP_LIBWARPZONE_SRC/$name" ]; then
            cp -a "$S25COOP_LIBWARPZONE_SRC/$name" "$root/.state/libwarpzone/"
        else
            case $target in *windows*) ext=zip ;; *) ext=tar.gz ;; esac
            tmp=$(mktemp -d)
            curl -fsSL "https://github.com/$LIBWARPZONE_REPO/releases/download/v$LIBWARPZONE_VERSION/$name.$ext" \
                -o "$tmp/pkg.$ext" >&2 || { echo "libwarpzone $name: download failed" >&2; rm -rf "$tmp"; return 1; }
            mkdir -p "$tmp/x"
            if [ "$ext" = zip ]; then unzip -q "$tmp/pkg.$ext" -d "$tmp/x" >&2; else tar -xzf "$tmp/pkg.$ext" -C "$tmp/x"; fi
            # The archive holds the package folder itself or its contents.
            if [ -d "$tmp/x/$name" ]; then mv "$tmp/x/$name" "$dir"; else mv "$tmp/x" "$dir"; fi
            rm -rf "$tmp"
        fi
    fi
    [ -f "$dir/include/warpzone.h" ] || { echo "libwarpzone $name: no include/warpzone.h in $dir" >&2; return 1; }
    echo "$dir"
}

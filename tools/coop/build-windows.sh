#!/bin/bash
# Copyright (C) 2026 s25coop contributors
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Local release build for Windows x64: a MinGW-w64 cross build (dependencies from tools/coop/win-deps.sh in
# .state/win) into build/release-windows, staged in build/stage-windows/s25coop and zipped as
# build/dist/s25coop-<version>-windows-x86_64.zip. The launcher starts s25coop.exe (tools/coop/win/s25coop-start.c),
# which runs s25client.exe and reports faults like s25coop.sh does on Linux.
# When the original Settlers II files are in .state/S2 (or $S25COOP_S2_DIR), the build is checked under Wine:
# the client starts, and a campaign mission runs headless with its script.
#   tools/coop/build-windows.sh <version>
set -euo pipefail
VERSION=${1:?usage: build-windows.sh <version>}
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
cd "$ROOT"
export CCACHE_DIR="$ROOT/.state/ccache" CCACHE_MAXSIZE=3G
tools/coop/win-deps.sh
P="$ROOT/.state/win/prefix"
BUILD="$ROOT/build/release-windows"
STAGE="$ROOT/build/stage-windows/s25coop"
mkdir -p build/dist
# Warpzone rooms: the pinned libwarpzone package (tools/coop/libwarpzone.sh)
. tools/coop/libwarpzone.sh
WZ=$(libwarpzone_pkg x86_64-windows-gnu)

# Fan campaigns that are fetched, not stored here
tools/coop/fan-campaigns.sh
cmake -S . -B "$BUILD" -G Ninja -DCMAKE_TOOLCHAIN_FILE=tools/coop/mingw-x86_64.cmake -DCMAKE_BUILD_TYPE=Release \
    -DRTTR_VERSION="$VERSION" -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
    -DCMAKE_INSTALL_PREFIX="$STAGE" -DBUILD_TESTING=OFF -DRTTR_BUILD_UPDATER=OFF -DBoost_USE_STATIC_LIBS=ON \
    -DRTTR_WARPZONE_DIR="$WZ" ${S25COOP_NO_WARPZONE:+-DRTTR_ENABLE_WERROR=OFF}
cmake --build "$BUILD" --parallel "${JOBS:-8}"
rm -rf "$STAGE"
cmake --install "$BUILD"
# Runtime DLLs: GCC's (posix threads), SDL2, SDL2_mixer, Lua. Next to the exe, and in the build dir for the tests.
GCCDIR=$(dirname "$(x86_64-w64-mingw32-g++-posix -print-libgcc-file-name)")
DLLS=("$GCCDIR/libstdc++-6.dll" "$GCCDIR/libgcc_s_seh-1.dll" /usr/x86_64-w64-mingw32/lib/libwinpthread-1.dll
      "$P/bin/SDL2.dll" "$P/bin/SDL2_mixer.dll" "$P/bin/lua52.dll")
cp "${DLLS[@]}" "$STAGE/"
cp "${DLLS[@]}" "$BUILD/"
x86_64-w64-mingw32-gcc -municode -mwindows -O2 -Wall -static -o "$STAGE/s25coop.exe" tools/coop/win/s25coop-start.c \
    -lwinhttp -lshlwapi
rm -f "$STAGE/put your S2-Installation in here"
cp tools/coop/s2-help.html "$STAGE/"
mkdir -p "$STAGE/licenses/libwarpzone" "$STAGE/licenses/SDL2" "$STAGE/licenses/boost" "$STAGE/licenses/gcc"
[ -z "$WZ" ] || cp "$WZ"/LICENSE-* "$WZ/THIRD-PARTY-NOTICES.html" "$STAGE/licenses/libwarpzone/"
cp "$P/share/licenses/SDL2/LICENSE.txt" "$STAGE/licenses/SDL2/" 2>/dev/null || true
cp "$P/share/licenses/SDL2_mixer/LICENSE.txt" "$STAGE/licenses/SDL2/LICENSE-SDL2_mixer.txt" 2>/dev/null || true
printf '%s\n' "Boost Software License 1.0: https://www.boost.org/LICENSE_1_0.txt" > "$STAGE/licenses/boost/LICENSE.txt"
printf '%s\n' "libstdc++, libgcc: GPL 3 with the GCC Runtime Library Exception; libwinpthread: MIT/BSD (MinGW-w64)." \
    > "$STAGE/licenses/gcc/README.txt"
cp CHANGELOG.md README.md LICENSE "$STAGE/"
echo "$VERSION" > "$STAGE/VERSION"

# Every exe and driver DLL finds its DLLs: in the stage or Windows' own.
shopt -s nullglob
for f in "$STAGE"/*.exe "$STAGE"/*.dll "$STAGE"/driver/*/*.dll; do
    for dll in $(x86_64-w64-mingw32-objdump -p "$f" | sed -n 's/^\s*DLL Name: //p'); do
        [ -f "$STAGE/$dll" ] && continue
        [ -f "$(dirname "$f")/$dll" ] && continue
        case "${dll,,}" in
            kernel32.dll|user32.dll|gdi32.dll|advapi32.dll|shell32.dll|shlwapi.dll|ole32.dll|oleaut32.dll|ws2_32.dll|\
            iphlpapi.dll|winmm.dll|imm32.dll|version.dll|setupapi.dll|winhttp.dll|bcrypt.dll|bcryptprimitives.dll|crypt32.dll|secur32.dll|\
            dbghelp.dll|psapi.dll|userenv.dll|opengl32.dll|comdlg32.dll|uuid.dll|ntdll.dll|msvcrt.dll|cfgmgr32.dll|\
            dnsapi.dll|rpcrt4.dll|hid.dll|mswsock.dll|api-ms-win-*) ;;
            *) echo "$f needs $dll: neither in the package nor a Windows system DLL" >&2; exit 1 ;;
        esac
    done
done

# Under Wine: the client starts (--version), a campaign mission runs headless with its script.
S2="${S25COOP_S2_DIR:-$ROOT/.state/S2}"
WINE="$ROOT/.state/win/wine/bin/wine"
if [ -d "$S2/DATA" ] && [ -x "$WINE" ]; then
    export WINEPREFIX="$ROOT/.state/win/wineprefix" WINEDEBUG=-all
    trap '"$ROOT/.state/win/wine/bin/wineserver" -k 2>/dev/null || true' EXIT
    v=$("$WINE" "$STAGE/s25client.exe" --version 2>&1) || true
    echo "$v" | grep "$VERSION" || { echo "s25client.exe --version under Wine: $v" >&2; exit 1; }
    out=$(RTTR_GAME_DIR="Z:${S2//\//\\}" "$WINE" "$BUILD/ai-battle.exe" --test --objective none \
        --map "Z:${S2//\//\\}\\DATA\\MAPS\\MISS201.WLD" --lua "Z:${ROOT//\//\\}\\data\\RTTR\\campaigns\\roman\\MISS201.lua" \
        --test-script "Z:${ROOT//\//\\}\\tests\\coop\\headless\\missionSmoke.lua" --ai aijh --ai aijh \
        --random_init 1 --random_ai_init 1 --maxGF 6000 2>&1) || true
    echo "$out" | tail -n 3
    echo "$out" | grep -q "TEST PASSED" || { echo "headless mission under Wine failed" >&2; exit 1; }
    "$ROOT/.state/win/wine/bin/wineserver" -k || true
    echo "Wine smoke test passed"
else
    echo "warning: no Settlers II files in $S2 or no Wine: Wine smoke test skipped" >&2
fi

OUT="$ROOT/build/dist/s25coop-$VERSION-windows-x86_64.zip"
rm -f "$OUT"
# The launcher's names for the replay charts (B11d): <install dir>/i18n, next to s25coop/
rm -rf "$(dirname "$STAGE")/i18n" && python3 -I tools/coop/replay-i18n.py "$(dirname "$STAGE")/i18n"
python3 -I -c 'import os, sys, zipfile
base, out = sys.argv[1], sys.argv[2]
with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for d, _, files in [w for top in ("s25coop", "i18n") for w in os.walk(os.path.join(base, top))]:
        for f in sorted(files):
            p = os.path.join(d, f)
            z.write(p, os.path.relpath(p, base))' "$(dirname "$STAGE")" "$OUT"
ls -l "$OUT"

#!/bin/bash
# Copyright (C) 2026 s25coop contributors
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Dependencies of the Windows x64 cross build (tools/coop/build-windows.sh), built once with MinGW-w64 (posix
# threads) into .state/win/prefix: boost (static), bzip2, libiconv, miniupnpc (static), the official SDL2 and
# SDL2_mixer MinGW packages and Lua 5.2 from external/dev-tools. Also unpacks a portable Wine (Kron4ek's wow64
# build) into .state/win/wine for the smoke tests. Downloads live in .state/win/dl and are never fetched twice.
#   tools/coop/win-deps.sh
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
W="$ROOT/.state/win"
DL="$W/dl" SRC="$W/src" P="$W/prefix"
TC="$ROOT/tools/coop/mingw-x86_64.cmake"
mkdir -p "$DL" "$SRC" "$P"
[ -f "$P/.done" ] && [ -x "$W/wine/bin/wine" ] && { echo "Windows dependencies are ready in $P"; exit 0; }

fetch() { # fetch <url> <sha256>
    local f="$DL/${1##*/}"
    if [ ! -f "$f" ]; then curl -fsSL "$1" -o "$f.part" || { echo "download of $1 failed" >&2; rm -f "$f.part"; exit 1; }
        mv "$f.part" "$f"; fi
    echo "$2  $f" | sha256sum -c --quiet || { echo "checksum of $f is wrong: deleted, run again" >&2; rm -f "$f"; exit 1; }
}
fetch https://archives.boost.io/release/1.86.0/source/boost_1_86_0.tar.bz2 1bed88e40401b2cb7a1f76d4bab499e352fa4d0c5f31c0dbae64e24d34d7513b
fetch https://github.com/libsdl-org/SDL/releases/download/release-2.32.10/SDL2-devel-2.32.10-mingw.tar.gz 83a5d74012311edc3c0d40ea6faecbe57ad692aa033fa5dc273cc937e3938ff2
fetch https://github.com/libsdl-org/SDL_mixer/releases/download/release-2.8.1/SDL2_mixer-devel-2.8.1-mingw.tar.gz b6c98eecd308aa9922ede0aac466bb5dea6c3e9b9b59dd496009f778c90d83d7
fetch https://sourceware.org/pub/bzip2/bzip2-1.0.8.tar.gz ab5a03176ee106d3f0fa90e381da478ddae405918153cca248e682cd0c4a2269
fetch https://ftp.gnu.org/pub/gnu/libiconv/libiconv-1.17.tar.gz 8f74213b56238c85a50a5329f77e06198771e70dd9a739779f4c02f65d971313
fetch https://miniupnp.tuxfamily.org/files/miniupnpc-2.2.8.tar.gz 05b929679091b9921b6b6c1f25e39e4c8d1f4d46c8feb55a412aa697aee03a93
fetch https://github.com/Kron4ek/Wine-Builds/releases/download/11.21/wine-11.21-amd64-wow64.tar.xz 33f3c5b56b1deb8f6725539ea006f27b5d781b3b4ae6a8a1f492d8af4fb9dc83

if [ ! -x "$W/wine/bin/wine" ]; then
    mkdir -p "$W/wine" && tar -xJf "$DL/wine-11.21-amd64-wow64.tar.xz" -C "$W/wine" --strip-components=1
fi
[ -f "$P/.done" ] && exit 0
cd "$SRC"
for f in boost_1_86_0.tar.bz2 SDL2-devel-2.32.10-mingw.tar.gz SDL2_mixer-devel-2.8.1-mingw.tar.gz bzip2-1.0.8.tar.gz \
         libiconv-1.17.tar.gz miniupnpc-2.2.8.tar.gz; do
    tar -xf "$DL/$f"
done
cp -r SDL2-2.32.10/x86_64-w64-mingw32/* SDL2_mixer-2.8.1/x86_64-w64-mingw32/* "$P/"
(cd bzip2-1.0.8 && x86_64-w64-mingw32-gcc-posix -O2 -c blocksort.c huffman.c crctable.c randtable.c compress.c \
    decompress.c bzlib.c && x86_64-w64-mingw32-ar rcs "$P/lib/libbz2.a" ./*.o && cp bzlib.h "$P/include/")
(cd libiconv-1.17 && ./configure --host=x86_64-w64-mingw32 CC=x86_64-w64-mingw32-gcc-posix --enable-static \
    --disable-shared --disable-nls --prefix="$P" >/dev/null && make -j"$(nproc)" >/dev/null && make install >/dev/null)
(cd miniupnpc-2.2.8 && cmake -S . -B b -G Ninja -DCMAKE_TOOLCHAIN_FILE="$TC" -DCMAKE_BUILD_TYPE=Release \
    -DUPNPC_BUILD_SHARED=OFF -DUPNPC_BUILD_TESTS=OFF -DUPNPC_BUILD_SAMPLE=OFF -DCMAKE_INSTALL_PREFIX="$P" >/dev/null \
    && cmake --build b >/dev/null && cmake --install b >/dev/null)
(cd boost_1_86_0 && ./bootstrap.sh --with-libraries=filesystem,iostreams,locale,program_options,nowide,system,thread,chrono,test >/dev/null \
    && echo "using gcc : mingw : x86_64-w64-mingw32-g++-posix ;" > user-config.jam \
    && ./b2 --user-config=user-config.jam toolset=gcc-mingw target-os=windows address-model=64 architecture=x86 \
        variant=release link=static runtime-link=shared threading=multi threadapi=win32 boost.locale.icu=off \
        boost.locale.iconv=off boost.locale.winapi=on -sNO_BZIP2=1 -sNO_ZLIB=1 -sNO_LZMA=1 -sNO_ZSTD=1 \
        --prefix="$P" -j"$(nproc)" install >/dev/null)
LUA="$ROOT/external/dev-tools/lua"
cp "$LUA"/include/*.h* "$P/include/" && cp "$LUA/win64/lib/liblua52.a" "$P/lib/" && cp "$LUA/win64/lib/lua52.dll" "$P/bin/"
# Sources are only needed for building: keep the downloads, drop the unpacked trees.
rm -rf "$SRC"
touch "$P/.done"
echo "Windows dependencies are ready in $P"

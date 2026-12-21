#!/bin/bash
# Copyright (C) 2026 s25coop contributors
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Local release build of the PortMaster port (aarch64 Linux handhelds): cross-compiles with clang/lld against a
# Debian bullseye arm64 sysroot (glibc 2.31, so stock handheld OSes from about 2020 on run it), draws through
# gl4es on the device's OpenGL ES 2 (statically in the SDL2 video driver), and writes
# build/dist/s25coop-<version>-portmaster.zip ("The Settlers II Coop.sh" + s25coop/).
#   tools/coop/build-portmaster.sh <version>
# Toolchain, sysroot and gl4es are fetched once into .state/portmaster; build output stays under build/.
set -euo pipefail
VERSION=${1:?usage: build-portmaster.sh <version>}
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
cd "$ROOT"
PM="$ROOT/.state/portmaster"
SYSROOT="$PM/sysroot"
QEMU="$PM/hosttools/usr/bin/qemu-aarch64-static"
GL4ES_REV=bc4314d8369f169d3fa81c5ed1b46b3dba4e74a5
FETCH="python3 -I $ROOT/tools/coop/portmaster/debfetch.py --cache $PM/debs"
export CCACHE_DIR="$ROOT/.state/ccache" CCACHE_MAXSIZE=3G

if [ ! -e "$PM/hosttools.done" ]; then
    # clang 14 / lld 14 for the host (its libLLVM and libclang-cpp come with the worker image) and qemu-user
    $FETCH --suite bookworm --arch amd64 --dest "$PM/hosttools" --no-deps \
        clang-14 libclang-common-14-dev lld-14 liblld-14 qemu-user-static
    touch "$PM/hosttools.done"
fi
if [ ! -e "$PM/sysroot.done" ]; then
    $FETCH --suite bullseye --arch arm64 --dest "$SYSROOT" libc6-dev libstdc++-10-dev libgcc-10-dev \
        libboost1.74-dev libboost-filesystem1.74-dev libboost-iostreams1.74-dev libboost-locale1.74-dev \
        libboost-program-options1.74-dev libsdl2-dev libsdl2-mixer-dev liblua5.2-dev libbz2-dev libminiupnpc-dev \
        libsamplerate0-dev zlib1g-dev zlib1g libopusfile0
    touch "$PM/sysroot.done"
fi
# Debian's SDL2 CMake config hard-codes /usr: make it point into the sysroot (for the SDL2_mixer build).
sed -i 's#^set(prefix "/usr")#set(prefix "${CMAKE_SYSROOT}/usr")#' "$SYSROOT/usr/lib/aarch64-linux-gnu/cmake/SDL2/sdl2-config.cmake"
if [ ! -d "$PM/src/gl4es/.git" ]; then
    mkdir -p "$PM/src"
    git clone -q https://github.com/ptitSeb/gl4es "$PM/src/gl4es"
fi
git -C "$PM/src/gl4es" cat-file -e "$GL4ES_REV^{commit}" 2>/dev/null || git -C "$PM/src/gl4es" fetch -q origin "$GL4ES_REV"
git -C "$PM/src/gl4es" -c advice.detachedHead=false checkout -q "$GL4ES_REV"

# SDL2_mixer with its built-in decoders only (stb_vorbis for the OGG music, WAV, timidity for MIDI): bullseye's
# build pulls in fluidsynth and through it PulseAudio, D-Bus and X11 libraries a handheld does not have.
MIXER="$PM/sdl2-mixer-2.6.3"
if [ ! -f "$MIXER/lib/libSDL2_mixer-2.0.so.0" ]; then
    tgz="$PM/src/SDL2_mixer-2.6.3.tar.gz"
    [ -f "$tgz" ] || curl -fsSL -o "$tgz" https://github.com/libsdl-org/SDL_mixer/releases/download/release-2.6.3/SDL2_mixer-2.6.3.tar.gz
    echo "7a6ba86a478648ce617e3a5e9277181bc67f7ce9876605eea6affd4a0d6eea8f  $tgz" | sha256sum -c
    rm -rf build/pm-sdl2-mixer && mkdir -p build/pm-sdl2-mixer && tar -xzf "$tgz" -C build/pm-sdl2-mixer
    cmake -S build/pm-sdl2-mixer/SDL2_mixer-2.6.3 -B build/pm-sdl2-mixer/build -G Ninja \
        -DCMAKE_TOOLCHAIN_FILE="$ROOT/tools/coop/portmaster/aarch64-toolchain.cmake" -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_SHARED_LINKER_FLAGS="-fuse-ld=lld -s" -DCMAKE_INSTALL_PREFIX="$MIXER" -DCMAKE_INSTALL_LIBDIR=lib \
        -DSDL2MIXER_VENDORED=OFF -DSDL2MIXER_SAMPLES=OFF -DSDL2MIXER_CMD=OFF -DSDL2MIXER_FLAC=OFF -DSDL2MIXER_MOD=OFF \
        -DSDL2MIXER_MP3=OFF -DSDL2MIXER_OPUS=OFF -DSDL2MIXER_WAVPACK=OFF -DSDL2MIXER_MIDI_FLUIDSYNTH=OFF \
        -DSDL2MIXER_MIDI_TIMIDITY=ON -DSDL2MIXER_VORBIS=STB
    cmake --build build/pm-sdl2-mixer/build
    cmake --install build/pm-sdl2-mixer/build
    rm -rf build/pm-sdl2-mixer
fi

# Warpzone rooms: the pinned libwarpzone package (tools/coop/libwarpzone.sh)
. tools/coop/libwarpzone.sh
WZ=$(libwarpzone_pkg aarch64-linux-gnu)

BUILD=build/release-portmaster
STAGE="$ROOT/build/stage-portmaster/s25coop"
# Fan campaigns that are fetched, not stored here
tools/coop/fan-campaigns.sh
cmake -S . -B "$BUILD" -G Ninja -DCMAKE_TOOLCHAIN_FILE="$ROOT/tools/coop/portmaster/aarch64-toolchain.cmake" \
    -DCMAKE_BUILD_TYPE=Release -DRTTR_VERSION="$VERSION" -DBUILD_TESTING=OFF \
    -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
    -DCMAKE_EXE_LINKER_FLAGS="-fuse-ld=lld -s" -DCMAKE_SHARED_LINKER_FLAGS="-fuse-ld=lld -s" \
    -DCMAKE_MODULE_LINKER_FLAGS="-fuse-ld=lld -s" \
    -DRTTR_OPENGL=GL4ES -DFETCHCONTENT_SOURCE_DIR_GL4ES="$PM/src/gl4es" -DNOX11=ON -DSTATICLIB=ON \
    -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DCMAKE_INSTALL_PREFIX="$STAGE" -DRTTR_WARPZONE_DIR="$WZ" ${S25COOP_NO_WARPZONE:+-DRTTR_ENABLE_WERROR=OFF} \
    -DSDL_MIXER_INCLUDE_DIR="$MIXER/include/SDL2" -DSDL_MIXER_LIBRARY="$MIXER/lib/libSDL2_mixer.so"
cmake --build "$BUILD" --parallel "${JOBS:-8}"
# gl4es writes its static libGL.a to <top source dir>/lib (already linked into the driver): not ours to keep.
rm -f "$ROOT/lib/libGL.a" && rmdir "$ROOT/lib" 2>/dev/null || true
rm -rf "$(dirname "$STAGE")"
cmake --install "$BUILD"

# Bundle the libraries a handheld does not have. The device brings glibc, libstdc++, SDL2 (its own KMSDRM
# build), GLES/EGL and the sound/input stack; everything else comes from the sysroot into libs.aarch64.
DEVICE='^(ld-linux-aarch64|libc|libm|libdl|libpthread|librt|libresolv|libutil|libstdc\+\+|libgcc_s|libSDL2-2\.0|libGL.*|libEGL|libGLES.*|libdrm|libgbm|libX.*|libxcb.*|libwayland-.*|libasound|libpulse.*|libdbus-1|libudev|libsystemd|libz)\.so'
LIBS="$STAGE/libs.aarch64"
mkdir -p "$LIBS"
needed() { readelf -d "$1" 2>/dev/null | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p'; }
queue=("$STAGE/bin/s25client" "$STAGE/bin/s25edit" $(find "$STAGE/lib" -name '*.so'))
missing=()
while [ ${#queue[@]} -gt 0 ]; do
    f=${queue[0]}; queue=("${queue[@]:1}")
    for name in $(needed "$f"); do
        [[ "$name" =~ $DEVICE ]] && continue
        [ -e "$LIBS/$name" ] && continue
        src=""
        for d in "$MIXER/lib" "$SYSROOT/lib/aarch64-linux-gnu" "$SYSROOT/usr/lib/aarch64-linux-gnu" "$SYSROOT/usr/lib"; do
            [ -e "$d/$name" ] && { src="$d/$name"; break; }
        done
        if [ -z "$src" ]; then missing+=("$name (for ${f##*/})"); continue; fi
        cp -L "$src" "$LIBS/$name"
        queue+=("$LIBS/$name")
    done
done
if [ ${#missing[@]} -gt 0 ]; then printf 'not in the sysroot: %s\n' "${missing[@]}" >&2; exit 1; fi

install -m644 tools/coop/portmaster/README.md tools/coop/portmaster/port.json "$STAGE/"
cp CHANGELOG.md LICENSE "$STAGE/"
cp tools/release/debian/s25rttr.png "$STAGE/cover.png"
mkdir -p "$STAGE/S2" "$STAGE/licenses/libwarpzone" "$STAGE/licenses/gl4es"
echo "Copy the folders DATA and GFX of The Settlers II Gold Edition here." > "$STAGE/S2/PUT DATA AND GFX HERE.txt"
[ -z "$WZ" ] || cp "$WZ"/LICENSE-* "$WZ/THIRD-PARTY-NOTICES.html" "$STAGE/licenses/libwarpzone/"
cp "$PM/src/gl4es/LICENSE" "$STAGE/licenses/gl4es/"
echo "$VERSION" > "$STAGE/VERSION"
install -m755 tools/coop/portmaster/launch.sh "$(dirname "$STAGE")/The Settlers II Coop.sh"

# Smoke test: the packaged binary starts on aarch64 (qemu) with only the bundled libraries plus the base system.
LD_LIBRARY_PATH="$LIBS" "$QEMU" -L "$SYSROOT" "$STAGE/bin/s25client" --version | grep -F "$VERSION"

OUT="$ROOT/build/dist/s25coop-$VERSION-portmaster.zip"
mkdir -p build/dist
python3 -I - "$(dirname "$STAGE")" "$OUT" <<'PY'
import os, sys, zipfile
src, out = sys.argv[1], sys.argv[2]
with zipfile.ZipFile(out + ".part", "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for root, dirs, files in os.walk(src):
        dirs.sort()
        for f in sorted(files):
            p = os.path.join(root, f)
            info = zipfile.ZipInfo.from_file(p, os.path.relpath(p, src))
            info.compress_type = zipfile.ZIP_DEFLATED
            with open(p, "rb") as fh:
                z.writestr(info, fh.read())
os.replace(out + ".part", out)
PY
ls -l "$OUT"

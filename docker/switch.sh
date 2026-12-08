#!/usr/bin/env bash
# Builds equinox-fceumm.nro inside the devkitPro container.
# The CMake build tree lives in a Docker volume (/build) because bind mounts on
# Windows are slow; only the final files are copied back to the repo.
set -euo pipefail

SRC=/src
BUILD=/build/switch
OUT="$SRC/build/docker"
JOBS="${JOBS:-$(nproc)}"
BUILD_TYPE="${BUILD_TYPE:-Release}"

git config --global --add safe.directory '*'

if [ ! -f "$SRC/extern/fceumm/Makefile.libretro" ]; then
    echo "Submodules are missing. Run: git submodule update --init --recursive" >&2
    exit 1
fi

# SDL2 and SDL2_ttf come from devkitPro portlibs.
for pkg in switch-sdl2 switch-sdl2_ttf switch-freetype switch-libpng switch-bzip2 switch-zlib; do
    dkp-pacman -Q "$pkg" >/dev/null 2>&1 || dkp-pacman -S --noconfirm "$pkg"
done

# FCEUmm core as a static library. The frontend takes RGB565 only, so the 32-bit
# picture and the HD packs (always 32-bit) are left out; the command line wins over
# the WANT_32BPP that the libnx block sets.
make -C "$SRC/extern/fceumm" -f Makefile.libretro platform=libnx WANT_32BPP=0 HAVE_HDPACK=0 -j"$JOBS"
CORE_LIB="$SRC/extern/fceumm/fceumm_libretro_libnx.a"

cmake -S "$SRC" -B "$BUILD" \
    -DCMAKE_TOOLCHAIN_FILE=/opt/devkitpro/cmake/Switch.cmake \
    -DCMAKE_BUILD_TYPE="$BUILD_TYPE" \
    -DEQX_CORE_LIB="$CORE_LIB"
cmake --build "$BUILD" --target equinox-fceumm_nro -j"$JOBS"

mkdir -p "$OUT"
cp "$BUILD/equinox-fceumm.nro" "$OUT/equinox-fceumm.nro"
cp "$BUILD/equinox-fceumm.elf" "$OUT/equinox-fceumm.elf"
echo "Done: build/docker/equinox-fceumm.nro"

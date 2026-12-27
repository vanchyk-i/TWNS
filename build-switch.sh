#!/usr/bin/env bash
# Builds TWNS.nro. Run inside the devkitPro image that has the patched FFmpeg/mpv
# (see scripts/switch/build-deps.sh). TEST=1 builds «TWNS тест» in a folder of its own.
set -euo pipefail
: "${DEVKITPRO:=/opt/devkitpro}"
export PATH="$DEVKITPRO/devkitA64/bin:$DEVKITPRO/tools/bin:$PATH"
if [ "${TEST:-0}" = 1 ]; then dir=build_switch_test test=ON; else dir=build_switch test=OFF; fi
cmake -S . -B "$dir" -G Ninja -DPLATFORM_SWITCH=ON -DCMAKE_BUILD_TYPE=Release -DTWNS_TEST=$test \
  "-DPKG_CONFIG_EXECUTABLE=$DEVKITPRO/portlibs/switch/bin/aarch64-none-elf-pkg-config"
ninja -C "$dir" -j"${JOBS:-4}" TWNS.nro

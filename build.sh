#!/bin/bash
# Builds D012Native.vpk (Dissidia 012 native PS Vita build).
# Needs VitaSDK (VITASDK set to its folder), CMake 3.20 or newer, Ninja, Python 3,
# and FFmpeg's ATRAC decoders built for the Vita (vita/build_ffmpeg.sh; FFMPEG_DIR
# is where they were installed, default ~/ffmpeg-vita).
# usage: VITASDK=~/vitasdk ./build.sh        -> build/D012Native.vpk
set -eu
# Default to where setup-wsl.sh installs it.
if [ -z "${VITASDK:-}" ] && [ -x "$HOME/vitasdk/bin/arm-vita-eabi-gcc" ]; then VITASDK=$HOME/vitasdk; fi
: "${VITASDK:?set VITASDK to your VitaSDK folder}"
export VITASDK
export PATH="$VITASDK/bin:$PATH"
here=$(cd "$(dirname "$0")" && pwd)
jobs=${JOBS:-$(nproc 2>/dev/null || echo 2)}
ffmpeg=${FFMPEG_DIR:-$HOME/ffmpeg-vita}
ffmpeg_option=()
if [ -f "$ffmpeg/lib/libavcodec.a" ]; then
    ffmpeg_option=("-DD012_VITA_FFMPEG_DIR=$ffmpeg")
else
    echo "warning: no FFmpeg in $ffmpeg (vita/build_ffmpeg.sh): music and voices will be silent" >&2
fi
# Use ccache if it's installed. Turning it on changes every compile command, which makes ninja rebuild
# everything once, so it's only turned on for a new build folder (or with D012_CCACHE=1) and then stays on.
launcher=()
if command -v ccache >/dev/null; then
    if [ ! -f "$here/build/CMakeCache.txt" ] || [ "${D012_CCACHE:-0}" = 1 ] ||
       grep -q '^CMAKE_CXX_COMPILER_LAUNCHER:.*ccache' "$here/build/CMakeCache.txt"; then
        ccache --max-size=20G >/dev/null
        launcher=(-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache)
    fi
fi
# Regenerate the game code if the recompiler, its settings or EBOOT.ELF changed (REGENERATE=0 skips this),
# then make sure the hand-written code is in it. A build once shipped without hooks because nothing checked.
bash "$here/vita/regenerate.sh"
if [ ! -f "$here/vita/work/generated/generated_unit_0000.cpp" ]; then
  echo "No generated game code in vita/work/generated: put your EBOOT.ELF and the overlays in game/"
  echo "(README.md, \"Preparing the game files\") and build again."
  exit 1
fi
python3 "$here/vita/apply_hot_natives.py" "$here/vita/work/generated" --check
# Tests up to 389 also built a performance counter plugin here; build.bat copies it if it is still there.
rm -f "$here/build/d012_pmu.skprx"
# Line tables (-g1) map the Vita's code back to the generated C++ without changing the code. On with
# LINE_TABLES=1. Switching them recompiles every unit once.
line_tables=OFF
if [ "${LINE_TABLES:-}" = 1 ]; then
  line_tables=ON
  echo "LINE_TABLES=1: line tables on (-g1)"
fi
cmake -S "$here/port-src/port" -B "$here/build" -G Ninja \
  -DD012_LINE_TABLES=$line_tables \
  -DPSPRECOMP_GENERATED_DEBUG=$([ "$line_tables" = ON ] && echo -g1 || echo -g0) \
  -DPSPRECOMP_GENERATED_TUNE="${GENERATED_TUNE--mtune=cortex-a9}" \
  -DPSPRECOMP_GENERATED_SCHED="${GENERATED_SCHED-}" \
  -DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake" \
  -DCMAKE_BUILD_TYPE=Release \
  -DD012_PORTABLEKIT_DIR="$here/PortableKit" \
  -DD012_WORK_DIR="$here/vita/work" \
  -DD012_VITA_LIVEAREA_DIR="$([ -f "$here/vita/livearea/icon0.png" ] && echo "$here/vita/livearea")" \
  -DD012_VITA_SHADER_DIR="$here/vita/shaders_embedded" \
  -DD012_VITA_CHEATS="$([ -f "$here/vita/cheats/ULUS10566.ini" ] && echo "$here/vita/cheats/ULUS10566.ini")" \
  -DD012_INSTALLER_BUILD=OFF \
  -DPORTABLEKIT_RELEASE=ON -DPORTABLEKIT_FFMPEG=OFF \
  -DPORTABLEKIT_STATIC_OVERLAYS=ON -DPORTABLEKIT_OVERLAY_MODULE_MIN_SIZE=1048576 \
  -DPSPRECOMP_GENERATED_JOBS=${GEN_JOBS:-$(( jobs > 20 ? 10 : (jobs+1)/2 ))} -DPSPRECOMP_GENERATED_OPT_LEVEL="${GENERATED_OPT:-3}" \
  ${ffmpeg_option[@]+"${ffmpeg_option[@]}"} ${launcher[@]+"${launcher[@]}"}
ninja -C "$here/build" -j"$jobs" D012Native.vpk
echo "built: $here/build/D012Native.vpk"

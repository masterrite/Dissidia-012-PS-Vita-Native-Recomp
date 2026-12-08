#!/bin/bash
# Builds D012Native.vpk (Dissidia 012 native PS Vita build).
# Needs VitaSDK (VITASDK set to its folder), CMake 3.20 or newer, Ninja, Python 3,
# and FFmpeg's ATRAC decoders built for the Vita (vita/build_ffmpeg.sh; FFMPEG_DIR
# is where they were installed, default ~/ffmpeg-vita).
# usage: VITASDK=~/vitasdk ./build.sh        -> build/D012Native.vpk
set -eu
# Where setup-wsl.sh puts it, when VITASDK is not set.
if [ -z "${VITASDK:-}" ] && [ -x "$HOME/vitasdk/bin/arm-vita-eabi-gcc" ]; then VITASDK=$HOME/vitasdk; fi
: "${VITASDK:?set VITASDK to your VitaSDK folder}"
export VITASDK
export PATH="$VITASDK/bin:$PATH"
here=$(cd "$(dirname "$0")" && pwd)
# The counting build's table (vita/perf/count_blocks.py) belongs only with game
# code that has the counters. A tree unpacked over a counting one (the update
# script copies files in and removes none) still has the table: removed here,
# or the normal build would count nothing but still set the counters up.
if [ -f "$here/vita/work/generated/d012_block_table.cpp" ] &&
   ! grep -qE "count_blocks.py: block (counters|sampling) added" "$here/vita/work/generated/generated_unit_0000.cpp" 2>/dev/null; then
  echo "removing the counting build's block table (this tree's game code has no counters)"
  rm -f "$here/vita/work/generated/d012_block_table.cpp" "$here/vita/work/block_table.txt"
fi
jobs=${JOBS:-$(nproc 2>/dev/null || echo 2)}
ffmpeg=${FFMPEG_DIR:-$HOME/ffmpeg-vita}
ffmpeg_option=()
if [ -f "$ffmpeg/lib/libavcodec.a" ]; then
    ffmpeg_option=("-DD012_VITA_FFMPEG_DIR=$ffmpeg")
else
    echo "warning: no FFmpeg in $ffmpeg (vita/build_ffmpeg.sh): music and voices will be silent" >&2
fi
# ccache, when installed: a file compiled again unchanged comes from its cache.
# Turning it on changes every compile command, which makes ninja rebuild
# everything once, so it is turned on only for a new build folder (or with
# D012_CCACHE=1), and stays on once it is.
launcher=()
if command -v ccache >/dev/null; then
    if [ ! -f "$here/build/CMakeCache.txt" ] || [ "${D012_CCACHE:-0}" = 1 ] ||
       grep -q '^CMAKE_CXX_COMPILER_LAUNCHER:.*ccache' "$here/build/CMakeCache.txt"; then
        ccache --max-size=20G >/dev/null
        launcher=(-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache)
    fi
fi
# The D012 hand-written code (vita/perf/hooks.txt and the native functions)
# must be in the generated game code, or its menu switches would do nothing:
# test 73 shipped without the map hooks because nothing checked.
# The game code, regenerated when the recompiler, its settings or EBOOT.ELF
# changed (vita/regenerate.sh; REGENERATE=0 skips the check).
bash "$here/vita/regenerate.sh"
if [ ! -f "$here/vita/work/generated/generated_unit_0000.cpp" ]; then
  echo "No generated game code in vita/work/generated: put your EBOOT.ELF and the overlays in game/"
  echo "(README.md, \"Preparing the game files\") and build again."
  exit 1
fi
python3 "$here/vita/apply_hot_natives.py" "$here/vita/work/generated" --check
# The block-sampling build (count_blocks.py --sample) also keeps line tables
# (-g1: each instruction's source line, no change to the code itself), so its
# ELF maps the Vita's code back to the generated C++. Other builds do not.
# LINE_TABLES=1 keeps them in any build (the same code; the ELF maps it back
# to the generated C++ for the analysis of where the time goes). Switching it
# on or off changes the compile flags: every unit compiles once.
# The kernel plugin d012_pmu.skprx (port-src/port/vita/pmu_plugin, test 212): the
# Cortex-A9's performance counters, programmed and read in kernel mode on the game
# thread's core. Its weak stub library goes to build/vita_libs, where vita.cmake
# finds it; when the plugin does not build, the game builds without the counters.
mkdir -p "$here/build/vita_libs"
rm -f "$here/build/vita_libs/libD012Pmu_stub_weak.a" "$here/build/d012_pmu.skprx"
if { cmake -S "$here/port-src/port/vita/pmu_plugin" -B "$here/build/pmu_plugin" -G Ninja &&
     ninja -C "$here/build/pmu_plugin"; } > "$here/build/pmu_plugin.log" 2>&1 &&
   cp "$here/build/pmu_plugin/d012_pmu.skprx" "$here/build/d012_pmu.skprx" &&
   stub=$(find "$here/build/pmu_plugin" -name 'lib*_stub_weak.a' | head -n 1) && [ -n "$stub" ] &&
   cp "$stub" "$here/build/vita_libs/libD012Pmu_stub_weak.a"; then
  echo "built: $here/build/d012_pmu.skprx (the performance counters' kernel plugin; install: BUILD.txt)"
else
  echo "d012_pmu.skprx not built; the game builds without the performance counters ($here/build/pmu_plugin.log):"
  grep -E -i "error|undefined|cannot|not found|no such" "$here/build/pmu_plugin.log" | head -n 20
  tail -n 4 "$here/build/pmu_plugin.log"
fi
line_tables=OFF
if [ "${LINE_TABLES:-}" = 1 ]; then
  line_tables=ON
  echo "LINE_TABLES=1: line tables on (-g1)"
elif grep -q "count_blocks.py: block sampling added" "$here/vita/work/generated/generated_unit_0000.cpp" 2>/dev/null; then
  line_tables=ON
  echo "block-sampling build: line tables on (-g1)"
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

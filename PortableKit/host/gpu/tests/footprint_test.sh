#!/bin/sh
# Host test of gxm_renderer.cpp's footprint_opaque : the function and clut_entry are cut out of the
# renderer as they are and compiled with planted textures. ./footprint_test.sh [STATE_FILE]
# (STATE_FILE: a captured state from a battle, ux0:data/D012/state_*.bin, to check Replay 17's gauge masks
# too; it holds game memory: kept local.)
set -e
here=$(cd "$(dirname "$0")" && pwd)
src="$here/../gxm_renderer.cpp"
out=${TMPDIR:-/tmp}/footprint_test
mkdir -p "$out"
python3 - "$src" "$out/extracted.inc" <<'PY'
import sys
s = open(sys.argv[1]).read()
def cut(start, end):
    i = s.index(start); j = s.index(end, i) + len(end)
    return s[i:j]
clut = cut("std::uint32_t clut_entry(", "\n}\n")
fp = cut("template <class Memory>  // (psprecomp::GuestMemory", "    return true;\n}\n")
open(sys.argv[2], "w").write(clut + "\n" + fp)
PY
${CXX:-g++} -std=gnu++20 -O2 -Wall -I"$here/../.." -I"$here/../../../include" -I"$out" "$here/footprint_test.cpp" -o "$out/test"
"$out/test" "$@"

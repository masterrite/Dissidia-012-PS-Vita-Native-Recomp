#!/bin/sh
# Builds reader_bench.cpp (a captured frame's display list through GeState, with a sink that hands draws over
# as ge_pipe_draw does) and prints each state's digest of every draw, for comparing two builds of ge_state.cpp;
# with callgrind, where the reader's instructions go.
#   reader_bench.sh <out dir> <state_*.bin>...      (captured states hold game RAM: keep them local)
#   GE_STATE=<ge_state.cpp> to build another copy (default: PortableKit's)
set -eu
OUT=$1; shift
HERE=$(cd "$(dirname "$0")" && pwd)
PK=$HERE/../../../PortableKit
FLAGS="-std=gnu++20 -O2 -g -I$PK/include -I$PK/host -I$PK/host/gpu -w"
mkdir -p "$OUT"
for f in decoder extra_instructions deflate elf32 guest_memory interpreter nid_registry program_analysis runtime sha256; do
    o=$OUT/core_$f.o
    [ -f "$o" ] && [ "$o" -nt "$PK/src/$f.cpp" ] || g++ $FLAGS -c "$PK/src/$f.cpp" -o "$o"
done
g++ $FLAGS -c "$PK/host/gpu/ge_census.cpp" -o "$OUT/ge_census.o"
g++ $FLAGS -c "${GE_STATE:-$PK/host/gpu/ge_state.cpp}" -o "$OUT/ge_state.o"
g++ $FLAGS -c "$HERE/reader_bench.cpp" -o "$OUT/reader_bench.o"
g++ -o "$OUT/reader_bench" "$OUT/reader_bench.o" "$OUT/ge_state.o" "$OUT/ge_census.o" "$OUT"/core_*.o -pthread
for s in "$@"; do "$OUT/reader_bench" "$s" 1; done

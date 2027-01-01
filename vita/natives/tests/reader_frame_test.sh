#!/bin/sh
# The GE reader of this tree against another tree's (an earlier package), on whole captured frames.
#   reader_frame_test.sh OTHER_TREE STATE...
set -eu
HERE=$(cd "$(dirname "$0")" && pwd); NEW=$HERE/../../../PortableKit; OLD=$1/PortableKit; shift
OUT=${TMPDIR:-/tmp}/reader_frame_test; mkdir -p "$OUT"
for side in OLD NEW; do
    eval PK=\$$side
    ${CXX:-g++} -std=gnu++20 -O2 -w -I"$PK/include" -I"$PK/host" -I"$PK/host/gpu" "$HERE/reader_frame_test.cpp" \
        "$PK/host/gpu/ge_state.cpp" "$PK/host/gpu/ge_census.cpp" $(for f in decoder extra_instructions deflate elf32 \
        guest_memory interpreter nid_registry program_analysis runtime sha256; do echo "$PK/src/$f.cpp"; done) -o "$OUT/$side" -pthread
done
bad=0
for s in "$@"; do
    a=$("$OUT/OLD" "$s" 3 | tail -1); b=$("$OUT/NEW" "$s" 3 | tail -1)
    [ "$a" = "$b" ] && echo "same: $b" || { echo "DIFFERENT $s: $a / $b"; bad=1; }
done
exit $bad

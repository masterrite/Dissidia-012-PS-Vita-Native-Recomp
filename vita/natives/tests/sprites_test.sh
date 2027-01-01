#!/bin/sh
# Builds and runs sprites_test.cpp against the local generated code.
#   sprites_test.sh <generated dir> <out dir> [compiler] [-O level] [cases] [seed]
# The generated dir must have had vita/apply_hot_natives.py run on it (for d012_native_088D16F4_quads.inc).
set -eu
GEN=$1; OUT=$2; CXX=${3:-g++}; OPT=${4:--O3}; CASES=${5:-20000}; SEED=${6:-1}
OPT="$OPT -DD012_NATIVES_SWITCH"   # the tests run the generated code too
HERE=$(cd "$(dirname "$0")" && pwd)
PK=$HERE/../../../PortableKit/include
mkdir -p "$OUT"
$CXX -std=gnu++20 $OPT -fno-math-errno ${CXXFLAGS:-} -I"$PK" -I"$GEN" -I"$HERE" "$HERE/sprites_test.cpp" \
    -o "$OUT/sprites_test" -Wall -Wno-unused-function -Wno-unused-label ${LDFLAGS:-}
${RUN:-} "$OUT/sprites_test" "$CASES" "$SEED"

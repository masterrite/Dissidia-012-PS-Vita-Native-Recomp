#!/bin/sh
# Builds and runs packet_test.cpp (model packets, d012_model_packet.hpp) on a captured state, then planted
# faults, which the test must fail.
#   packet_test.sh STATE [cases] [seed]     (the state holds game RAM: kept local; FAULTS=0: no faults)
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
PK=$HERE/../../../PortableKit
OUT=${TMPDIR:-/tmp}/packet_test
mkdir -p "$OUT"
FLAGS="-std=gnu++20 -O2 -DD012_PACKET_TEST=1 -fno-math-errno -I$PK/include -I$PK/host -I$PK/host/gpu -I$HERE"
CXX=${CXX:-g++}
OBJS=""
for f in $PK/src/decoder $PK/src/extra_instructions $PK/src/deflate $PK/src/elf32 $PK/src/guest_memory $PK/src/interpreter \
         $PK/src/nid_registry $PK/src/program_analysis $PK/src/runtime $PK/src/sha256 $PK/host/gpu/ge_census; do
    o=$OUT/$(basename $f).o
    [ -f "$o" ] && [ "$o" -nt "$f.cpp" ] || $CXX $FLAGS -w -c "$f.cpp" -o "$o"
    OBJS="$OBJS $o"
done
build() {   # build <ge_state.cpp> <directory of the natives> <binary>
    $CXX $FLAGS -w -c "$1" -o "$3.ge.o"
    $CXX $FLAGS -Wall -I"$2" "$HERE/packet_test.cpp" "$3.ge.o" $OBJS -o "$3" -pthread
}
build "$PK/host/gpu/ge_state.cpp" "$HERE/.." "$OUT/packet_test"
"$OUT/packet_test" "$@"
[ "${FAULTS:-1}" = 0 ] && exit 0
caught=0; total=0
fault() {   # fault <file> <sed expression> <what it breaks>
    total=$((total + 1))
    rm -rf "$OUT/fault"; mkdir -p "$OUT/fault"
    cp "$HERE"/../*.hpp "$HERE"/../*.inc "$OUT/fault/" 2>/dev/null || true
    cp "$PK/host/gpu/ge_state.cpp" "$OUT/fault/"
    sed -i "$2" "$OUT/fault/$1"
    from="$HERE/../$1"; [ "$1" = ge_state.cpp ] && from="$PK/host/gpu/$1"
    if cmp -s "$OUT/fault/$1" "$from"; then echo "fault $total did not apply: $3"; exit 1; fi
    build "$OUT/fault/ge_state.cpp" "$OUT/fault" "$OUT/packet_fault"
    if "$OUT/packet_fault" "$STATE" 300 1 > "$OUT/fault.log" 2>&1; then echo "fault $total NOT caught: $3"
    else caught=$((caught + 1)); echo "fault $total caught: $3"; fi
}
STATE=$1
fault d012_model_packet.hpp 's/if (chosen != 0u \&\& static_cast<std::int32_t>(n) > 0) out.push_back.*$//' "the chosen-part list not copied"
fault d012_model_packet.hpp 's/out.push_back({record + 128u, 64u});//' "the parts' matrices not copied"
fault d012_model_packet.hpp 's/out.push_back({model, kModelBlockSize});/out.push_back({model, 144u});/' "the model's world matrix not copied"
fault ge_state.cpp 's/if (stall != 0u \&\& stall - at < 4u \* packet_words) .*$//' "a packet read before it is all written"
echo "planted faults: $caught of $total caught"

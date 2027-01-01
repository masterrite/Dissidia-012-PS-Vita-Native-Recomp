#!/bin/sh
# Builds and runs ground_test.cpp against the local generated code.
#   ground_test.sh <generated dir> <out dir> [compiler] [-O level] [cases] [seed] [which: 1 probe, 2 height]
# The generated dir must have had vita/apply_hot_natives.py run on it (the natives' hooks and headers).
# The units the test links: those holding the two queries and what they call.
set -eu
GEN=$1; OUT=$2; CXX=${3:-g++}; OPT=${4:--O3}; CASES=${5:-20000}; SEED=${6:-1}; KINDS=${7:-3}
OPT="$OPT -DD012_NATIVES_SWITCH"   # the tests run the generated code too
HERE=$(cd "$(dirname "$0")" && pwd)
PK=$HERE/../../../PortableKit/include
mkdir -p "$OUT"
UNITS=""
for label in L_08896CBC L_088976E4 L_08899D14 L_08899968 L_0889D994 L_0889DAD8 L_0889D96C L_0889D980 L_08935524 \
             L_08935828 L_089A34C0 L_089A34F4 L_089A3528 L_089A3590 L_0885BE40 L_0889877C L_0889740C L_088972C4; do
    UNITS="$UNITS $(grep -l "^$label:" "$GEN"/generated_unit_*.cpp)"
done
UNITS=$(echo $UNITS | tr ' ' '\n' | sort -u)
: > "$OUT/ground_units.inc"; : > "$OUT/ground_units_register.inc"
for f in $UNITS; do
    sed -n 's/^void \(register_recomp_unit_[0-9]*\)(CorpusRuntime &runtime) {$/\1/p' "$f" | while read -r name; do
        echo "void $name(CorpusRuntime &);" >> "$OUT/ground_units.inc"
        echo "psprecomp::$name(registrar);" >> "$OUT/ground_units_register.inc"
    done
done
OBJS=""
for f in $UNITS; do
    o=$OUT/$(basename "$f" .cpp)$(echo "$CXX$OPT" | tr -c 'A-Za-z0-9' _).o
    if [ ! -f "$o" ] || [ "$f" -nt "$o" ] || [ "$GEN/d012_native_ground.hpp" -nt "$o" ]; then
        $CXX -std=gnu++20 $OPT -fno-math-errno -I"$PK" -I"$GEN" -c "$f" -o "$o" -w
    fi
    OBJS="$OBJS $o"
done
$CXX -std=gnu++20 $OPT -fno-math-errno -I"$PK" -I"$GEN" -I"$OUT" -I"$HERE" \
    -include "$HERE/psp_maths_switch.h" -c "$HERE/ground_test.cpp" -o "$OUT/ground_test.o" -Wall -Wno-unused-function
$CXX -o "$OUT/ground_test" "$OUT/ground_test.o" $OBJS -Wl,--unresolved-symbols=ignore-all ${LDFLAGS:-}
${RUN:-} "$OUT/ground_test" "$CASES" "$SEED" "$KINDS"

#!/bin/sh
# Builds and runs points_test.cpp against the local generated code.
#   points_test.sh <generated dir> <out dir> [compiler] [-O level] [cases] [seed]
# The generated dir must have had vita/apply_hot_natives.py run on it.
set -eu
GEN=$1; OUT=$2; CXX=${3:-g++}; OPT=${4:--O3}; CASES=${5:-20000}; SEED=${6:-1}
OPT="$OPT -DD012_NATIVES_SWITCH"   # the tests run the generated code too
HERE=$(cd "$(dirname "$0")" && pwd)
PK=$HERE/../../../PortableKit/include
mkdir -p "$OUT"
UNITS=""
for label in L_08831994 L_0883E79C L_08837D18 L_08812664 L_088350AC L_08835174 L_088369A4 L_088352E8 L_08811F44 \
             L_08835418 L_089A3EFC L_089B0E78 L_089985B0 L_08835134 L_089A3FB8 L_0886B590 L_089A3F40 L_089A3868 \
             L_089A34C0 L_089A3EBC L_08835358 L_089B1224; do
    UNITS="$UNITS $(grep -l "^$label:" "$GEN"/generated_unit_*.cpp || true)"
done
UNITS=$(echo $UNITS | tr ' ' '\n' | sort -u)
: > "$OUT/points_units.inc"; : > "$OUT/points_units_register.inc"
for f in $UNITS; do
    sed -n 's/^void \(register_recomp_unit_[0-9]*\)(CorpusRuntime &runtime) {$/\1/p' "$f" | while read -r name; do
        echo "void $name(CorpusRuntime &);" >> "$OUT/points_units.inc"
        echo "psprecomp::$name(registrar);" >> "$OUT/points_units_register.inc"
    done
done
FLAGS="-std=gnu++20 $OPT -fno-math-errno"
OBJS=""
for f in $UNITS; do
    o=$OUT/$(basename "$f" .cpp)$(echo "$CXX$OPT" | tr -c 'A-Za-z0-9' _).o
    if [ ! -f "$o" ] || [ "$f" -nt "$o" ] || [ "$GEN/d012_native_points.hpp" -nt "$o" ]; then
        $CXX $FLAGS -I"$PK" -I"$GEN" -c "$f" -o "$o" -w
    fi
    OBJS="$OBJS $o"
done
$CXX $FLAGS -I"$PK" -I"$GEN" -I"$OUT" -I"$HERE" -include "$HERE/psp_maths_switch.h" -c "$HERE/points_test.cpp" -o "$OUT/points_test.o" -Wall -Wno-unused-function -Wno-address
$CXX -o "$OUT/points_test" "$OUT/points_test.o" $OBJS -Wl,--unresolved-symbols=ignore-all ${LDFLAGS:-}
${RUN:-} "$OUT/points_test" "$CASES" "$SEED"

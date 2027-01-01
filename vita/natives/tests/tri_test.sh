#!/bin/sh
# Builds and runs tri_test.cpp against the local generated code.
#   tri_test.sh <generated dir> <out dir> [compiler] [-O level] [cases] [seed] [which: 1 triangles, 2 nearest]
# The generated dir must have had vita/apply_hot_natives.py run on it (the natives' headers are copied there).
# FAULT=n plants error n in a copy of d012_native_tri.hpp, which the test must catch.
set -eu
GEN=$1; OUT=$2; CXX=${3:-g++}; OPT=${4:--O3}; CASES=${5:-20000}; SEED=${6:-1}; WHICH=${7:-3}
OPT="$OPT -DD012_NATIVES_SWITCH"   # the tests run the generated code too
HERE=$(cd "$(dirname "$0")" && pwd)
PK=$HERE/../../../PortableKit/include
mkdir -p "$OUT"
UNITS=""
for label in L_08860230 L_0885FE94 L_0886871C L_089A38E0 L_089A38A8 L_089A3B30 L_089A3B10 L_089A3AF0 L_089A3C18 \
             L_089A3F40 L_089A4030 L_089A4500 L_089A39B4 L_089A3A44 L_089A3B50 L_089A3868 L_089A383C L_089A3890; do
    UNITS="$UNITS $(grep -l "^$label:" "$GEN"/generated_unit_*.cpp)"
done
UNITS=$(echo $UNITS | tr ' ' '\n' | sort -u)
: > "$OUT/tri_units.inc"; : > "$OUT/tri_units_register.inc"
for f in $UNITS; do
    sed -n 's/^void \(register_recomp_unit_[0-9]*\)(CorpusRuntime &runtime) {$/\1/p' "$f" | while read -r name; do
        echo "void $name(CorpusRuntime &);" >> "$OUT/tri_units.inc"
        echo "psprecomp::$name(registrar);" >> "$OUT/tri_units_register.inc"
    done
done
HEADERS=$HERE/..
if [ -n "${FAULT:-}" ]; then
    HEADERS=$OUT/fault$FAULT; mkdir -p "$HEADERS"; cp "$HERE"/../d012_*.hpp "$HEADERS"/
    F=$HEADERS/d012_native_tri.hpp
    case $FAULT in
        1) sed -i 's/if (ly <= lx) axis = lz <= lx ? 0u : 2u;/if (ly < lx) axis = lz <= lx ? 0u : 2u;/' "$F";;
        2) sed -i 's/        out2 = hi2 <= hi1 ? b_hi : a_hi;/        out2 = hi2 < hi1 ? b_hi : a_hi;/' "$F";;
        3) sed -i 's/    if (!(psprecomp_mul_s(d0, d1) <= 0.0f)) l = 2, x = 0, y = 1;/    if (psprecomp_mul_s(d0, d1) > 0.0f \&\& false) l = 2, x = 0, y = 1;/' "$F";;
        4) sed -i 's/const float offset2 = dot<4u>(f, n2, b\[0\]);/const float offset2 = dot<3u>(f, n2, b[0]);/' "$F";;
        5) sed -i 's/    if (t <= 1.0f) {/    if (t < 1.0f) {/' "$F";;
        6) sed -i 's/        if (off\[i\] < 0.0f) dist\[i\] = table\[i\];/        if (off[i] < 0.0f) dist[i] = 0.0f;/' "$F";;
        7) sed -i 's/    vf::put<3u, 4u>(f, r3.data());/    (void)0;/' "$F";;
        8) sed -i 's/    vf::vcmp<0u, 1u, 4u, 1u>(f);\n    return ((f.cc >> 5u) \& 1u) != 0u;/X/; s/    return ((f.cc >> 5u) \& 1u) != 0u;/    return a == b;/; s/    vf::vcmp<0u, 1u, 4u, 1u>(f);/    (void)0;/' "$F";;
    esac
    cmp -s "$F" "$HERE/../d012_native_tri.hpp" && { echo "fault $FAULT not planted"; exit 3; }
fi
OBJS=""
for f in $UNITS; do
    o=$OUT/$(basename "$f" .cpp)$(echo "$CXX$OPT" | tr -c 'A-Za-z0-9' _).o
    if [ ! -f "$o" ] || [ "$f" -nt "$o" ]; then
        $CXX -std=gnu++20 $OPT -fno-math-errno -I"$PK" -I"$GEN" -c "$f" -o "$o" -w
    fi
    OBJS="$OBJS $o"
done
$CXX -std=gnu++20 $OPT -fno-math-errno -I"$PK" -I"$HEADERS" -I"$GEN" -I"$OUT" -I"$HERE" -include "$HERE/psp_maths_switch.h" -c "$HERE/tri_test.cpp" \
    -o "$OUT/tri_test.o" -Wall -Wno-unused-function -Wno-address
$CXX -o "$OUT/tri_test" "$OUT/tri_test.o" $OBJS -Wl,--unresolved-symbols=ignore-all ${LDFLAGS:-}
${RUN:-} "$OUT/tri_test" "$CASES" "$SEED" "$WHICH"

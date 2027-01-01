#!/bin/sh
# Builds and runs collision_test.cpp against the local generated code.
#   collision_test.sh <generated dir> <out dir> [compiler] [-O level] [cases] [seed] [which: 1 ray, 2 sphere, 4 movement]
# The generated dir must have had vita/apply_hot_natives.py run on it (the natives' hooks and headers).
# The units the test links: those holding the queries and what they call. Calls into any
# other unit are never made (the test's runtime sends every call through its own table) and stay unresolved.
# FAULT=n plants error n (1-4) in a copy of the native's header, which the test must catch.
set -eu
GEN=$1; OUT=$2; CXX=${3:-g++}; OPT=${4:--O3}; CASES=${5:-20000}; SEED=${6:-1}; KINDS=${7:-7}
OPT="$OPT -DD012_NATIVES_SWITCH"   # the tests run the generated code too
HERE=$(cd "$(dirname "$0")" && pwd)
PK=$HERE/../../../PortableKit/include
mkdir -p "$OUT"
UNITS=""
for label in L_0889BEB0 L_0889C708 L_0889CF04 L_088978C4 L_088735E4 L_0889DC30 L_0889DDBC L_088972C4 L_089A34C0; do
    UNITS="$UNITS $(grep -l "^$label:" "$GEN"/generated_unit_*.cpp)"
done
UNITS=$(echo $UNITS | tr ' ' '\n' | sort -u)
: > "$OUT/collision_units.inc"; : > "$OUT/collision_units_register.inc"
for f in $UNITS; do
    sed -n 's/^void \(register_recomp_unit_[0-9]*\)(CorpusRuntime &runtime) {$/\1/p' "$f" | while read -r name; do
        echo "void $name(CorpusRuntime &);" >> "$OUT/collision_units.inc"
        echo "psprecomp::$name(registrar);" >> "$OUT/collision_units_register.inc"
    done
done
HEADERS=$GEN
if [ -n "${FAULT:-}" ]; then
    HEADERS=$OUT/fault$FAULT; mkdir -p "$HEADERS"; cp "$GEN"/d012_*.hpp "$GEN"/d012_*.inc "$HEADERS"/ 2>/dev/null || true
    F=$HEADERS/d012_native_collision.hpp
    case $FAULT in
        1) sed -i 's/if (!(ray_box(m, at, start, direction, miss) < best)) continue;/if (!(ray_box(m, at, start, direction, miss) <= best)) continue;/' "$F";;
        2) sed -i 's/for (std::int32_t z = z0; !(z1 < z); ++z) {/for (std::int32_t z = z0; z < z1; ++z) {/' "$F";;
        3) sed -i 's/m.w16(record, 8, best_list);/m.w16(record, 8, best_list + 1u);/' "$F";;
        4) sed -i 's/const std::uint32_t both_sides = ctx.gpr\[9\] \& 0xFFu;/const std::uint32_t both_sides = ctx.gpr[9];/' "$F";;
        5) sed -i 's/} else if (quad || (d3 \* d6 - d5 \* d4) > 0.0f) {/} else if ((d3 * d6 - d5 * d4) > 0.0f) {/' "$F";;
        6) sed -i 's/        v1 = v3;/        v1 = first;/; s/        v2 = first;/        v2 = v3;/' "$F";;
        7) sed -i 's/reach = psprecomp::psprecomp_mul_s(distance, distance);/reach = reach;/' "$F";;
        8) sed -i 's/if (!(e0 > 0.0f) \&\& !(side(v0, v3) > 0.0f)/if (!(e0 >= 0.0f) \&\& !(side(v0, v3) > 0.0f)/' "$F";;
        9) sed -i 's/const V3 foot{flip(n.x) \* d + c.x,/const V3 foot{n.x * d + c.x,/' "$F";;
        10) sed -i 's/center = add(scaled(line, t), base);/center = add(scaled(line, -t), base);/' "$F";;
        11) sed -i 's/if (!(++tries < 5)) {/if (!(++tries < 4)) {/' "$F";;
        12) sed -i 's/normal = scaled(normal, -1.0f);/normal = normal;/' "$F";;
        13) sed -i 's/            put(out, m.v3(sphere, 0));/            (void)0;/' "$F";;
        14) sed -i 's/        m.w16(record, 10, m.u16(local, 10));/        (void)0;/' "$F";;
    esac
    cmp -s "$F" "$GEN/d012_native_collision.hpp" && { echo "fault $FAULT not planted"; exit 3; }
fi
OBJS=""
for f in $UNITS; do
    # (a unit includes the natives' header from its own folder: a fault's unit, the one holding 0x0889BEB0,
    # is compiled from a copy; the others are the plain build's)
    fault=""; grep -q "^L_0889BEB0:\|^L_0889C708:\|^L_0889CF04:" "$f" && fault=${FAULT:-}
    o=$OUT/$(basename "$f" .cpp)$(echo "$CXX$OPT$fault" | tr -c 'A-Za-z0-9' _).o
    src=$f; [ -n "$fault" ] && { cp "$f" "$HEADERS"/; src=$HEADERS/$(basename "$f"); }
    if [ ! -f "$o" ] || [ "$f" -nt "$o" ] || [ -n "$fault" ]; then
        $CXX -std=gnu++20 $OPT -fno-math-errno -I"$PK" -I"$HEADERS" -I"$GEN" -c "$src" -o "$o" -w
    fi
    OBJS="$OBJS $o"
done
$CXX -std=gnu++20 $OPT -fno-math-errno -I"$PK" -I"$HEADERS" -I"$OUT" -I"$HERE" -include "$HERE/psp_maths_switch.h" -c "$HERE/collision_test.cpp" \
    -o "$OUT/collision_test.o" -Wall -Wno-unused-function
$CXX -o "$OUT/collision_test" "$OUT/collision_test.o" $OBJS -Wl,--unresolved-symbols=ignore-all ${LDFLAGS:-}
${RUN:-} "$OUT/collision_test" "$CASES" "$SEED" "$KINDS"

#!/bin/sh
# Builds and runs model_test.cpp against the local generated code.
#   model_test.sh <generated dir> <out dir> [compiler] [-O level] [cases] [seed]
# Links the generated units that hold the functions under test; calls into any other unit go through the
# test's own table (the callees are the test's stub) and stay unresolved.
set -eu
GEN=$1; OUT=$2; CXX=${3:-g++}; OPT=${4:--O2}; CASES=${5:-20000}; SEED=${6:-1}; WHICH=${7:-1}
OPT="$OPT -DD012_NATIVES_SWITCH"   # the tests run the generated code too
HERE=$(cd "$(dirname "$0")" && pwd)
PK=$HERE/../../../PortableKit/include
mkdir -p "$OUT"
UNITS=""
for label in L_089B263C L_089BD534 L_089BD344 L_089B9150 L_089B86C4 L_089B7F58 L_089B7F8C L_089B7DF0 L_089B83AC L_089B81B4 L_089B1994; do
    UNITS="$UNITS $(grep -l "^$label:" "$GEN"/generated_unit_*.cpp)"
done
UNITS=$(echo $UNITS | tr ' ' '\n' | sort -u)
: > "$OUT/model_units.inc"; : > "$OUT/model_units_register.inc"
for f in $UNITS; do
    sed -n 's/^void \(register_recomp_unit_[0-9]*\)(CorpusRuntime &runtime) {$/\1/p' "$f" | while read -r name; do
        echo "void $name(CorpusRuntime &);" >> "$OUT/model_units.inc"
        echo "psprecomp::$name(rt);" >> "$OUT/model_units_register.inc"
    done
done
OBJS=""
for f in $UNITS; do
    o=$OUT/$(basename "$f" .cpp)$(echo "$CXX$OPT" | tr -c 'A-Za-z0-9' _).o
    [ -f "$o" ] && [ "$o" -nt "$f" ] || $CXX -std=gnu++20 $OPT -fno-math-errno -I"$PK" -I"$GEN" -c "$f" -o "$o" -w
    OBJS="$OBJS $o"
done
$CXX -std=gnu++20 $OPT -fno-math-errno -I"$PK" -I"$HERE/.." -I"$OUT" -I"$HERE" -I"$GEN" -DOUT_DIR="\"$OUT\"" -pthread -include "$HERE/psp_maths_switch.h" -c "$HERE/model_test.cpp" -o "$OUT/model_test.o" -Wall
$CXX -pthread -o "$OUT/model_test" "$OUT/model_test.o" $OBJS -Wl,--unresolved-symbols=ignore-all ${LDFLAGS:-}
${RUN:-} "$OUT/model_test" "$CASES" "$SEED" "$WHICH"

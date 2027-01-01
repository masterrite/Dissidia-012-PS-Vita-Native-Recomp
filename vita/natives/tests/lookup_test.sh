#!/bin/sh
# Builds and runs lookup_test.cpp against the local generated code.
#   lookup_test.sh <generated dir> <out dir> [compiler] [-O level] [cases] [seed]
# The generated dir must have had vita/apply_hot_natives.py run on it.
set -eu
GEN=$1; OUT=$2; CXX=${3:-g++}; OPT=${4:--O2}; CASES=${5:-100000}; SEED=${6:-1}
OPT="$OPT -DD012_NATIVES_SWITCH"   # the tests run the generated code too
HERE=$(cd "$(dirname "$0")" && pwd)
PK=$HERE/../../../PortableKit/include
mkdir -p "$OUT"
UNIT=$(grep -l "^L_088BF4CC:" "$GEN"/generated_unit_*.cpp)
: > "$OUT/lookup_units.inc"; : > "$OUT/lookup_units_register.inc"
sed -n 's/^void \(register_recomp_unit_[0-9]*\)(CorpusRuntime &runtime) {$/\1/p' "$UNIT" | while read -r name; do
    echo "void $name(CorpusRuntime &);" >> "$OUT/lookup_units.inc"
    echo "psprecomp::$name(registrar);" >> "$OUT/lookup_units_register.inc"
done
o=$OUT/$(basename "$UNIT" .cpp)$(echo "$CXX$OPT" | tr -c 'A-Za-z0-9' _).o
if [ ! -f "$o" ] || [ "$UNIT" -nt "$o" ] || [ "$GEN/d012_native_lookup.hpp" -nt "$o" ]; then
    $CXX -std=gnu++20 $OPT -fno-math-errno -I"$PK" -I"$GEN" -c "$UNIT" -o "$o" -w
fi
$CXX -std=gnu++20 $OPT -fno-math-errno -I"$PK" -I"$GEN" -I"$OUT" -I"$HERE" -c "$HERE/lookup_test.cpp" -o "$OUT/lookup_test.o" \
    -Wall -Wno-unused-function -Wno-address
$CXX -o "$OUT/lookup_test" "$OUT/lookup_test.o" "$o" -Wl,--unresolved-symbols=ignore-all ${LDFLAGS:-}
${RUN:-} "$OUT/lookup_test" "$CASES" "$SEED"

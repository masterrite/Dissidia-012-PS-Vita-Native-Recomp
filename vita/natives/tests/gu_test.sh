#!/bin/sh
# Builds and runs gu_test.cpp against the local generated code.
#   gu_test.sh <generated dir> <out dir> <EBOOT.ELF> [compiler] [-O level] [cases] [seed]
# The generated dir must have had vita/apply_hot_natives.py run on it. The jump table is read from your
# EBOOT.ELF (88 bytes at 0x089D18F4; the first program segment, loaded at 0x08804040 from file offset 0x1018).
set -eu
GEN=$1; OUT=$2; ELF=$3; CXX=${4:-g++}; OPT=${5:--O2}; CASES=${6:-100000}; SEED=${7:-1}
OPT="$OPT -DD012_NATIVES_SWITCH"   # the tests run the generated code too
HERE=$(cd "$(dirname "$0")" && pwd)
PK=$HERE/../../../PortableKit/include
mkdir -p "$OUT"
python3 -c "
import sys; d=open(sys.argv[1],'rb').read(); o=0x1018+(0x089D18F4-0x08804040); open(sys.argv[2],'wb').write(d[o:o+88])
" "$ELF" "$OUT/gu_table.bin"
UNIT=$(grep -l "^L_089A12FC:" "$GEN"/generated_unit_*.cpp)
: > "$OUT/gu_units.inc"; : > "$OUT/gu_units_register.inc"
sed -n 's/^void \(register_recomp_unit_[0-9]*\)(CorpusRuntime &runtime) {$/\1/p' "$UNIT" | while read -r name; do
    echo "void $name(CorpusRuntime &);" >> "$OUT/gu_units.inc"
    echo "psprecomp::$name(registrar);" >> "$OUT/gu_units_register.inc"
done
o=$OUT/$(basename "$UNIT" .cpp)$(echo "$CXX$OPT" | tr -c 'A-Za-z0-9' _).o
if [ ! -f "$o" ] || [ "$UNIT" -nt "$o" ] || [ "$GEN/d012_native_gu_state.hpp" -nt "$o" ]; then
    $CXX -std=gnu++20 $OPT -fno-math-errno -I"$PK" -I"$GEN" -c "$UNIT" -o "$o" -w
fi
$CXX -std=gnu++20 $OPT -fno-math-errno -I"$PK" -I"$GEN" -I"$OUT" -I"$HERE" -c "$HERE/gu_test.cpp" -o "$OUT/gu_test.o" \
    -Wall -Wno-unused-function -Wno-address
$CXX -o "$OUT/gu_test" "$OUT/gu_test.o" "$o" -Wl,--unresolved-symbols=ignore-all ${LDFLAGS:-}
${RUN:-} "$OUT/gu_test" "$CASES" "$SEED" "$OUT/gu_table.bin"

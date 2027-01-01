#!/bin/sh
# Builds and runs matrix_bypass_test.cpp (the model matrix bypass), then the planted faults: a copy
# of ge_state.cpp with one thing wrong each, which the test must fail.
#   matrix_bypass_test.sh <out dir> [compiler] [-O level] [game-side cases] [reader seeds]
set -eu
OUT=$1; CXX=${2:-g++}; OPT=${3:--O2}; CASES=${4:-200000}; SEEDS=${5:-12}
HERE=$(cd "$(dirname "$0")" && pwd)
PK=$HERE/../../../PortableKit
mkdir -p "$OUT"
FLAGS="-std=gnu++20 $OPT -I$PK/include -I$PK/host -I$PK/host/gpu -I$HERE/.. -w"
CORE=""
for f in decoder extra_instructions deflate elf32 guest_memory interpreter nid_registry program_analysis runtime sha256; do
    o=$OUT/core_$f.o
    [ -f "$o" ] && [ "$o" -nt "$PK/src/$f.cpp" ] || $CXX $FLAGS -c "$PK/src/$f.cpp" -o "$o"
    CORE="$CORE $o"
done
$CXX $FLAGS -c "$PK/host/gpu/ge_census.cpp" -o "$OUT/ge_census.o"
$CXX $FLAGS -c "$HERE/matrix_bypass_test.cpp" -o "$OUT/matrix_bypass_test.o"
build() {   # build <ge_state.cpp> <binary>
    $CXX $FLAGS -c "$1" -o "$OUT/ge_state_x.o"
    $CXX -o "$2" "$OUT/matrix_bypass_test.o" "$OUT/ge_state_x.o" "$OUT/ge_census.o" $CORE -pthread
}
build "$PK/host/gpu/ge_state.cpp" "$OUT/matrix_bypass_test"
"$OUT/matrix_bypass_test" "$CASES" "$SEEDS"
[ "${FAULTS:-1}" = 0 ] && exit 0
# The faults: (sed expression on ge_state.cpp, what it breaks)
caught=0; total=0
fault() {
    total=$((total + 1))
    sed "$1" "$PK/host/gpu/ge_state.cpp" > "$OUT/ge_state_fault.cpp"
    if cmp -s "$OUT/ge_state_fault.cpp" "$PK/host/gpu/ge_state.cpp"; then echo "fault $total did not apply: $2"; exit 1; fi
    build "$OUT/ge_state_fault.cpp" "$OUT/matrix_bypass_fault"
    if "$OUT/matrix_bypass_fault" 2000 3 > "$OUT/fault.log" 2>&1; then echo "fault $total NOT caught: $2"
    else caught=$((caught + 1)); echo "fault $total caught: $2"; fi
}
fault 's/(word >> 15u) == (kMatrixTag << 1u) ||/false ||/' "no flush of a merged draw before a bone block"
fault 's/handle_command(memory, world ? kWorldMatrixNumber : kBoneMatrixNumber, marker \& 0x7FFFu);/handle_command(memory, world ? kWorldMatrixNumber : kBoneMatrixNumber, 0u);/' "the number ignored"
fault 's/            const std::uint32_t data = f >> 8u;/            const std::uint32_t data = (f >> 8u) | 1u;/' "a float's low bits not as the command's"
fault '/void GeState::matrix_block/,/^}/ s/store_matrix_word(world_,/store_matrix_word(view_,/' "the world matrix stored in the wrong one"
fault '/void GeState::matrix_block/,/^}/ s/            if (!version_by_change_) ++state_version_;/            ;/' "the state version not moved by a world word"
fault 's/if (stall != 0u \&\& stall - pc < 48u) { steps = read; return pc - 4u; }/if (false) { steps = read; return pc; }/' "the stall inside a block ignored"
fault 's/                pc += 48u;/                pc += 44u;/' "a word too few"
fault 's/                pc += 44u;/                pc += 32u;/' "a bone run read short"
fault 's/if (stall != 0u \&\& stall - pc < 44u) { steps = read; return pc - 4u; }/if (false) { steps = read; return pc; }/' "the stall inside a bone run ignored"
fault 's/bone\[4u \* k\] = a << 8u;/bone[4u * k] = b << 8u;/' "a bone run unpacked wrong"
fault 's/const bool world = (marker \& 0x8000u) != 0u;/const bool world = false;/' "the kind ignored"
# The game's side: a copy of d012_matrix_bypass.hpp with one thing wrong, found before the real one.
gfault() {
    total=$((total + 1))
    mkdir -p "$OUT/fault_inc"
    sed "$1" "$HERE/../d012_matrix_bypass.hpp" > "$OUT/fault_inc/d012_matrix_bypass.hpp"
    if cmp -s "$OUT/fault_inc/d012_matrix_bypass.hpp" "$HERE/../d012_matrix_bypass.hpp"; then echo "fault $total did not apply: $2"; exit 1; fi
    $CXX -I"$OUT/fault_inc" $FLAGS -c "$HERE/matrix_bypass_test.cpp" -o "$OUT/matrix_bypass_fault.o"
    $CXX -o "$OUT/matrix_bypass_fault" "$OUT/matrix_bypass_fault.o" "$OUT/ge_state_x.o" "$OUT/ge_census.o" $CORE -pthread
    if "$OUT/matrix_bypass_fault" 20000 1 > "$OUT/fault.log" 2>&1; then echo "fault $total NOT caught: $2"
    else caught=$((caught + 1)); echo "fault $total caught: $2"; fi
}
build "$PK/host/gpu/ge_state.cpp" "$OUT/matrix_bypass_test"   # (ge_state_x.o: the real one again)
gfault 's/t4 = (command << 24u) | (f\[11\] >> 8u);/t4 = (command << 24u) | (f[10] >> 8u);/' "t4 from the wrong word"
gfault 's/f\[k\] \& 0xFFFFFF00u/f[k]/' "the floats not truncated"
gfault 's/memory.aot_store32(list - 4u, marker/memory.aot_store32(list, marker/' "the bone marker in the wrong place"
gfault 's/number > 0x7FFFu) return false;$/number > 0xFFFFu) return false;/' "a number too big for the marker taken"
gfault 's/    if (((list | matrix) \& 3u) != 0u || number > 0x7FFFu) return false;$/    if (number > 0x7FFFu) return false;/' "an unaligned address taken"
gfault 's/inline constexpr std::uint8_t kFrom\[12\] = {0, 4, 8, 16/inline constexpr std::uint8_t kFrom[12] = {0, 4, 8, 12/' "the matrix read as 3x4"
gfault 's/packed\[at \/ 4u\] |= ((f\[k\] >> (8u + 8u \* b))/packed[at \/ 4u] |= ((f[k] >> (8u * b))/' "a bone run packed from the wrong bytes"
gfault 's/        memory.aot_store32(list + 44u, 0u);/        memory.aot_store32(list + 48u, 0u);/' "a bone run written over the RET"
echo "planted faults: $caught of $total caught"

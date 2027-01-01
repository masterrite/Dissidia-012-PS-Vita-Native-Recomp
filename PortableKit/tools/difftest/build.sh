#!/usr/bin/env bash
# Builds one generation of recompiled game code into a shared library the
# differential tester loads (tools/difftest/README.md).
#
#   build.sh OUT.so GENERATED_DIR INCLUDE_DIR [UNIT.cpp ...]
#
# GENERATED_DIR  vita/work/generated, or one vita/work/overlays/<name> directory
# INCLUDE_DIR    the PortableKit/include that generation was made for (its
#                headers, not the newest ones: the runtime layout can differ)
# UNIT.cpp ...   only these files of GENERATED_DIR (default: all of them).
#                Calls into functions that are not built resolve to a trap
#                that is never reached: the tester answers every call itself.
#
# Environment: JOBS (default: all cores), OPT (default: -O1), CXX (default: g++).
# Both generations must be built with the same OPT and compiler, or float
# results may differ for that reason alone.
set -euo pipefail

if [ $# -lt 3 ]; then
    sed -n '2,17p' "$0"
    exit 2
fi
out=$(realpath -m "$1")
gen=$(realpath "$2")
inc=$(realpath "$3")
shift 3
here=$(cd "$(dirname "$0")" && pwd)
cxx=${CXX:-g++}
opt=${OPT:--O1}
jobs=${JOBS:-$(nproc)}
work="${out%.so}.objs"
mkdir -p "$work"

if [ $# -gt 0 ]; then
    files=()
    for f in "$@"; do files+=("$gen/$(basename "$f")"); done
else
    mapfile -t files < <(ls "$gen"/generated_unit_*.cpp)
fi

# The same options as the port's generated units, minus the ARM ones, plus
# -ffp-contract=off so that no fused multiply-add creeps into one side only.
flags=(-std=c++20 "$opt" -fPIC -fvisibility=hidden -fno-math-errno -ffp-contract=off -w -DD012_NATIVES_SWITCH
       -I"$inc" -I"$gen")

echo "[build] ${#files[@]} files from $gen ($opt, $jobs jobs)"
printf '%s\n' "${files[@]}" | xargs -P "$jobs" -I{} sh -c '
    src="$1"; shift; obj="$1/$(basename "$src" .cpp).o"; shift
    if [ ! -e "$obj" ] || [ "$src" -nt "$obj" ]; then
        echo "[build]   $(basename "$src")"
        "$@" -c "$src" -o "$obj.tmp" && mv "$obj.tmp" "$obj"
    fi' _ {} "$work" "$cxx" "${flags[@]}"

objs=()
for f in "${files[@]}"; do objs+=("$work/$(basename "$f" .cpp).o"); done

# Registration: every register_*_unit_N the built files define.
{
    echo '#include "psprecomp/corpus_abi.hpp"'
    echo 'namespace psprecomp {'
    names=$(grep -ho '^void register_[A-Za-z0-9_]*unit_[0-9]*(CorpusRuntime &runtime) {' "${files[@]}" |
            sed 's/^void \(register_[A-Za-z0-9_]*\)(.*/\1/' | sort -u)
    for n in $names; do echo "void $n(CorpusRuntime &);"; done
    echo 'void difftest_register_all(CorpusRuntime &runtime) {'
    for n in $names; do echo "    $n(runtime);"; done
    echo '}'
    echo '} // namespace psprecomp'
} > "$work/registry.cpp"
"$cxx" "${flags[@]}" -c "$work/registry.cpp" -o "$work/registry.o"
"$cxx" "${flags[@]}" -c "$here/shim.cpp" -o "$work/shim.o"

# Functions of units that were not built: a trap each, so the library loads.
all=("${objs[@]}" "$work/registry.o" "$work/shim.o")
nm --defined-only "${all[@]}" 2>/dev/null | awk 'NF==3 {print $3}' | sort -u > "$work/defined.txt"
nm -u "${all[@]}" 2>/dev/null | awk '{print $NF}' | grep '^_ZN9psprecomp' | sort -u > "$work/undefined.txt" || true
comm -23 "$work/undefined.txt" "$work/defined.txt" > "$work/missing.txt"
# The port's native helpers (C names, psprecomp_native_*) the harness does not
# have: each does nothing, the same on both sides, so the libraries link and
# compare. (The byte copy and fill are in shim.cpp, as the port has them: a
# rewrite that reads what they copied would otherwise differ.)
nm -u "${all[@]}" 2>/dev/null | awk '{print $NF}' | grep '^psprecomp_native_' | sort -u > "$work/natives.txt" || true
comm -23 "$work/natives.txt" "$work/defined.txt" > "$work/missing_natives.txt"
# (An asm label gives a C function the C++ symbol's name; any host CPU.)
i=0
{
    echo '/* functions of units that were not built */'
    while read -r sym; do
        printf '__attribute__((visibility("hidden"))) void missing_%d(void) __asm__("%s");\n' "$i" "$sym"
        printf 'void missing_%d(void) { __builtin_trap(); }\n' "$i"
        i=$((i + 1))
    done < "$work/missing.txt"
    while read -r sym; do
        printf '__attribute__((visibility("hidden"))) void %s(void) {}\n' "$sym"
    done < "$work/missing_natives.txt"
} > "$work/missing.c"
"${CC:-gcc}" -fPIC -c "$work/missing.c" -o "$work/missing.o"
echo "[build] $(wc -l < "$work/missing.txt") functions outside the built files become traps"

"$cxx" -shared -o "$out" "${all[@]}" "$work/missing.o" -Wl,-Bsymbolic -Wl,--no-undefined
echo "[build] $out"

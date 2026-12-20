#!/usr/bin/env bash
# Keeps vita/work/generated, the game code generated from your EBOOT.ELF, up
# to date with the recompiler: build.sh runs it before every build.
#
# The generated code depends on the generator's source, its settings
# (vita/perf/gen_env.sh), the seed, hint and hook files (vita/perf), the
# post-processing (inline_leaves.py, apply_hot_natives.py, vita/natives) and
# EBOOT.ELF. A fingerprint of all of them is kept in vita/work/generated: when
# it differs, psp_recomp is built and the code regenerated into a fresh folder,
# which replaces the old one only once every step has succeeded (so no file of
# an older generation is ever left behind).
#
# EBOOT.ELF: $D012_GAME_DIR/EBOOT.ELF, by default <this tree>/game/EBOOT.ELF.
# The overlays come from the disc's OVL_BATTLE_APP.ELF, OVL_MENU_APP.ELF,
# OVL_EXTRA_APP.ELF and LIBSUPPREACC.PRX (PSP_GAME/USRDIR/data/module) in the
# same folder; an overlay whose file is not there keeps the corpus it has.
# REGENERATE=0 skips all of it; REGENERATE=1 regenerates even when current.
set -euo pipefail
# Say where it stopped: with set -e a failing command otherwise ends the script
# without a word (test 89's first version did, on a tree with old overlays).
trap 'echo "regenerate: FAILED at line $LINENO: $BASH_COMMAND" >&2' ERR
here="$(cd "$(dirname "$0")/.." && pwd)"
export D012_GAME_DIR="${D012_GAME_DIR:-$here/game}"
eboot="$D012_GAME_DIR/EBOOT.ELF"
work="$here/vita/work"
generated="$work/generated"
overlay_files=(OVL_BATTLE_APP.ELF OVL_MENU_APP.ELF OVL_EXTRA_APP.ELF LIBSUPPREACC.PRX)
tools="$here/build-tools"

if [ "${REGENERATE:-}" = 0 ]; then exit 0; fi

# (Test 290) Everything this script prints also goes to vita/work/regenerate.log, kept after the build.
mkdir -p "$work"
exec > >(tee "$work/regenerate.log") 2>&1

inputs() {
    find "$here/PortableKit/tools/codegen_main.cpp" "$here/PortableKit/src" "$here/PortableKit/include/psprecomp" \
         "$here/PortableKit/tools/inline_leaves.py" "$here/PortableKit/tools/apply_hooks.py" \
         "$here/vita/perf" "$here/vita/natives" "$here/vita/apply_hot_natives.py" "$here/vita/regenerate.sh" \
         "$here/vita/apply_hot_layout.py" "$here/vita/hot_functions.txt" \
         "$here/vita/apply_pmu_bracket.py" "$here/vita/pmu_functions.txt" \
         "$here/vita/apply_capture.py" "$here/vita/capture_functions.txt" \
         "$here/port-src/tools/port/overlay_meta.py" "$here/port-src/port/config/dispatch-calls.txt" \
         -type f \( -name '*.cpp' -o -name '*.hpp' -o -name '*.h' -o -name '*.py' -o -name '*.sh' -o -name '*.txt' \) \
         ! -name 'count_blocks.py' | LC_ALL=C sort
}

if [ ! -f "$eboot" ]; then
    if [ -f "$generated/generated_unit_0000.cpp" ]; then
        echo "regenerate: no $eboot, so the game code cannot be checked against the recompiler;"
        echo "            building with the generated code as it is (it may be out of date)."
        exit 0
    fi
    echo "regenerate: no generated game code and no $eboot to generate it from."
    echo "            Put your EBOOT.ELF there (README.md, \"Prepare your own files\")."
    exit 1
fi

fingerprint="$( { inputs | while read -r f; do sha256sum "$f"; done; sha256sum "$eboot";
                 for o in "${overlay_files[@]}"; do if [ -f "$D012_GAME_DIR/$o" ]; then sha256sum "$D012_GAME_DIR/$o"; fi; done; } |
               sed -e "s|$here/||" -e "s|$D012_GAME_DIR/||" | sha256sum | cut -d' ' -f1)"
if [ "${REGENERATE:-}" != 1 ] && [ -f "$work/.fingerprint" ] && [ "$(cat "$work/.fingerprint")" = "$fingerprint" ]; then
    echo "regenerate: the game code is up to date with the recompiler"
    exit 0
fi

echo "regenerate: the recompiler, its settings or EBOOT.ELF changed: regenerating the game code"
# The generator, built with the host's compiler (not VitaSDK's).
mkdir -p "$tools"
sources=(runtime guest_memory decoder extra_instructions interpreter nid_registry elf32 deflate program_analysis sha256)
pids=()
for s in "${sources[@]}"; do
    g++ -std=c++20 -O2 -I"$here/PortableKit/include" -c "$here/PortableKit/src/$s.cpp" -o "$tools/$s.o" & pids+=($!)
done
g++ -std=c++20 -O2 -w -I"$here/PortableKit/include" -c "$here/PortableKit/tools/codegen_main.cpp" -o "$tools/codegen_main.o" & pids+=($!)
for p in "${pids[@]}"; do wait "$p"; done
g++ "$tools"/codegen_main.o $(for s in "${sources[@]}"; do echo "$tools/$s.o"; done) -o "$tools/psp_recomp"

fresh="$work.new"
rm -rf "$fresh"
mkdir -p "$fresh/overlays"
(
    cd "$here"
    # shellcheck source=/dev/null
    . vita/perf/gen_env.sh
    "$tools/psp_recomp" "$eboot" --auto "$fresh/generated" 0x08804000 --dispatch-call 0x08872138
)
python3 "$here/PortableKit/tools/inline_leaves.py" "$fresh/generated"
python3 "$here/vita/apply_hot_natives.py" "$fresh/generated"
python3 "$here/vita/apply_hot_layout.py" "$fresh/generated"
python3 "$here/vita/apply_pmu_bracket.py" "$fresh/generated"
# The overlays: each with its own seed file; overlay_meta.py names the corpus
# (ovl<base>_<name>_<hash>), writes its meta.txt and runs psp_recomp with the
# overlay's dispatch calls.
for o in "${overlay_files[@]}"; do
    if [ ! -f "$D012_GAME_DIR/$o" ]; then
        echo "regenerate: no $D012_GAME_DIR/$o: keeping that overlay's corpus as it is"
        continue
    fi
    prefix="$(python3 "$here/port-src/tools/port/overlay_meta.py" --out "$fresh/meta" "$D012_GAME_DIR/$o" | sed -n 's|.* -> .*/||p')"
    rm -rf "$fresh/meta"
    (
        cd "$here"
        # shellcheck source=/dev/null
        . vita/perf/gen_env.sh
        export PSPRECOMP_ENTRY_SEEDS_FILE="$here/vita/perf/entry_seeds_$prefix.txt"
        # (Whole functions in locals for the main executable only: the overlays
        # keep block mode, as checked; D012_OVERLAY_FUNCTION_LOCALS overrides.)
        export PSPRECOMP_FUNCTION_LOCALS="${D012_OVERLAY_FUNCTION_LOCALS-}"
        # (Host addressing, test 106, was checked on the main executable, where
        # it saved about 1.5 ms; on for the overlays too from test 282.
        # D012_OVERLAY_HOST_ADDRESSING=0 turns it off for them.)
        export PSPRECOMP_AOT_HOST_ADDRESSING="${D012_OVERLAY_HOST_ADDRESSING-1}"
        python3 "$here/port-src/tools/port/overlay_meta.py" --out "$fresh/overlays" --recompile \
            --recompiler "$tools/psp_recomp" "$D012_GAME_DIR/$o"
    )
    python3 "$here/PortableKit/tools/inline_leaves.py" "$fresh/overlays/$prefix" > /dev/null
    # (Test 297) States of listed overlay functions captured for the rewrites' harness.
    python3 "$here/vita/apply_capture.py" "$fresh/overlays/$prefix"
    # (Test 289) [pmu-fn] slots on overlay functions too (the world map's objects' methods are there).
    python3 "$here/vita/apply_pmu_bracket.py" "$fresh/overlays/$prefix" --overlay
done
# An overlay not regenerated keeps its corpus.
if [ -d "$work/overlays" ]; then
    for old in "$work/overlays"/*/; do
        if [ -d "$old" ] && [ ! -d "$fresh/overlays/$(basename "$old")" ]; then
            cp -r "$old" "$fresh/overlays/"
        fi
    done
fi
echo "$fingerprint" > "$fresh/.fingerprint"
# A file whose contents did not change keeps the old one, its time included:
# the build then compiles only the units that really changed (a new time on
# every file had every unit compiled again, main code and overlays alike).
kept=0
changed=0
if [ -d "$work" ]; then
    while IFS= read -r -d '' file; do
        relative="${file#"$fresh"/}"
        if [ -f "$work/$relative" ] && cmp -s "$file" "$work/$relative"; then
            cp -p "$work/$relative" "$file"
            kept=$((kept + 1))
        else
            changed=$((changed + 1))
        fi
    done < <(find "$fresh" -type f -print0)
fi
rm -rf "$work"
mv "$fresh" "$work"
echo "regenerate: $changed files new or changed, $kept unchanged (kept as they were, not compiled again)"
echo "regenerate: done ($(ls "$generated"/generated_unit_*.cpp | wc -l) main units, $(ls -d "$work/overlays"/*/ 2>/dev/null | wc -l) overlays)"

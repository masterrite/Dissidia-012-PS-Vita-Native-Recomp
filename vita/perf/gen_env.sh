# Recompiler settings for generating the Vita's game code. vita/regenerate.sh sources this and then runs
# psp_recomp; the files it names are next to this one.
#
#   . vita/perf/gen_env.sh
#
# Overlays share addresses, so each one needs its own seed file: set PSPRECOMP_ENTRY_SEEDS_FILE to
# $D012_PERF/entry_seeds_<overlay prefix>.txt for that overlay's run.
#
# The seed files were rebuilt from an older generated corpus (reconstruct_inputs.py), then topped up with
# entry points inside functions that analysis alone doesn't find, until regenerating gave exactly the same
# 90,469 main labels and every overlay's labels. About 5% of functions are grouped differently than before
# (the analyser now ends a function at an outgoing j); the rest come out identical.
#
# Guest RAM is 64 MiB (PSPRECOMP_UNCHECKED_MEMORY 0x03FFFFFF; see d012_heap_overflow.cpp).

D012_PERF=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
# The folder with your EBOOT.ELF and disc.iso. There's no default.
if [ -z "${D012_GAME_DIR:-}" ]; then
    echo "gen_env.sh: set D012_GAME_DIR to the folder with EBOOT.ELF and disc.iso" >&2
fi
export D012_GAME_DIR

export PSPRECOMP_REAL_ENTRIES=1
export PSPRECOMP_UNITS=functions
# block: guest registers live in locals within a block of code, stored at its exits and reloaded at its
# labels. abi keeps them across the whole function, which spills most of them in big functions.
export PSPRECOMP_GPR_LOCALS=${PSPRECOMP_GPR_LOCALS:-block}
# always: loops keep their registers in locals across their blocks, with no run-time switch and no slow
# path alongside.
export PSPRECOMP_LOOP_LOCALS=${PSPRECOMP_LOOP_LOCALS:-always}
# The hottest functions keep their guest registers in locals across all their blocks, stored only at calls,
# exits and the dispatcher. Empty turns it off. Doing this for every function (@all) was tried three times
# and was slower every time, mostly from extra spills (tests 98, 109, 216 in CHANGELOG.md).
export PSPRECOMP_FUNCTION_LOCALS=${PSPRECOMP_FUNCTION_LOCALS-089B1994,089B2DE8,089B2CCC,089A4520,089A3FB8,089BA2C4,0880EA20,089B2974,0889DC30,0889BEB0,088D16F4,0889C708,088D17F4,08950C58,0889DDBC,08867FEC,088768D0,0880CAB4,0880C838,089594E4,088A82D8}
# VFPU registers in locals: off. Keeping them for the 20 functions with the most VFPU work was correct but
# slower, since 32 VFP registers can't hold the VFPU's and the FPU's values and it spills a lot (tests 96-97).
# The list, if it's ever wanted again:
# 089B2974,0889D994,0889DDBC,089B1994,08867FEC,0880EA20,089A3FB8,089A3BC8,
# 089A38E0,0880CAB4,0880D370,08894B64,089A38A8,089B2DE8,089BA2C4,089A4520,
# 0880C838,0889DAD8,0880BF5C,089A3A44
export PSPRECOMP_VFPU_LOCALS_FUNCTIONS=${PSPRECOMP_VFPU_LOCALS_FUNCTIONS-}
# Inline calls to short straight-line functions (no branches or calls, at most this many instructions,
# $ra untouched, no hook) into the caller. 0 turns it off.
export PSPRECOMP_INLINE_CALLS=${PSPRECOMP_INLINE_CALLS-40}
# Do LWL/LWR/SWL/SWR inline on the memory view, instead of calling out and storing and reloading every
# register around the call.
export PSPRECOMP_INLINE_UNALIGNED=${PSPRECOMP_INLINE_UNALIGNED:-1}
# PSPRECOMP_VFPU_LOCALS=1 (VFPU floats in locals everywhere) measured worse for the same reason as above.
export PSPRECOMP_FPR_LOCALS=1
export PSPRECOMP_SKIP_UNREACHED=1
export PSPRECOMP_GAP_SEEDS=1
export PSPRECOMP_FAST_MEMORY=1
export PSPRECOMP_UNCHECKED_MEMORY=0x03FFFFFF
export PSPRECOMP_ENTRY_SEEDS_FILE=$D012_PERF/entry_seeds.txt
export PSPRECOMP_NATIVE_FUNCTIONS=$D012_PERF/native_functions.txt
export PSPRECOMP_HOT_BLOCKS=$D012_PERF/blocks.txt
# D012's hooks at labels in the main program. Each hook names its corpus, so overlay runs skip them.
# apply_hot_natives.py adds the same text to code generated without this; build.sh checks it.
export PSPRECOMP_HOOKS_FILE=$D012_PERF/hooks.txt

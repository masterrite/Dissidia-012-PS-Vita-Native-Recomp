# Recompiler settings the Vita corpus is generated with (the workflow:
# vita/regenerate.sh). Source this, then run psp_recomp; files are
# beside this one.
#
#   . vita/perf/gen_env.sh
#
# Overlays share addresses, so each one is generated with its own seed file:
# set PSPRECOMP_ENTRY_SEEDS_FILE to $D012_PERF/entry_seeds_<overlay prefix>.txt
# for that overlay's psp_recomp run.
#
# The seed files were rebuilt from the generated corpus (reconstruct_inputs.py)
# and then completed: entry points the original had inside functions, which
# analysis alone does not reach, were added until a regeneration registered
# exactly the original's 90,469 main and every overlay's labels. Every
# function grouped as before comes out with the same code; about 5% are
# grouped differently (the analyser now ends a function at an outgoing j).
#
# PSPRECOMP_UNCHECKED_MEMORY is 0x03FFFFFF since test 51 (64 MiB of guest RAM;
# d012_heap_overflow.cpp). The original corpus used 0x01FFFFFF.

D012_PERF=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
# The folder with your EBOOT.ELF and disc.iso: no default (there is no
# common place for it).
if [ -z "${D012_GAME_DIR:-}" ]; then
    echo "gen_env.sh: set D012_GAME_DIR to the folder with EBOOT.ELF and disc.iso" >&2
fi
export D012_GAME_DIR

export PSPRECOMP_REAL_ENTRIES=1
export PSPRECOMP_UNITS=functions
# block: guest registers are locals within a block of code and are stored
# back at its exits and reloaded at its labels (test 59). abi keeps them
# across the whole function, which spills most of them in the big functions.
export PSPRECOMP_GPR_LOCALS=${PSPRECOMP_GPR_LOCALS:-block}
# Block mode's loops keep their registers in locals across the jumps between
# their blocks (CorpusRuntime::fast_loops_ switches it at run time, for the
# A/B test in the SELECT menu).
# always: loops keep their registers in locals across their blocks, with no
# run-time switch and no slow path beside the fast one (test 76).
export PSPRECOMP_LOOP_LOCALS=${PSPRECOMP_LOOP_LOCALS:-always}
# Whole-function register retention (test 80) for the consistently hot map
# functions: their guest registers stay in locals across all their blocks,
# stored back only at calls, exits and the dispatcher. Empty it to turn it off.
# The hottest functions kept whole in locals. Test 98 kept every function of
# the main executable so (PSPRECOMP_FUNCTION_LOCALS=@all): about 5% fewer ARM
# instructions executed in the hot units, but the game code no faster on the
# Vita (43.5 ms a frame on the map, drawing off, against test 95's 41.7-42.4).
# The hottest functions kept whole in locals. Every function of the main
# executable so (@all) was tried twice and was no faster: test 98 (43.50 ms a
# frame on the map, drawing off) and test 109 on top of host addressing
# (40.42, against test 106's 40.04).
# Test 216 tried every function whole in locals again (@all) with the performance counters: the map's
# cycles a frame +4.8%, data-cache stalls 10.1 -> 13.0%, instruction-cache 10.7 -> 13.6%, game thread
# +1 ms (the ARM code of the running functions the same size: more spills). Back to the list.
export PSPRECOMP_FUNCTION_LOCALS=${PSPRECOMP_FUNCTION_LOCALS-089B1994,089B2DE8,089B2CCC,089A4520,089A3FB8,089BA2C4,0880EA20,089B2974,0889DC30,0889BEB0,088D16F4,0889C708,088D17F4,08950C58,0889DDBC,08867FEC,088768D0,0880CAB4,0880C838,089594E4,088A82D8}
# VFPU registers in locals: off (test 97). Test 96 kept them for the 20
# functions with the most VFPU work: correct (tests/vfpu_fuzz, the difftest),
# but slower: on the map the game code took 43.5-43.8 ms a frame against test
# 95's 41.7-42.4, and the ARM code of the hottest eight had 32% more VFP memory
# accesses and 40% more stack spills (24-59 VFPU locals beside the FPU's, for
# 32 single-precision registers). Their list, should it be wanted again:
# 089B2974,0889D994,0889DDBC,089B1994,08867FEC,0880EA20,089A3FB8,089A3BC8,
# 089A38E0,0880CAB4,0880D370,08894B64,089A38A8,089B2DE8,089BA2C4,089A4520,
# 0880C838,0889DAD8,0880BF5C,089A3A44
export PSPRECOMP_VFPU_LOCALS_FUNCTIONS=${PSPRECOMP_VFPU_LOCALS_FUNCTIONS-}
# Guest-level inlining (test 81): a call of a short straight-line function
# (no branches or calls, at most this many instructions, $ra untouched, no
# hook) is emitted as its own instructions in the caller. 0 turns it off.
export PSPRECOMP_INLINE_CALLS=${PSPRECOMP_INLINE_CALLS-40}
# LWL/LWR/SWL/SWR inline on the generated code's memory view, instead of host
# calls that store and reload every register around them.
export PSPRECOMP_INLINE_UNALIGNED=${PSPRECOMP_INLINE_UNALIGNED:-1}
# PSPRECOMP_VFPU_LOCALS=1 would keep the VFPU floats as locals too: measured
# worse (more stack spills; 32 VFP registers cannot hold them).
export PSPRECOMP_FPR_LOCALS=1
export PSPRECOMP_SKIP_UNREACHED=1
export PSPRECOMP_GAP_SEEDS=1
export PSPRECOMP_FAST_MEMORY=1
export PSPRECOMP_UNCHECKED_MEMORY=0x03FFFFFF
export PSPRECOMP_ENTRY_SEEDS_FILE=$D012_PERF/entry_seeds.txt
export PSPRECOMP_NATIVE_FUNCTIONS=$D012_PERF/native_functions.txt
export PSPRECOMP_HOT_BLOCKS=$D012_PERF/blocks.txt
# The D012 hand-written code at labels of the main corpus (an overlay's run
# leaves them out by itself: each hook names its corpus). apply_hot_natives.py
# puts the same text into a corpus generated without it; build.sh checks.
export PSPRECOMP_HOOKS_FILE=$D012_PERF/hooks.txt

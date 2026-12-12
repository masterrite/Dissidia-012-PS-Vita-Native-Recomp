# The second generator (the rewrite): what was measured

**Corrections (after measuring).** The premise below was partly wrong. The map
runs about 1.57 M guest instructions a frame; at 43 ms of game code that is
12.1 Vita cycles each, 30 fps needs about 7.9, and the PSP itself may spend
up to 7.0 (not 1.2: the game is memory- and VFPU-heavy). On the Vita's own code
(test 97's line tables, the 13 units that run 80% of the map, weighted by the
map's block counts, prefix-only helper code left out) the generated code runs
about 9.8 ARM instructions a guest instruction: guest memory access about 30%,
register traffic at block labels and exits (block mode) about 18%, VFPU/FPU
helpers about 16%, bit_cast moves between integer and float registers about
7%, the guest's own operations, branches and calls the rest. Of the design
below: the entry stubs (part 2) made the code much worse (unit 0107 on x86:
+35% instructions) and are off (PSPRECOMP_ENTRY_STUBS=0 by default when no
summaries are given); the call summaries (part 1) changed almost nothing in the
hot functions and are off (no PSPRECOMP_REGISTER_SUMMARIES). What follows from
the measurements: whole functions in locals for the main executable (test 98,
against the 18%), and hand-written natives for the hottest functions (against
the memory, helper and bit_cast parts).

# The original design

## Why

On the Vita at 444 MHz the world map's game code takes about 43 ms a frame
with nothing drawn (test 96), battles 34-40 ms; 30 fps needs it near 28 ms.
The generated code spends about 13 Vita cycles a PSP instruction (the PSP about
1.2). Tests 90-96 changed options of the first generator, function by
function (whole functions in locals, VFPU registers in locals); none made the
game code faster, and VFPU locals made it slower, because the first generator's
structure stays:

1. **Calls cost the caller its registers.** Before a call every changed guest
   register goes back to `ctx`; after it every register the function uses is
   reloaded. No value lives in an ARM register across a call. 12,577 calls a
   frame are still made on the map after inlining.
2. **The call machinery**: chain table, depth count, a 292-byte frame and 14
   saved ARM registers a function.
3. **A dispatch switch at every function's top** (`LOCAL_DISPATCH`), with
   every label reachable from it: the compiler cannot narrow where a value is
   live, so whole-function locals spill (2,400-3,000 stack accesses in
   0x088D16F4 and 0x089B2DE8).

The second generator replaces that structure for the whole main executable.
Nothing of it reaches a Vita build until all of the main executable is
translated by it and every function is proven identical to the first
generator's.

## What it is made of

### 1. Interprocedural register summaries (done: `rewrite/summaries.py`)

For every function body, the guest GPRs it, and everything it calls, may read
and may write: its own instructions (delay slots included) and its callees',
to a fixed point over the call graph. A call through a register, an HLE
import, a hand-written native or anything unknown counts as every register.

Measured (test 95's code, the map's block counts): 8,862 bodies; the median
writes 11 of 31 registers and reads 12; 28% write all (an unknown call below
them). Of the 12,577 calls a frame still made on the map, 90% go to a callee
whose summary is not "everything"; weighted by calls, a callee may write 13.3
registers and read 14.2. The busiest (0x089A12FC's switch, 1,661 calls a
frame) writes 8.

So at a call the caller stores only the dirty registers the callee may read
and, on the return path, reloads only those it may write: about 18 registers
stay in ARM registers across a typical call.

### 2. Functions without a dispatch switch

A body with a single entry starts at its first block; its labels are reached
only from its own branches. Extra entries (a body registered at several
addresses) get one small entry stub each that loads what that entry needs and
jumps to its label, instead of one switch every label hangs off. Jump tables
(`jr` through a register within a body) keep a switch over their own targets
only.

### 3. Values in locals across the whole body, allocated by the compiler

Every guest register a body uses is a C++ local for the whole body; with no
dispatch switch and with summaries at calls, its live ranges are what the code
makes them, and GCC's register allocator keeps the live ones in registers. Exits
(returns, tail jumps, jumps to unknown code) store the dirty registers the
continuation may read (all, unless a summary says otherwise).

### 4. Calls as plain native calls

A call to a body in the main executable becomes a direct C++ call, its guest
state in `ctx` as now (only what the summary names is stored and reloaded).
What the runtime's call machinery provides is kept where it is needed and
nowhere else: a call that may not return to its return address (the chain:
`ctx.pc` checked after the call, the slow path reloading everything); depth
for recursion (checked only in bodies on a cycle of the call graph); hooks and
natives (calls to those keep the runtime path); overlays (calls into the
overlay window keep the runtime path, since what is loaded there changes).

## How it is proven

Every function the second generator translates is checked against the first
generator's translation before anything reaches the Vita:

- the difftest, callers built with their callees (`/tmp/cdt` harness), in
  chain and no-chain modes, at -O0, every unit of the main executable;
- `tests/loop_locals` (the interpreter, branchy and tail-jump leaves, hooks);
- `tests/vfpu_fuzz` (random VFPU code with calls and inlined leaves);
- the runtime suite.

Then one Vita build with the whole main executable on the second generator,
measured with "Test world map drawing" against test 97 (same overlays, same
renderer).

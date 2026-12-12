# difftest: two generations of game code, compared

Runs the same recompiled game functions from two generations (two generator
settings, or two generator versions) on the same random machine states and
compares everything they do. A change to the generator that is meant to make
code faster, not different, should show **0 differing functions**.

Host tool (Linux or WSL, x86-64 or ARM64). Nothing here goes into the VPK.

## What a trial checks

For each function both libraries hold (matched by guest address, since
function numbers change between generations), and each trial:

- the same registers (GPRs, FPU, VFPU, prefixes) and the same RAM go in;
- at **every call** out of the function: same target, same whole register file;
- at **return**: every register the same;
- **RAM**: every byte either side wrote the same (found with page protection,
  so only written pages are compared and restored).

A call is answered by the harness, deterministically and the same for both
sides: caller-saved registers overwritten, a value in v0/v1, sometimes v0
stored where a0 points, s0-s7/gp/sp/fp/ra kept (the ABI generated code may
rely on). A function that never returns is stopped by a CPU-time timer; one
that crashes is caught. Both are fine as long as both sides do the same.

## Two modes, run both

| mode | calls between functions both libraries hold | catches |
|---|---|---|
| `--no-chain` | answered by the harness | a register not stored back before a call, even one the callee ignores (strict) |
| default | run for real, as in the port (up to `--chain-depth`) | bugs in code that only runs inline: the leaf copies `inline_leaves.py` makes |

In the default mode a jump out of a function that was entered for real,
with ra still pointing at its caller (a tail jump, often into a shared
epilogue), cannot be answered as a call; such a trial is counted as "left by
a jump the harness cannot answer" and not compared.

## Use

```sh
T=PortableKit/tools/difftest
g++ -std=c++20 -O2 -I PortableKit/include $T/difftest.cpp -o difftest -ldl

# Each generation with ITS OWN PortableKit/include (the runtime layout can differ).
JOBS=8 $T/build.sh out/a.so <generated dir A> <include dir A>
JOBS=8 $T/build.sh out/b.so <generated dir B> <include dir B>

./difftest out/a.so out/b.so --no-chain
./difftest out/a.so out/b.so
```

The cleanest comparison changes one thing: the same generator run twice,
once with `PSPRECOMP_GPR_LOCALS=abi` and once with `block`, both against the
same headers. Comparing two builds (58's `vita/work` with 58's headers
against 59's with 59's) also works; it then covers every generator change
between them at once.

Overlays: build each `vita/work/overlays/<name>` directory as its own library
and compare it with the same overlay of the other generation. Its calls into
the main executable are answered by the harness.

A subset is quicker while trying something: list unit files after the
include dir, and pick the other generation's files that hold the same
functions with `matching_units.sh`:

```sh
B=$($T/matching_units.sh <generated dir A> <generated dir B>/generated_unit_0038.cpp | xargs -n1 basename)
$T/build.sh out/a.so <generated dir A> <include dir A> $B
$T/build.sh out/b.so <generated dir B> <include dir B> generated_unit_0038.cpp
```

Calls into functions that were not built resolve to a trap that is never
reached (the harness answers those calls itself).

Build both sides with the same compiler and `OPT` (default `-O1`; `-O2` is
slower to build and closer to the port). Compiling takes about 10 s per unit
per core at `-O1`.

## Reading the output

```
DIFF 0x0881C148 (recomp_unit_recomp_unit_0466 / recomp_unit_recomp_unit_0439) trial 0: at call 3 (to 0x0881C3F0): a0 0x00000095 vs 0x25CBFB49
     reproduce: --only 0x0881C148 --first-trial 0 --trials 1 --seed 1
```

The first difference only, per function. Run the reproduce line to see where
each side ended, its stack pointer, the calls each made, and for a crash the
signal and address.

With `--only`, the detail lists the calls just before the first one that
differs (where each came from, a0, s0, s1, s5): enough to find the guest
code between them.

`--max-calls` (200 by default) also bounds how far a run is compared. A
function that runs away on random data can go on for millions of calls; raise
it (and `--timeout-ms`) to look that deep.

### A difference that is not a bug: callee-saved registers

`abi` code keeps s0-s7, gp, sp and fp in its own locals across a call and
reloads only the caller-saved registers after it, trusting the callee to give
them back unchanged; `block` code reloads every register at the next label.
They differ only when a callee returns with a callee-saved register changed.
Real code does not do that; a run on random data can (random pointers write
into the stack, over the slot where the callee saved the register, and it
restores the wrong value). Then `block` does what the PSP's CPU does (the
register holds what the callee left) and `abi` goes on with its own stale
copy. Found at 0x0880EA20, trial 87, after 158,573 identical calls: at the
first differing call both register files hold the same s5, and only `abi`'s
a0 (computed from s5) disagrees with it.

Options: `--trials N` (16), `--seed S`, `--only ADDR`, `--from/--to ADDR`,
`--limit N`, `--all-entries` (every registered entry, not only starts),
`--timeout-ms N` (50), `--max-calls N` (200), `--stop-after N` (20),
`--nan-exact` (default: any NaN equals any NaN; build 59's VCRSP/VQMUL fast
path may differ from the general helper in NaN sign bits only),
`--ram FILE[@ADDR]` (start from a RAM dump instead of made-up words: more
realistic data, deeper paths), `--quiet`, `--ignore-call ADDR` (repeatable:
calls to ADDR are answered by the harness and left out of the comparison of
calls, for callees that only return, such as an empty debug print; the list
used for the game is made by matching return-only functions).

Guest RAM has 64 KiB reserved on both sides, as the port's GuestMemory has:
with host addressing (the generator's default with the masked view) an access
through a random register near the masked window's edge reaches past it. Such
an access differs from masking base + offset (the old code wraps around to
the window's other end): a difference whose RAM address is the window's first
or last bytes, or that goes away with exact addressing, is that edge, which a
game never reaches (kernel space on the PSP).

Exit status: 0 when nothing differs, 1 when something does, 2 on errors.

## How it was checked

- One generation against a copy of itself: 0 differences, the same on every run.
- Bugs planted in build 59's code: a register not stored before a call is
  found by `--no-chain`; a wrong value returned by an inlined leaf is found
  by the default mode; edits no caller can observe (a stale caller-saved
  register after a leaf, a reload that the next label repeats) pass, as they
  should.
- Build 58 (abi) against build 59 (block): 196 functions in two samples, one
  with the VCRSP/VQMUL fast path, 24 trials each, both modes: 0 differences.

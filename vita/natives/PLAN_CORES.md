# Plan: shrink core 0's work, move what is left onto cores with room

Written down in test 279 (it was agreed in chat at test 267 and not kept in the tree until now).

## Where the limit is (test 267 log, Replay 17)

- Core 0 runs the game thread (pinned there). The game's code was written for the PSP's one main CPU and runs
  as one thread: 34-45 ms a frame in Replay 17 against the 33.3 ms of 30 fps. That is the frame rate's limit.
- Core 0's sampled time: system calls about 2% (audio decoding 1.2%; copies, file reads and sound under 1%
  together), waiting for the renderer to finish a list 3.4%, idle 5.2%, the rest the game's own code. Moving
  the remaining system work off core 0 saves about 1 ms at best.
- Already off core 0: audio mixing, the audio decoder's worker, file I/O and the log (core 3); the renderer's
  list reader and drawing threads (not pinned; they run on cores 1 and 2, about 25% spare each in 267; test
  279's [cores] line in Replay 17: list reader 30-33 ms, drawing 27-29 ms in a 40-42 ms frame).
- Core 3: CapUnlocker is installed on the test Vita.

## The two ways to use the room

1. **Draws straight to the renderer.** Rewrite the game's graphics library and drawing code (the display list
   bypass): its work of turning drawing into GE commands leaves core 0; what remains, ready-made draws into GPU
   calls, runs on the renderer's cores. The model drawer (0x089B46F8 > 0x089B4480 > 0x089B2DE8, 0.6-1.8 ms a
   frame on its own) is part of this.
2. **Independent pieces on another core.** Translated game code cannot move to another thread as it is: it
   shares memory and order matters. A hand-written function states exactly what it reads and writes; where the
   game does not look at its results until later, it can run on another core while core 0 carries on (as the
   Burnout port runs particles and tyre marks on core 3: the idea only, no code from it). So a rewrite is
   worth having even when it is not faster by itself (test 279: 0x089B2974 by hand 1.17 / 1.13 / 1.28 ms on,
   off, on: no faster, but now its reads and writes are known).

## First candidates (from 279's profiles: 0x0886AB1C calls both)

- 0x0886AB1C > 0x089B296C > 0x089B1994: the animation, 2.2-3.3 ms a frame.
- 0x0886AB1C > 0x089B2C14 > 0x089B2974: the bone matrices, 0.4-1.3 ms.

To do before any code: 0x0886AB1C's loop (per object? what runs between objects, and does it read the last
object's results?); the write sets of 0x089B296C's subtree and 0x089B2974 (each object's own channels, bones and
matrices only, or shared state too); when the game first reads those results (where the join must be). Then: a
worker on the chosen core, a switch, and on/off/on with the frame time and the [cores] line as the measures.

## 0x0886AB1C (read in test 279)

Not a loop: one object's motion step, called from six places in the game's update (0x0880FF7C, 0x08810208,
0x08815880, 0x08816434, 0x0881647C, 0x0883C3A8). For object a0 (its model at [a0+132]+8) and motion
controller a1: three 0x0886CB0C calls (0x10-0x12), the motion's blend set up (0x089B18FC, 0x089B0F44,
0x089B0D1C), then 0x089B296C(model, time * the constant at 0x09B26B10) and 0x089B2C14(model): the animation,
then the bone matrices from it, back to back. So the work to move is "0x089B296C then 0x089B2C14 for one
model", started where 0x0886AB1C calls them and joined before anything reads that model's channels, bones or
matrices. Next: who reads them after 0x0886AB1C returns and before the frame is drawn (0x089B2DE8 reads the
matrices when drawing; collision, attachments, effects and the camera may read bones earlier).

## Who reads the pose after 0x0886AB1C (test 279, static, EBOOT only)

- At 0x0880FF7C the caller runs 0x0886AB1C(object) and then at once 0x0886B6BC(object), which takes a bone
  record (0x089B0E78: bones + index * 256), its +80 vector (0x089B11A8) and its matrix at +128 (0x089B1224)
  and works on them (0x089A3868, 0x089A3EFC, 0x089A383C, 0x089A3F40): the pose just computed is read right
  after the motion step, in the same object's update. So for this path the join has to come straight after
  0x0886AB1C: starting the model's animation on another core and carrying on with the update overlaps nothing.
- The battle overlay's code (0x08B5xxxx in the profiles) is not in the local generated tree, and game code can
  read bone memory without calling the model module; the full set of readers cannot be found statically here.

## So: split the work inside the call (fork and join within one function)

The animation and the bone matrices can still use another core without knowing their readers: split one call's
work between core 0 and a worker and join before the function returns. Nothing outside sees a difference.
- 0x089B1994: its channels, each into its own bone and cursor slot. Conditions: the halves write disjoint
  addresses (checked per call: two channels with the same target run on core 0); channels that call out
  (0x089B9150, 0x08935828) stay on core 0 (the runtime is not shared); the VFPU registers left at the end as
  the sequential run leaves them (each lane from the last channel that writes it), and no channel may read a
  lane an earlier channel left (to verify per path before splitting).
- 0x089B2974: bones in order, parents before children; split by the root's subtrees.
- The worker: on core 3 (CapUnlocker) or a renderer core; it must answer in microseconds (0x089B1994 is about
  100 us a call), so it spins while the game thread is in its update and sleeps otherwise; the worker's FPSCR as
  the game thread's (flush-to-zero, rounding) so the floats match.
- Measure: the switch on/off/on, the frame time, 0x089B1994's own time and the [cores] line.

## Done in test 280

0x089B1994's channels shared with a worker on core 3 inside the call (d012_split.hpp, "Second core: animation").
Found on the way: interpolation type 3 (and the unused types above 4) reads what the previous channel left, so
calls with such a channel run in order; calls with a channel that can call 0x089B9150 too. The [split] line
counts both. Next by the results: if the shared calls are few, the type-3 dependency (what it reads) is the
next thing to resolve; 0x089B2974 by the root's subtrees after that.

## Test 280's result, and 281

280: 12% slower a call with the split on (89-95k cycles against 80k); the worker took 19% of the groups. The
costs: per-group atomics on shared lines, the pre-pass, and a worker asleep between the update's calls. 281
takes groups in chunks, drops the finished count, separates the threads' cache lines and spins 4 ms.
If 281 still loses, the next step is fewer, larger jobs: one job for several objects' calls rather than one
per 0x089B1994 call, which needs the reader analysis above.

## plan.md (test 282 on): the model-drawer bypass

The plan in force (the user's plan.md, updated): split off (done, 282); host addressing for the overlays
(done, 282); guest-store-alias.patch dropped; the model-drawer bypass; then 3-5 subtree rewrites starting
with 0x0880EA20. Recompiler forwarding (a VFPU read in a block using a value written earlier in the same block):
only worth it if hot VFPU code reloads lanes after guest stores; checked on the Vita build of unit 0107:
0x089B2974 loads VFPU lanes from the context 168 times (33 addresses), 9 of them after a guest store in the
same branch-free stretch, the other 159 the first in their stretch (after a branch, a label or a call). So not
worth doing; not built.

What the bypass has to replace (0x089B2DE8, read in test 282):
- Bone matrices, its loop at 0x089B3E28-0x089B3F1C: per bone a 0x2A command (index), the matrix from
  0x089BA2C4 (inlined in the generated code), then 12 x 0x2B words, each made by lwr from the float's
  address + 1 into 0x2B000000: the float's top three bytes, i.e. bits >> 8 (the GE's 24-bit rounding is that
  truncation; the renderer's decode_float24 gives back bits & 0xFFFFFF00). In one mode (bit 17 of the
  submesh's +40) the bone matrices go into a sub-list of their own (its address at B + 76, 0xFF000000 first,
  a RET 0x0B000000 after each), which draws reach by GE CALL.
- The world matrix block at 0x089B3CD8: 0x3A then 12 x 0x3B the same way (52 bytes).
- Both write through B[0] and check room against B[8].

The bypass (to build):
1. 0x089B2DE8 by hand, whole: the only way to change what its inner loop writes (a hand-written function
   takes over at a function's start). Checked against the generated code with the matrix words as the
   generated code writes them (a mode of the native that encodes them as now: the harness compares all
   memory, registers and calls), then the bypass mode on top.
2. In bypass mode, each matrix block keeps its size and place in the list (so B[0], the room checks, the
   sub-lists' addresses and every CALL and RET stay as the game has them), but holds a port marker and the
   12 floats themselves, already truncated to the GE's 24 bits (bits & 0xFFFFFF00), in place of the 0x2A/0x2B
   or 0x3A/0x3B commands. No side buffer: nothing to keep alive while a list waits to be read or is called
   again.
3. The list reader (ge_state.cpp): on that marker, the 12 floats into the bone (or world) matrix slots as
   decode_float24 would have put them, the state version moved as now, and on past the 12 words.
4. A switch ("Bypass: model matrices"); measured on/off/on: 0x089B2DE8's own time, the [reader] line's
   commands share and words a frame, the frame.
What it changes that the game could see: the words inside those matrix blocks in guest memory. The game
builds these lists and hands them to the GE; nothing found reads them back. To check in the native's
harness: no load in 0x089B2DE8 reads a list word it wrote.

Built in test 283 (vita/CHANGELOG.md has the whole entry):
- Not the whole function by hand: the generated 0x089B2DE8's two blocks are wrapped by apply_hot_natives.py in a
  call (d012_matrix_bypass.hpp) that writes marker and floats or declines; the splice only accepts the exact text
  the generator writes for those instructions. Same effect as design point 1, a fraction of the code to check.
- Sub-list bones (bit 17 mode) are left as commands: no number word in their blocks to carry a marker.
- The reader's side as designed (points 2-4); the [reader] line counts matrix words as commands and blocks as
  floats, which gives the coverage.
- Bounds known before building (the reviewer's checks 1-2, from tests 273-274): about 1-1.4 ms a frame off the
  reader at most; little or nothing off the game thread, which holds the frame.

## Choosing a target (standing rule, from test 285 on)

Every time a function is picked or ranked for work, state from the latest log's [pmu-fn] lines:
- its share of the game thread's cycles, with what it calls;
- its share of time stalled on the data cache;
- its instructions per call;
and what that implies: under about 10% stalled, it is instruction-bound and a rewrite with fewer
instructions turns into saved time; above about 20%, it is memory-bound and only fewer memory touches or a
better data layout will help. A function not yet measured gets a [pmu-fn] slot before it is chosen. The
plan's order is not a reason on its own.

Test 284 (world map): 0x0883C2E8 ~52% / 14% / ~340k; 0x0880EA20 ~13% / 4.7% / ~230k (instruction-bound:
first); 0x089B1994 9-12% / 23-25% / 29-45k (memory-bound); 0x088D16F4 ~1% / 20-25% / 35-77k.

## Standing rule: every rewrite ships with its on-device check (from test 292)

A hand-written replacement goes to the Vita together with a check of it, not after a problem shows:
a "Check: ..." setting (on by default in the build that brings the new code, back to its default at every
start) under which each call runs the rewrite and the generated code, compares everything the function
writes above its frame and its ABI registers, keeps the generated code's result, counts the differences in
the log, and captures the first ones as state files for difftest --state. The rewrite stays in only when a
test with the check on shows no differences. The local states and planted faults are still checked first;
they don't replace the check in play (test 291: 52 states identical, yet the cape was wrong in play).

## Open work, in order (kept here so it isn't lost; update when an item is done)

Measured on the world map, usual spot (test 290, log 584e3479):

1. **0x08B37604, the battle overlay's** (corrected in test 296: earlier notes read it in the menu overlay,
   where that address is a return point inside another function; the world map runs with the battle
   overlay installed, test 295's log). A per-character update: 5-6 calls a frame on the map, 2 in a
   battle (one per fighter); 16.1% of the map's frame with its callees (test 290), 13.6-15.2% on the map
   and 5-10% in the battle (test 295), 16-21% stalled on data, 177k instructions a call. Static subtree
   (OVL_BATTLE_APP.ELF plus EBOOT.ELF): 1,226 functions, about 68,700 instructions, 188 indirect calls:
   too large to rewrite whole, so it is split first (the standing rule). Its largest direct callees by
   static subtree: 0x08A64400 (725 functions, 38,883 instructions), 0x08B3526C (584, 28,163), 0x08ACC874
   (114, 5,952), 0x08831360 (main program, 101, 3,742), 0x08B39024 (48, 2,507), 0x08B36D2C (64, 2,180),
   0x08B39630 (25, 1,184), 0x08A6307C (25, 1,048); test 296 measures them ([pmu-fn] slots, the overlay ones
   placed in the battle overlay only). The rewrite target is then the heaviest subtree a test shows, not
   the whole. Needed for any overlay rewrite: (a) state capture of an overlay function (the overlay is a
   module that imports nothing: capture, like the counters, has to go through CorpusHostApi), (b) difftest
   loading the battle overlay's corpus beside the main one (it can be recompiled here: about 14 s), (c) a
   switch the module can read.
   Test 296 (log 2f25631f), with callees, share of the frame on the map / in the battle: 0x08B37604 17.3% /
   9.6% (15.5% stalled on data, 182k instructions a call); 0x08A64400 10.6% / 5.2% (18.5% stalled, 111k
   instructions a call): 60% of the parent, so it is the target; 0x08B3526C 2.5% / 1.4%; the other callees
   under 1%. Test 297 puts in (a), (b) and (c): the overlay's call at 0x08A64400 captures its state
   (CorpusHostApi::capture_state, ABI 10; vita/apply_capture.py, vita/capture_functions.txt; calls 1000 and
   3000 of each scene), difftest builds the main and battle corpora as one library, and
   CorpusHostApi::switch_on reads the "Hand-written" setting. Next: replay the captured states on the PC,
   list the functions 0x08A64400 actually runs and their time, and rewrite that path, shipped with its check.
2. **0x0886AB1C**: 12.6%, 21.7% stalled, 108k instructions; 0x089B1994 (9.2%, 26.8% stalled: memory-bound,
   only fewer memory touches help) is inside it.
3. **0x0880EA20**: done. Test 295's check (log f055172a): 11,170 calls compared, 0 different (69 not
   compared: the generated code cut off by the chain depth limit). The check and its measuring code were
   removed in test 296.
   Test 295's log, for the next targets (the check on, so 0x0880EA20's own share is doubled there): in the
   replay battle 0x0883C2E8 is 23-34% of the game core's frame, 0x089B1994 4-12% (30-38% stalled on the
   data cache: memory-bound), 0x0886AB1C 5-15% (25-33% stalled: memory-bound), 0x08B37604 5-10% (16-21%
   stalled: in between); on the world map 0x08B37604 13.6-15.2%, 0x0886AB1C 11-13%, 0x089B1994 8-10%. The
   render core's list reader takes 25-35 ms a frame in the battle (the limit for 30 fps is 33), and video
   memory filled up at the battle's start (an off-screen surface placed in main memory).
   Earlier notes (test 291): coverage finished; the VFPU register file dropped (each helper its own
   scratch file; no lane is read across helpers, D012_VF_TRACE). Host instructions a call 772k (capture 1),
   73% under the generated code. Left: the game's own arithmetic, and spreading the five calls a frame
   (one per character) over the other cores. Still on the generated code (never seen in the counts): the
   paused frame, a local rotation to rebuild (0x089A4C80, 0x089A4180, 0x089A4DE4), stiffness (0x0880C430:
   its frame step comes from a2 as the caller left it), the drift helpers (0x08868128, 0x088684FC).
4. **0x0883AF80** 3.1%, **0x08831994** 2.1%, **0x08B2D524** 1.8%, the smaller ones; collision 0x0889BEB0.
   Collision (plan.md item 3): test 297's [collision] line counts the calls of the three hand-written
   queries a frame and how many of them pass a callback (the rewrite hands those back to the generated
   code); its counters come out once that is answered.
5. Keep [pmu-fn] slots to the ones a test needs (each costs about 2,000-2,500 cycles a call).
6. **The display-list bypass, after the game code rewrites above (the user, test 296; written down in test
   279: "The two ways to use the room", 1).** Draws go straight to the renderer: the game's graphics
   library and drawing code rewritten so core 0 no longer turns drawing into GE commands and the list
   reader no longer decodes them. plan.md asks for 10-15% off the list reader. Test 283 built only a sliver
   of it (matrices written straight into the main list as floats); the bone matrices in sub-lists, most of
   them (269 of 285 blocks a frame on the map, about 75 of 77 in test 295's battle), stay 13 commands each.
   Test 285 dropped the work after an on/off that could not show anything with that coverage: a mistake.
   Test 295: the list reader 25-35 ms a frame in the battle (limit 33); at 275-278 s the render core held
   the frame (17-20 fps). Each step ships with its check on; the measure is the reader's and core 0's ms a
   frame, on/off/on over the same stretch of Replay 17, the decision rule fixed before the test.
